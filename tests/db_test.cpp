#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

#include "bitcask/db.h"

namespace bitcask {
namespace {

namespace fs = std::filesystem;

class DBTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
        dir_ = (fs::temp_directory_path() /
                ("bitcask_kv_db_test_" + std::to_string(ts)))
                   .string();
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    std::string dir_;
};

TEST_F(DBTest, PutAndGet) {
    DB db;
    ASSERT_TRUE(db.open(dir_));
    ASSERT_TRUE(db.put("name", "Alice"));
    EXPECT_EQ(db.get("name"), std::optional<std::string>("Alice"));
}

TEST_F(DBTest, GetMissingKeyReturnsNullopt) {
    DB db;
    ASSERT_TRUE(db.open(dir_));
    EXPECT_EQ(db.get("nope"), std::nullopt);
}

TEST_F(DBTest, OverwriteReturnsLatest) {
    DB db;
    ASSERT_TRUE(db.open(dir_));
    ASSERT_TRUE(db.put("k", "v1"));
    ASSERT_TRUE(db.put("k", "v2"));
    EXPECT_EQ(db.get("k"), std::optional<std::string>("v2"));
}

TEST_F(DBTest, DeleteRemovesKey) {
    DB db;
    ASSERT_TRUE(db.open(dir_));
    ASSERT_TRUE(db.put("k", "v"));
    ASSERT_TRUE(db.del("k"));
    EXPECT_EQ(db.get("k"), std::nullopt);
}

TEST_F(DBTest, EmptyValueRoundTrip) {
    DB db;
    ASSERT_TRUE(db.open(dir_));
    ASSERT_TRUE(db.put("empty", ""));
    EXPECT_EQ(db.get("empty"), std::optional<std::string>(""));
}

TEST_F(DBTest, RecoverAfterReopen) {
    {
        DB db;
        ASSERT_TRUE(db.open(dir_));
        ASSERT_TRUE(db.put("a", "1"));
        ASSERT_TRUE(db.put("b", "2"));
        ASSERT_TRUE(db.put("a", "3")); // 覆盖 a
        ASSERT_TRUE(db.del("b"));      // 删除 b
        ASSERT_TRUE(db.put("c", "4"));
    }
    {
        DB db;
        ASSERT_TRUE(db.open(dir_));
        EXPECT_EQ(db.get("a"), std::optional<std::string>("3"));
        EXPECT_EQ(db.get("b"), std::nullopt); // 被删除的 key 不能复活
        EXPECT_EQ(db.get("c"), std::optional<std::string>("4"));
    }
}

TEST_F(DBTest, RecoverAcrossMultipleFiles) {
    // 用小阈值强制轮转，让覆盖/删除跨越多个数据文件
    {
        Options opts;
        opts.maxFileSize = 16;
        DB db(opts);
        ASSERT_TRUE(db.open(dir_));
        ASSERT_TRUE(db.put("k", std::string(16, 'a')));
        ASSERT_TRUE(db.put("k", std::string(16, 'b'))); // 落到另一个文件
        ASSERT_TRUE(db.put("other", std::string(16, 'c')));
    }
    {
        Options opts;
        opts.maxFileSize = 16;
        DB db(opts);
        ASSERT_TRUE(db.open(dir_));
        EXPECT_EQ(db.get("k"), std::optional<std::string>(std::string(16, 'b')));
        EXPECT_EQ(db.get("other"),
                  std::optional<std::string>(std::string(16, 'c')));
    }
}

} // namespace
} // namespace bitcask
