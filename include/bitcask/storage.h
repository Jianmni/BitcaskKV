#pragma once

// 存储引擎底层：数据文件的追加写、随机读、文件轮转与恢复定位
//
// 数据文件组织（Bitcask 磁盘布局的核心）：
//   - 数据目录下保存若干 *.data 文件，命名用单调递增的 id（1.data、2.data、...）
//   - 当前正在追加写的文件称为 active file；写满 maxFileSize 后关闭并新建下一个
//   - 只有 active file 可写，其余文件只读，供后续 merge/compaction 回收垃圾空间
//   - 每条记录在文件内按「起始偏移 + 字节数」定位，写入后位置不再变化，
//     因此内存索引（keydir）只需保存 (fileId, offset, size) 即可 O(1) 定位
//
// 本类只负责「把字节写到正确的位置、再从正确的位置读出来」，
// 不关心记录内容；记录的编解码见 record.h，keydir 与 Put/Get 在 M3 的 DB 层实现
//
// 崩溃恢复的职责：open() 时扫描目录找到编号最大的数据文件并作为 active file，
// 保证重启后追加写不会覆盖已有数据（完整的 keydir 重建在 DB 层完成）

#include "bitcask/file.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bitcask {

// 某条记录在磁盘上的位置，也是 keydir 索引条目的核心字段
struct Position {
    uint64_t fileId = 0; // 所在数据文件编号（对应 {fileId}.data）
    uint64_t offset = 0; // 记录在文件内的起始字节偏移
    uint64_t size = 0;   // 记录总字节数（含 header 与 CRC）
};

class Storage {
public:
    // maxFileSize：active file 的轮转阈值（字节），默认 256MB
    explicit Storage(uint64_t maxFileSize = 256ull * 1024 * 1024);
    ~Storage();

    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    // 打开（不存在则创建）数据目录，并恢复到当前 active file
    // 成功返回 true
    bool open(const std::string& dir);

    // 把 bytes 追加到 active file 末尾（若达到阈值则先轮转文件）
    // 成功返回 true，并通过 pos 返回写入位置
    bool append(const std::vector<uint8_t>& bytes, Position* pos);

    // 读取 pos 指定的记录字节到 buf（buf 会被 resize 为 pos.size）
    bool read(const Position& pos, std::vector<uint8_t>* buf);

    // 刷盘 active file（FlushFileBuffers），使写入真正持久化
    bool sync();

    // 当前 active file 编号
    uint64_t activeFileId() const { return activeFileId_; }

    // 数据目录路径
    const std::string& dir() const { return dir_; }

    // 数据目录下所有数据文件编号（升序）
    std::vector<uint64_t> listDataFileIds() const;

    // 数据文件 fileId 的大小（字节）；文件不存在返回 0
    uint64_t fileSize(uint64_t fileId) const;

    // 读取文件 fileId 中 [offset, offset+len) 的原始字节，返回实际读取字节数
    // 供崩溃恢复等场景顺序扫描数据文件使用（不要求先知道记录内容）
    size_t readRaw(uint64_t fileId, uint64_t offset, void* buf, size_t len);

    // 封存 active file：关闭其句柄，使其变为 immutable（供合并使用）
    void seal();

    // 关闭当前 active file，并把编号为 fileId 的文件设为新的 active file
    bool reopenActive(uint64_t fileId);

    // 数据文件 fileId 的完整路径（{dir}/{fileId}.data）
    std::string filePath(uint64_t fileId) const;

private:
    // 打开（不存在则创建）编号为 fileId 的数据文件
    bool openFile(uint64_t fileId, File* out) const;

    // 关闭当前 active file 并新建下一个编号更大的文件
    bool rotate();

    // 扫描数据目录，返回已有的最大数据文件编号；目录为空时返回 0
    uint64_t findMaxDataFileId() const;

    std::string dir_;
    uint64_t maxFileSize_;
    uint64_t activeFileId_ = 0;
    File active_; // 当前 active file 的句柄
};

} // namespace bitcask
