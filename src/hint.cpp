#include "bitcask/hint.h"

#include "bitcask/encoding.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace bitcask {

namespace fs = std::filesystem;

namespace {

// keysz(4) + valsz(4) + offset(8) + tstamp(8)
constexpr size_t kHintEntryHeaderSize = 4 + 4 + 8 + 8;

} // namespace

std::string hintFilePath(const std::string& dir, uint64_t fileId) {
    return (fs::path(dir) / (std::to_string(fileId) + ".hint")).string();
}

bool writeHintFile(const std::string& dir, uint64_t fileId,
                   const std::vector<HintEntry>& entries) {
    std::vector<uint8_t> buf;
    for (const HintEntry& e : entries) {
        const size_t start = buf.size();
        buf.resize(start + kHintEntryHeaderSize + e.key.size());
        uint8_t* p = buf.data() + start;
        putU32(p, static_cast<uint32_t>(e.key.size()));
        putU32(p + 4, static_cast<uint32_t>(e.valsz));
        putU64(p + 8, e.offset);
        putU64(p + 16, e.timestamp);
        std::memcpy(p + 24, e.key.data(), e.key.size());
    }

    // 原子写：先写临时文件，再重命名到最终路径。
    // 这样崩溃时要么看不到 hint 文件、要么看到完整的 hint 文件，
    // 不会读到写了一半的 hint（恢复方会据此回退到全量扫描）。
    const std::string finalPath = hintFilePath(dir, fileId);
    const std::string tmpPath = finalPath + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(reinterpret_cast<const char*>(buf.data()),
                  static_cast<std::streamsize>(buf.size()));
        out.close();
        if (!out) {
            return false;
        }
    }

    std::error_code ec;
    fs::rename(tmpPath, finalPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

bool readHintFile(const std::string& dir, uint64_t fileId,
                  std::vector<HintEntry>* entries) {
    if (entries == nullptr) {
        return false;
    }

    std::ifstream in(hintFilePath(dir, fileId), std::ios::binary);
    if (!in) {
        return false;
    }
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
    in.close();

    if (buf.empty()) {
        return false; // 空 hint 文件视为无效，回退到全量扫描
    }

    size_t off = 0;
    while (off < buf.size()) {
        if (buf.size() - off < kHintEntryHeaderSize) {
            return false; // 头部截断
        }
        const uint32_t keysz = getU32(buf.data() + off);
        const int32_t valsz = static_cast<int32_t>(getU32(buf.data() + off + 4));
        const uint64_t offset = getU64(buf.data() + off + 8);
        const uint64_t ts = getU64(buf.data() + off + 16);
        off += kHintEntryHeaderSize;

        if (buf.size() - off < keysz) {
            return false; // key 部分截断
        }

        HintEntry e;
        e.key.assign(reinterpret_cast<const char*>(buf.data() + off), keysz);
        e.valsz = valsz;
        e.offset = offset;
        e.timestamp = ts;
        entries->push_back(std::move(e));
        off += keysz;
    }
    return true;
}

} // namespace bitcask
