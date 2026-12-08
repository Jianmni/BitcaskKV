#pragma once

#include <cstddef>
#include <cstdint>

namespace bitcask {

// 标准 CRC-32 (IEEE 802.3, 多项式 0xEDB88320 反射形式)
uint32_t crc32(const void* data, size_t len);

} // namespace bitcask
