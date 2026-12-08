#include "bitcask/storage.h"

#include <algorithm>
#include <exception>
#include <filesystem>

namespace bitcask {

namespace fs = std::filesystem;

namespace {

// 构造编号为 fileId 的数据文件完整路径：{dir}/{fileId}.data
std::string dataFilePath(const std::string& dir, uint64_t fileId) {
    return (fs::path(dir) / (std::to_string(fileId) + ".data")).string();
}

} // namespace

Storage::Storage(uint64_t maxFileSize) : maxFileSize_(maxFileSize) {}

Storage::~Storage() = default;

bool Storage::open(const std::string& dir) {
    dir_ = dir;

    std::error_code ec;
    fs::create_directories(dir_, ec); // 目录已存在时忽略错误

    activeFileId_ = findMaxDataFileId();
    if (activeFileId_ == 0) {
        activeFileId_ = 1; // 空目录从 1 开始
    }
    return openFile(activeFileId_, &active_);
}

bool Storage::openFile(uint64_t fileId, File* out) const {
    return out->open(dataFilePath(dir_, fileId));
}

uint64_t Storage::findMaxDataFileId() const {
    uint64_t maxId = 0;
    std::error_code ec;
    fs::directory_iterator it(dir_, ec);
    const fs::directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const auto& entry = *it;
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().extension() != ".data") {
            continue;
        }

        const std::string stem = entry.path().stem().string();
        try {
            size_t consumed = 0;
            const uint64_t id = std::stoull(stem, &consumed);
            if (consumed == stem.size()) { // 整个文件名都是数字
                maxId = std::max(maxId, id);
            }
        } catch (const std::exception&) {
            // 忽略无法解析为数字的文件名
        }
    }
    return maxId;
}

bool Storage::append(const std::vector<uint8_t>& bytes, Position* pos) {
    if (!active_.isOpen()) {
        return false;
    }

    // 达到阈值且文件非空时先轮转（空文件无需轮转，避免产生一堆空文件）
    if (active_.size() > 0 && active_.size() >= maxFileSize_) {
        if (!rotate()) {
            return false;
        }
    }

    const uint64_t offset = active_.size();
    if (!active_.writeAt(offset, bytes.data(), bytes.size())) {
        return false;
    }

    if (pos != nullptr) {
        pos->fileId = activeFileId_;
        pos->offset = offset;
        pos->size = bytes.size();
    }
    return true;
}

bool Storage::rotate() {
    active_.close();
    ++activeFileId_;
    return openFile(activeFileId_, &active_);
}

bool Storage::read(const Position& pos, std::vector<uint8_t>* buf) {
    if (buf == nullptr || pos.size == 0) {
        return false;
    }

    buf->resize(pos.size);
    size_t n = 0;
    if (pos.fileId == activeFileId_ && active_.isOpen()) {
        n = active_.readAt(pos.offset, buf->data(), pos.size);
    } else {
        // 非 active 文件按需打开读取后立即关闭
        File f;
        if (!openFile(pos.fileId, &f)) {
            return false;
        }
        n = f.readAt(pos.offset, buf->data(), pos.size);
    }
    return n == pos.size;
}

bool Storage::sync() {
    if (!active_.isOpen()) {
        return false;
    }
    return active_.sync();
}

} // namespace bitcask
