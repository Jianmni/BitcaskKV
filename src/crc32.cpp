#include "bitcask/crc32.h"

#include <array>

namespace bitcask {

namespace {

using Table = std::array<uint32_t, 256>;

Table makeTable() {
    Table t{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        t[i] = c;
    }
    return t;
}

// 函数内静态初始化，C++11 起保证线程安全且只初始化一次
const Table& table() {
    static const Table t = makeTable();
    return t;
}

} // namespace

uint32_t crc32(const void* data, size_t len) {
    const auto& t = table();
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = t[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

} // namespace bitcask
