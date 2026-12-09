#include "bitcask/db.h"

#include "bitcask/record.h"

#include <chrono>
#include <mutex>

namespace bitcask {

namespace {

// 当前时间戳（微秒），写入记录头，供后续 TTL / merge 排序使用。
uint64_t nowMicros() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());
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
        std::unique_lock<std::shared_mutex> lock(mu_);
        if (!storage_.append(bytes, &pos)) {
            return false;
        }
        keydir_[key] = pos;
    }

    if (options_.syncOnWrite) {
        return storage_.sync();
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
        std::unique_lock<std::shared_mutex> lock(mu_);
        if (!storage_.append(bytes, &pos)) {
            return false;
        }
        keydir_.erase(key);
    }

    if (options_.syncOnWrite) {
        return storage_.sync();
    }
    return true;
}

std::optional<std::string> DB::get(const std::string& key) {
    Position pos;
    {
        std::shared_lock<std::shared_mutex> lock(mu_);
        const auto it = keydir_.find(key);
        if (it == keydir_.end()) {
            return std::nullopt;
        }
        pos = it->second;
    } // 拿到 Position 后立即释放锁，磁盘读不持锁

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

bool DB::recover() {
    keydir_.clear();
    const std::vector<uint64_t> ids = storage_.listDataFileIds();
    for (const uint64_t id : ids) {
        if (!recoverFile(id)) {
            return false;
        }
    }
    return true;
}

bool DB::recoverFile(uint64_t fileId) {
    const uint64_t size = storage_.fileSize(fileId);
    if (size == 0) {
        return true; // 空文件（含刚创建尚未写入的 active file）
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
            // 尾部截断或损坏：停止扫描该文件（追加写保证坏数据只出现在末尾）
            break;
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
