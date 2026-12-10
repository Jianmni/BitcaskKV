#include "bitcask/db.h"

#include "bitcask/hint.h"
#include "bitcask/record.h"

#include <chrono>
#include <filesystem>
#include <mutex>

namespace bitcask {

namespace fs = std::filesystem;

namespace {

// 当前时间戳（微秒），写入记录头，供后续 TTL / merge 排序使用。
uint64_t nowMicros() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());
}

// 扫描单个数据文件，把记录重放到 latestValue / latestTs 中：
// 后写覆盖先写，tombstone 删除 key。供 compact() 使用。
bool replayFileIntoMap(Storage& storage, uint64_t fileId,
                       std::unordered_map<std::string, std::string>& latestValue,
                       std::unordered_map<std::string, uint64_t>& latestTs) {
    const uint64_t size = storage.fileSize(fileId);
    if (size == 0) {
        return true;
    }

    std::vector<uint8_t> buf(size);
    if (storage.readRaw(fileId, 0, buf.data(), buf.size()) != size) {
        return false;
    }

    size_t offset = 0;
    while (offset < size) {
        Record r;
        size_t consumed = 0;
        if (!decodeRecord(buf.data() + offset, size - offset, &r, &consumed)) {
            break; // 尾部截断或损坏
        }
        if (r.deleted) {
            latestValue.erase(r.key);
            latestTs.erase(r.key);
        } else {
            latestValue[r.key] = r.value;
            latestTs[r.key] = r.timestamp;
        }
        offset += consumed;
    }
    return true;
}

} // namespace

DB::DB(Options options) : options_(options), storage_(options.maxFileSize) {}

DB::~DB() = default;

bool DB::open(const std::string& dir) {
    dir_ = dir;
    if (!storage_.open(dir)) {
        return false;
    }
    return recover();
}

bool DB::put(const std::string& key, const std::string& value) {
    Record r;
    r.timestamp = nowMicros();
    r.key = key;
    r.value = value;
    r.deleted = false;
    const std::vector<uint8_t> bytes = encodeRecord(r);

    Position pos;
    {
        // 追加必须串行；持 appendMu_ 期间只做磁盘写，读线程不受影响。
        std::lock_guard<std::mutex> appendLock(appendMu_);
        if (!storage_.append(bytes, &pos)) {
            return false;
        }
        {
            // 追加完成后，短暂持 mu_ 独占锁发布索引。
            // 保持 appendMu_ 不释放，保证「追加顺序 == keydir 发布顺序」。
            std::unique_lock<std::shared_mutex> keydirLock(mu_);
            keydir_[key] = pos;
        }
        if (options_.syncOnWrite && !storage_.sync()) {
            return false;
        }
    }
    return true;
}

bool DB::del(const std::string& key) {
    Record r;
    r.timestamp = nowMicros();
    r.key = key;
    r.deleted = true;
    const std::vector<uint8_t> bytes = encodeRecord(r);

    Position pos;
    {
        std::lock_guard<std::mutex> appendLock(appendMu_);
        if (!storage_.append(bytes, &pos)) {
            return false;
        }
        {
            std::unique_lock<std::shared_mutex> keydirLock(mu_);
            keydir_.erase(key);
        }
        if (options_.syncOnWrite && !storage_.sync()) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> DB::get(const std::string& key) {
    // 整个「查找 + 读磁盘」期间持共享锁：多个读可并发，
    // 且让 compact 的独占锁等待在途读完成后才删除文件。
    std::shared_lock<std::shared_mutex> lock(mu_);

    const auto it = keydir_.find(key);
    if (it == keydir_.end()) {
        return std::nullopt;
    }
    const Position pos = it->second;

    std::vector<uint8_t> buf;
    if (!storage_.read(pos, &buf)) {
        return std::nullopt;
    }

    Record r;
    if (!decodeRecord(buf.data(), buf.size(), &r, nullptr)) {
        return std::nullopt;
    }
    if (r.deleted) { // 防御：keydir 中不应有 tombstone，但以防万一
        return std::nullopt;
    }
    return r.value;
}

void DB::close() {
    storage_.sync();
}

bool DB::compact() {
    // 全量合并（停写）：先 appendMu_ 再 mu_ 独占锁（与 put 同序），全程阻塞读写。
    std::lock_guard<std::mutex> appendLock(appendMu_);
    std::unique_lock<std::shared_mutex> keydirLock(mu_);

    storage_.seal(); // 关闭 active file，使其也变成 immutable 参与合并

    const std::vector<uint64_t> oldIds = storage_.listDataFileIds();
    if (oldIds.empty()) {
        return storage_.reopenActive(1);
    }

    // 1) 扫描所有旧文件，每个 key 只保留最新值
    std::unordered_map<std::string, std::string> latestValue;
    std::unordered_map<std::string, uint64_t> latestTs;
    for (const uint64_t id : oldIds) {
        if (!replayFileIntoMap(storage_, id, latestValue, latestTs)) {
            return false;
        }
    }

    // 2) 写出合并结果 + hint 文件
    uint64_t currentId = oldIds.back() + 1;
    File out;
    uint64_t off = 0;
    std::vector<HintEntry> hints;
    std::unordered_map<std::string, Position> newKeydir;

    // 结束当前输出文件：刷盘 + 写 hint + 关闭
    auto finalizeOutput = [&]() {
        if (!out.isOpen()) {
            return true;
        }
        if (!out.sync()) {
            return false;
        }
        if (!writeHintFile(dir_, currentId, hints)) {
            return false;
        }
        out.close();
        return true;
    };

    for (const auto& kv : latestValue) {
        const std::string& key = kv.first;
        const std::string& value = kv.second;

        Record r;
        r.timestamp = latestTs[key];
        r.key = key;
        r.value = value;
        r.deleted = false;
        const std::vector<uint8_t> bytes = encodeRecord(r);

        // 达到阈值则轮转到下一个输出文件
        if (out.isOpen() && off > 0 && off >= options_.maxFileSize) {
            if (!finalizeOutput()) {
                return false;
            }
            hints.clear();
            ++currentId;
            off = 0;
        }
        if (!out.isOpen()) {
            if (!out.open(storage_.filePath(currentId))) {
                return false;
            }
            off = 0;
        }

        if (!out.writeAt(off, bytes.data(), bytes.size())) {
            return false;
        }

        HintEntry he;
        he.key = key;
        he.valsz = static_cast<int32_t>(value.size());
        he.offset = off;
        he.timestamp = r.timestamp;
        hints.push_back(std::move(he));

        Position pos;
        pos.fileId = currentId;
        pos.offset = off;
        pos.size = bytes.size();
        newKeydir[key] = pos;

        off += bytes.size();
    }
    if (!finalizeOutput()) {
        return false;
    }

    // 3) 先打开新的 active file，再删除旧文件，保证崩溃一致性
    const uint64_t newActiveId = currentId + 1;
    if (!storage_.reopenActive(newActiveId)) {
        return false;
    }

    // 4) 更新内存索引
    keydir_ = std::move(newKeydir);

    // 5) 删除旧数据文件与旧 hint 文件
    for (const uint64_t id : oldIds) {
        std::error_code ec;
        fs::remove(storage_.filePath(id), ec);
        fs::remove(hintFilePath(dir_, id), ec);
    }

    return true;
}

bool DB::recover() {
    keydir_.clear();
    const std::vector<uint64_t> ids = storage_.listDataFileIds();
    if (ids.empty()) {
        return true;
    }

    const uint64_t activeId = ids.back(); // 最大 id = active file
    for (const uint64_t id : ids) {
        if (!recoverFile(id, /*useHint=*/ id != activeId)) {
            return false;
        }
    }
    return true;
}

bool DB::recoverFile(uint64_t fileId, bool useHint) {
    // 快路径：非 active 文件优先用 hint 文件重建，避免扫描 value
    if (useHint) {
        std::vector<HintEntry> entries;
        if (readHintFile(dir_, fileId, &entries)) {
            for (const HintEntry& e : entries) {
                Position pos;
                pos.fileId = fileId;
                pos.offset = e.offset;
                pos.size = kRecordHeaderSize + e.key.size() +
                           (e.valsz >= 0 ? static_cast<size_t>(e.valsz) : 0);
                keydir_[e.key] = pos;
            }
            return true;
        }
        // hint 文件缺失/损坏则回退到全量扫描
    }

    // 慢路径：全量扫描数据文件
    const uint64_t size = storage_.fileSize(fileId);
    if (size == 0) {
        return true;
    }

    std::vector<uint8_t> buf(size);
    if (storage_.readRaw(fileId, 0, buf.data(), buf.size()) != size) {
        return false;
    }

    size_t offset = 0;
    while (offset < size) {
        Record r;
        size_t consumed = 0;
        if (!decodeRecord(buf.data() + offset, size - offset, &r, &consumed)) {
            break; // 尾部截断或损坏
        }
        if (r.deleted) {
            keydir_.erase(r.key);
        } else {
            Position pos;
            pos.fileId = fileId;
            pos.offset = offset;
            pos.size = consumed;
            keydir_[r.key] = pos;
        }
        offset += consumed;
    }
    return true;
}

} // namespace bitcask
