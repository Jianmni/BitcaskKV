#pragma once

// 数据库层：把记录编解码（record）与落盘（storage）串起来，
// 对外提供 Put/Get/Delete，并负责重启后的 keydir 重建。
//
// 核心数据结构：keydir —— 一张内存哈希表，记录每个 key 的最新值在磁盘上的位置：
//     key -> Position{ fileId, offset, size }
//
// 为什么读是 O(1)：写入时记录追加到文件尾，位置一旦确定永不改变，
// 因此只要记住 (fileId, offset, size)，Get 就能一次磁盘 seek 定位并读出。
//
// 崩溃恢复：见 recover() / recoverFile()。原理是「追加写 + 文件 id 单调递增」
// 意味着扫描顺序越靠后时间越新，因此从头到尾重放所有记录
// （后写覆盖先写、tombstone 擦除 key）即可精确重建崩溃前的内存状态。
//
// 并发：keydir 用 std::shared_mutex 保护。
//   - Get：共享锁查 keydir，拿到 Position 后立即释放锁再去读磁盘
//          （Position 不可变，读字节无需持锁）。
//   - Put/Delete：独占锁串行化「追加 + 更新 keydir」。
//   写入必须串行的原因：active file 只有一个写入者，
//   两个线程同时追加会算到相同的 offset，导致数据互相覆盖。

#include "bitcask/storage.h"

#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace bitcask {

// 引擎配置项。
struct Options {
    uint64_t maxFileSize = 256ull * 1024 * 1024; // active file 轮转阈值（字节）
    bool syncOnWrite = true;                     // 每次写都刷盘（最安全，吞吐较低）
};

class DB {
public:
    explicit DB(Options options = Options{});
    ~DB();

    DB(const DB&) = delete;
    DB& operator=(const DB&) = delete;

    // 打开（不存在则创建）数据目录，并扫描所有数据文件重建 keydir。
    // 成功返回 true。
    bool open(const std::string& dir);

    // 写入 key -> value。成功返回 true。
    bool put(const std::string& key, const std::string& value);

    // 删除 key：先落一条 tombstone，再从 keydir 移除。
    // 写 tombstone 是必须的，否则重启恢复时旧值会「复活」。
    bool del(const std::string& key);

    // 读取 key 对应的 value；不存在或已删除返回 nullopt。
    std::optional<std::string> get(const std::string& key);

    // 刷盘，结束后可安全析构。
    void close();

private:
    // 遍历所有数据文件，按 fileId 升序重建 keydir。
    bool recover();

    // 扫描单个数据文件，重放其中的记录以更新 keydir。
    bool recoverFile(uint64_t fileId);

    Options options_;
    std::string dir_;
    Storage storage_; // 注意成员顺序：必须声明在 options_ 之后，以便用 options_ 初始化

    std::unordered_map<std::string, Position> keydir_;
    mutable std::shared_mutex mu_;
};

} // namespace bitcask
