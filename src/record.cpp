#include "bitcask/record.h"

#include "bitcask/crc32.h"

#include <cstring>
#include <utility>

namespace bitcask {

namespace {

// crc(4) + tstamp(8) + keysz(4) + valsz(4)
constexpr size_t kHeaderSize = 4 + 8 + 4 + 4;

void putU32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

uint32_t getU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void putU64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
    }
}

uint64_t getU64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (8 * i);
    }
    return v;
}

} // namespace

std::vector<uint8_t> encodeRecord(const Record& record) {
    const int32_t valsz =
        record.deleted ? kTombstone : static_cast<int32_t>(record.value.size());
    const size_t valueLen = record.deleted ? 0 : record.value.size();
    const size_t total = kHeaderSize + record.key.size() + valueLen;

    std::vector<uint8_t> buf(total);

    putU64(buf.data() + 4, record.timestamp);
    putU32(buf.data() + 12, static_cast<uint32_t>(record.key.size()));
    putU32(buf.data() + 16, static_cast<uint32_t>(valsz));
    std::memcpy(buf.data() + 20, record.key.data(), record.key.size());
    if (!record.deleted && !record.value.empty()) {
        std::memcpy(buf.data() + 20 + record.key.size(), record.value.data(),
                    record.value.size());
    }

    const uint32_t crc = crc32(buf.data() + 4, total - 4);
    putU32(buf.data(), crc);
    return buf;
}

bool decodeRecord(const uint8_t* data, size_t len, Record* out, size_t* consumed) {
    if (data == nullptr || len < kHeaderSize) {
        return false;
    }

    const uint64_t timestamp = getU64(data + 4);
    const uint32_t keysz = getU32(data + 12);
    const int32_t valsz = static_cast<int32_t>(getU32(data + 16));

    const size_t valueLen = (valsz >= 0) ? static_cast<size_t>(valsz) : 0;
    const size_t total = kHeaderSize + static_cast<size_t>(keysz) + valueLen;
    if (len < total) {
        return false;
    }

    const uint32_t expected = getU32(data);
    const uint32_t actual = crc32(data + 4, total - 4);
    if (expected != actual) {
        return false;
    }

    Record r;
    r.timestamp = timestamp;
    r.key.assign(reinterpret_cast<const char*>(data + 20), keysz);
    r.deleted = (valsz < 0);
    if (!r.deleted && valueLen > 0) {
        r.value.assign(reinterpret_cast<const char*>(data + 20 + keysz), valueLen);
    }

    if (out != nullptr) {
        *out = std::move(r);
    }
    if (consumed != nullptr) {
        *consumed = total;
    }
    return true;
}

} // namespace bitcask
