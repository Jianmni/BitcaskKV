#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bitcask {

// valsz 取 -1 表示删除墓碑（tombstone），此时不写入 value 部分
inline constexpr int32_t kTombstone = -1;

// 记录头部固定字节数：crc(4) + tstamp(8) + keysz(4) + valsz(4)
inline constexpr size_t kRecordHeaderSize = 4 + 8 + 4 + 4;

// 磁盘上的单条记录：
//   CRC(4B) | tstamp(8B) | keysz(4B) | valsz(4B) | key | value
// CRC 覆盖从 tstamp 到 value 结尾的所有字节。
struct Record {
    uint64_t timestamp = 0;
    std::string key;
    std::string value;
    bool deleted = false; // true 表示墓碑记录，value 为空
};

// 将记录序列化为磁盘字节流（含 CRC 头）
std::vector<uint8_t> encodeRecord(const Record& record);

// 从 data[0] 开始解析一条记录。
// 成功返回 true，并通过 out 返回解析结果、通过 consumed 返回该记录占用的字节数。
// CRC 校验失败或数据不完整时返回 false。
bool decodeRecord(const uint8_t* data, size_t len, Record* out, size_t* consumed);

} // namespace bitcask
