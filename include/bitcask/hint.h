#pragma once

// Hint File：数据文件的旁挂索引，用于加速启动时的 keydir 重建。
//
// 每个数据文件可对应一个 hint 文件（{fileId}.hint），里面只记录 key 的位置与
// 元信息、不重复存 value。启动恢复时，若某文件的 hint 文件存在且有效，就据此
// 直接重建 keydir，跳过对数据文件 value 的逐条扫描（大文件可显著加速）。
//
// hint 文件由 merge/compaction 在写完合并数据文件后生成，因此其中的 key 都是
// live key（不包含 tombstone，也不含被覆盖的旧版本）。
//
// 单条 hint 记录格式（小端）：
//     keysz(4) | valsz(4) | offset(8) | tstamp(8) | key
//
// 读取方可用 keysz、valsz 反推整条记录的总长度（= header + keysz + valsz），
// 从而重建出 keydir 所需的 Position{fileId, offset, size}。

#include <cstdint>
#include <string>
#include <vector>

namespace bitcask {

struct HintEntry {
    std::string key;
    int32_t valsz = 0;   // value 大小（字节）；live key 恒 >= 0
    uint64_t offset = 0; // 记录在数据文件内的起始字节偏移
    uint64_t timestamp = 0;
};

// 写 {dir}/{fileId}.hint。原子写：先写临时文件，再重命名覆盖。
// 成功返回 true。
bool writeHintFile(const std::string& dir, uint64_t fileId,
                   const std::vector<HintEntry>& entries);

// 读 {dir}/{fileId}.hint。文件不存在、为空或格式损坏时返回 false
// （调用方应回退到全量扫描数据文件）。
bool readHintFile(const std::string& dir, uint64_t fileId,
                  std::vector<HintEntry>* entries);

// hint 文件的完整路径。
std::string hintFilePath(const std::string& dir, uint64_t fileId);

} // namespace bitcask
