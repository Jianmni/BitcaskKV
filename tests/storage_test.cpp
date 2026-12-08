#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <vector>

#include "bitcask/storage.h"

namespace bitcask {
namespace {

namespace fs = std::filesystem;

class StorageTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
        dir_ = (fs::temp_directory_path() /
                ("bitcask_kv_test_" + std::to_string(ts)))
                   .string();
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    std::string dir_;
    Position pos_;
};

TEST_F(StorageTest, AppendAndReadRoundTrip) {
    Storage s;
    ASSERT_TRUE(s.open(dir_));

    const std::vector<uint8_t> data = {'h', 'e', 'l', 'l', 'o'};
    Position pos;
    ASSERT_TRUE(s.append(data, &pos));

    std::vector<uint8_t> out;
    ASSERT_TRUE(s.read(pos, &out));
    EXPECT_EQ(out, data);
    EXPECT_EQ(pos.fileId, 1u);
}

TEST_F(StorageTest, MultipleAppendsAreSequential) {
    Storage s;
    ASSERT_TRUE(s.open(dir_));

    const std::vector<uint8_t> a = {'a', 'a'};
    const std::vector<uint8_t> b = {'b', 'b', 'b'};
    const std::vector<uint8_t> c = {'c'};

    Position pa, pb, pc;
    ASSERT_TRUE(s.append(a, &pa));
    ASSERT_TRUE(s.append(b, &pb));
    ASSERT_TRUE(s.append(c, &pc));

    // 同一文件内顺序追加，偏移依次递增
    EXPECT_EQ(pa.fileId, pb.fileId);
    EXPECT_EQ(pa.fileId, pc.fileId);
    EXPECT_EQ(pb.offset, pa.offset + pa.size);
    EXPECT_EQ(pc.offset, pb.offset + pb.size);

    std::vector<uint8_t> out;
    ASSERT_TRUE(s.read(pa, &out));
    EXPECT_EQ(out, a);
    ASSERT_TRUE(s.read(pc, &out));
    EXPECT_EQ(out, c);
}

TEST_F(StorageTest, PersistAcrossReopen) {
    const std::vector<uint8_t> data = {'p', 'e', 'r', 's', 'i', 's', 't'};
    {
        Storage s;
        ASSERT_TRUE(s.open(dir_));
        ASSERT_TRUE(s.append(data, &pos_));
    }
    {
        // 模拟重启：重新打开同一目录，active file 应恢复到已有文件
        Storage s;
        ASSERT_TRUE(s.open(dir_));
        EXPECT_EQ(s.activeFileId(), 1u);

        std::vector<uint8_t> out;
        ASSERT_TRUE(s.read(pos_, &out));
        EXPECT_EQ(out, data);
    }
}

TEST_F(StorageTest, RotateWhenFileExceedsMaxSize) {
    Storage s(16); // 很小的阈值，强制触发轮转
    ASSERT_TRUE(s.open(dir_));

    const std::vector<uint8_t> d1(16, 'a');
    const std::vector<uint8_t> d2(16, 'b');
    const std::vector<uint8_t> d3(16, 'c');

    Position p1, p2, p3;
    ASSERT_TRUE(s.append(d1, &p1));
    ASSERT_TRUE(s.append(d2, &p2));
    ASSERT_TRUE(s.append(d3, &p3));

    // 第一个文件写满 16 字节后，后续 append 应落在编号更大的文件
    EXPECT_LT(p1.fileId, p2.fileId);
    EXPECT_LT(p2.fileId, p3.fileId);

    std::vector<uint8_t> out;
    ASSERT_TRUE(s.read(p1, &out));
    EXPECT_EQ(out, d1);
    ASSERT_TRUE(s.read(p2, &out));
    EXPECT_EQ(out, d2);
    ASSERT_TRUE(s.read(p3, &out));
    EXPECT_EQ(out, d3);
}

} // namespace
} // namespace bitcask
