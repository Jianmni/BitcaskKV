#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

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

// ---- M4: Compaction / Hint File ----

int countDataFiles(const std::string& dir) {
    int n = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.is_regular_file() && e.path().extension() == ".data") {
            ++n;
        }
    }
    return n;
}

int countHintFiles(const std::string& dir) {
    int n = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.is_regular_file() && e.path().extension() == ".hint") {
            ++n;
        }
    }
    return n;
}

uint64_t totalDataBytes(const std::string& dir) {
    uint64_t total = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.is_regular_file() && e.path().extension() == ".data") {
            total += fs::file_size(e.path());
        }
    }
    return total;
}

TEST_F(DBTest, CompactPreservesDataAcrossReopen) {
    Options opts;
    opts.maxFileSize = 32;
    {
        DB db(opts);
        ASSERT_TRUE(db.open(dir_));
        for (int i = 0; i < 20; ++i) {
            ASSERT_TRUE(db.put("key" + std::to_string(i),
                               std::string(16, static_cast<char>('a' + i))));
        }
        ASSERT_TRUE(db.put("key0", "NEW")); // 覆盖
        ASSERT_TRUE(db.del("key1"));        // 删除

        ASSERT_TRUE(db.compact());

        EXPECT_EQ(db.get("key0"), std::optional<std::string>("NEW"));
        EXPECT_EQ(db.get("key1"), std::nullopt);
        EXPECT_EQ(db.get("key2"),
                  std::optional<std::string>(std::string(16, 'c')));
    }
    {
        Options opts;
        opts.maxFileSize = 32;
        DB db(opts);
        ASSERT_TRUE(db.open(dir_)); // 重启：走合并文件 + hint 恢复
        EXPECT_EQ(db.get("key0"), std::optional<std::string>("NEW"));
        EXPECT_EQ(db.get("key1"), std::nullopt);
        EXPECT_EQ(db.get("key2"),
                  std::optional<std::string>(std::string(16, 'c')));
    }
}

TEST_F(DBTest, CompactReclaimsSpace) {
    Options opts;
    opts.maxFileSize = 1ull << 30; // 1GB，不轮转
    DB db(opts);
    ASSERT_TRUE(db.open(dir_));

    ASSERT_TRUE(db.put("k", std::string(4096, 'x')));
    ASSERT_TRUE(db.put("k", "small")); // 旧的大 value 变垃圾
    ASSERT_TRUE(db.del("k"));          // 小 value 也变垃圾

    const uint64_t sizeBefore = totalDataBytes(dir_);
    ASSERT_TRUE(db.compact());
    const uint64_t sizeAfter = totalDataBytes(dir_);

    EXPECT_LT(sizeAfter, sizeBefore); // 垃圾被回收，磁盘占用变小
    EXPECT_EQ(db.get("k"), std::nullopt);
}

TEST_F(DBTest, CompactWritesHintFiles) {
    Options opts;
    opts.maxFileSize = 1ull << 30;
    {
        DB db(opts);
        ASSERT_TRUE(db.open(dir_));
        ASSERT_TRUE(db.put("a", "1"));
        ASSERT_TRUE(db.put("b", "2"));
        ASSERT_TRUE(db.compact());
        EXPECT_GT(countHintFiles(dir_), 0);
    }
    {
        DB db(opts);
        ASSERT_TRUE(db.open(dir_)); // 用 hint 恢复
        EXPECT_EQ(db.get("a"), std::optional<std::string>("1"));
        EXPECT_EQ(db.get("b"), std::optional<std::string>("2"));
    }
}

// ---- M5: 并发 ----

TEST_F(DBTest, ConcurrentPutDistinctKeys) {
    Options opts;
    opts.syncOnWrite = false; // 并发测试关闭刷盘，避免 fsync 拖慢
    DB db(opts);
    ASSERT_TRUE(db.open(dir_));

    const int kThreads = 8;
    const int kKeysPerThread = 500;
    std::atomic<bool> ok{true};
    std::vector<std::thread> threads;

    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&db, &ok, t]() {
            for (int i = 0; i < kKeysPerThread; ++i) {
                const std::string key =
                    "t" + std::to_string(t) + "_k" + std::to_string(i);
                const std::string value =
                    "v" + std::to_string(t) + "_" + std::to_string(i);
                if (!db.put(key, value)) {
                    ok = false;
                }
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    ASSERT_TRUE(ok.load());

    for (int t = 0; t < kThreads; ++t) {
        for (int i = 0; i < kKeysPerThread; ++i) {
            const std::string key =
                "t" + std::to_string(t) + "_k" + std::to_string(i);
            const std::string value =
                "v" + std::to_string(t) + "_" + std::to_string(i);
            EXPECT_EQ(db.get(key), std::optional<std::string>(value));
        }
    }
}

TEST_F(DBTest, ConcurrentReadsSeeWholeValues) {
    Options opts;
    opts.syncOnWrite = false;
    DB db(opts);
    ASSERT_TRUE(db.open(dir_));

    const std::string key = "k";
    ASSERT_TRUE(db.put(key, "AAAA")); // 先写入一个完整值

    const int kIters = 3000;
    std::atomic<bool> stop{false};
    std::thread writer([&db, &stop, &key]() {
        for (int i = 0; i < kIters; ++i) {
            db.put(key, (i % 2 == 0) ? "AAAA" : "BBBB");
        }
        stop = true;
    });

    std::atomic<bool> ok{true};
    std::vector<std::thread> readers;
    for (int r = 0; r < 4; ++r) {
        readers.emplace_back([&db, &stop, &ok, &key]() {
            while (!stop.load()) {
                const auto v = db.get(key);
                // 读到的必须是完整值（旧值或新值），不能是残缺/混合值
                if (v.has_value() && *v != "AAAA" && *v != "BBBB") {
                    ok = false;
                    break;
                }
            }
        });
    }

    writer.join();
    for (auto& th : readers) {
        th.join();
    }
    EXPECT_TRUE(ok.load());
}

} // namespace
} // namespace bitcask
