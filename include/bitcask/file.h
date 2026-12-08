#pragma once

// 底层文件句柄封装（Windows / Win32 实现）。
//
// 设计要点：
//   1. 读写均为「位置无关」：每次调用在 OVERLAPPED 结构中显式传入偏移，
//      不依赖共享的文件指针，因此不同线程可安全地并发读写同一文件的不同位置
//      （这是后续并发读场景的基础）。
//   2. fsync 对应 FlushFileBuffers，保证数据真正落到物理介质，
//      这是 KV 引擎「持久性」语义的基础：没刷盘的数据在进程/系统崩溃后可能丢失。
//   3. 文件以「存在则打开、不存在则创建」的方式管理（OPEN_ALWAYS）。
//      追加写由上层 Storage 通过 size() 计算当前末尾偏移来实现，
//      本类不维护自己的写入游标。
//
// 本类持有 HANDLE，禁止拷贝，仅允许移动。

#include <cstdint>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX // 避免 windows.h 的 min/max 宏破坏 std::min/std::max
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace bitcask {

class File {
public:
    File() = default;
    ~File();

    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& other) noexcept;
    File& operator=(File&& other) noexcept;

    // 打开（不存在则创建）指定路径的文件。成功返回 true。
    bool open(const std::string& path);

    // 关闭并释放文件句柄。
    void close();

    bool isOpen() const { return handle_ != INVALID_HANDLE_VALUE; }

    // 在 offset 处写入 len 字节。写入不完整或失败返回 false。
    bool writeAt(uint64_t offset, const void* data, size_t len);

    // 在 offset 处读取至多 len 字节到 buf，返回实际读取的字节数（失败返回 0）。
    size_t readAt(uint64_t offset, void* buf, size_t len);

    // 当前文件大小（字节）。
    uint64_t size() const;

    // 刷盘：把缓冲数据写入物理介质。成功返回 true。
    bool sync();

    const std::string& path() const { return path_; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::string path_;
};

} // namespace bitcask
