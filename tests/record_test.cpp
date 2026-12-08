#include <gtest/gtest.h>

#include "bitcask/crc32.h"
#include "bitcask/record.h"

using namespace bitcask;

TEST(Crc32Test, KnownCheckValue) {
    // 标准 CRC-32 校验值：对 "123456789" 计算应为 0xCBF43926
    const char* s = "123456789";
    EXPECT_EQ(crc32(s, 9), 0xCBF43926u);
}

TEST(RecordTest, EncodeDecodeRoundTrip) {
    Record in;
    in.timestamp = 1700000000;
    in.key = "hello";
    in.value = "world";
    in.deleted = false;

    const auto bytes = encodeRecord(in);

    Record out;
    size_t consumed = 0;
    ASSERT_TRUE(decodeRecord(bytes.data(), bytes.size(), &out, &consumed));
    EXPECT_EQ(consumed, bytes.size());
    EXPECT_EQ(out.timestamp, in.timestamp);
    EXPECT_EQ(out.key, in.key);
    EXPECT_EQ(out.value, in.value);
    EXPECT_FALSE(out.deleted);
}

TEST(RecordTest, EmptyValueRoundTrip) {
    Record in;
    in.key = "k";
    in.value = "";
    const auto bytes = encodeRecord(in);

    Record out;
    ASSERT_TRUE(decodeRecord(bytes.data(), bytes.size(), &out, nullptr));
    EXPECT_EQ(out.value, "");
    EXPECT_FALSE(out.deleted);
}

TEST(RecordTest, TombstoneRoundTrip) {
    Record in;
    in.timestamp = 1;
    in.key = "gone";
    in.deleted = true;
    const auto bytes = encodeRecord(in);

    Record out;
    ASSERT_TRUE(decodeRecord(bytes.data(), bytes.size(), &out, nullptr));
    EXPECT_TRUE(out.deleted);
    EXPECT_EQ(out.value.size(), 0u);
}

TEST(RecordTest, CrcCorruptionDetected) {
    Record in;
    in.timestamp = 1;
    in.key = "k";
    in.value = "v";
    auto bytes = encodeRecord(in);

    // 翻转 value 最后一个字节的某一位
    bytes[bytes.size() - 1] ^= 0xFFu;

    Record out;
    EXPECT_FALSE(decodeRecord(bytes.data(), bytes.size(), &out, nullptr));
}

TEST(RecordTest, TruncatedInputRejected) {
    Record in;
    in.key = "key";
    in.value = "value";
    const auto bytes = encodeRecord(in);

    Record out;
    EXPECT_FALSE(decodeRecord(bytes.data(), bytes.size() - 1, &out, nullptr));
}
