// Bitcask KV 简易基准测试工具。
//
// 用法：bench [dir] [numOps] [valueSize] [sync=0|1]
//   - dir        数据目录（默认 bench_data，会先清空）
//   - numOps     每种操作的次数（默认 100000）
//   - valueSize  value 字节数（默认 100）
//   - sync       是否每次写刷盘（默认 0）
//
// 输出顺序写、顺序读、随机读的吞吐（ops/s）。
// 对比 sync=0 与 sync=1 的写吞吐，可以直观看出 fsync 的代价。

#include "bitcask/db.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>

using namespace bitcask;

namespace {

double nowSeconds() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(steady_clock::now().time_since_epoch())
        .count();
}

std::string makeValue(size_t size, int seed) {
    std::string v(size, 'x');
    for (size_t i = 0; i < size; ++i) {
        v[i] = static_cast<char>('a' + (seed + static_cast<int>(i)) % 26);
    }
    return v;
}

double rate(int ops, double secs) {
    return secs > 0.0 ? static_cast<double>(ops) / secs : 0.0;
}

} // namespace

int main(int argc, char** argv) {
    std::string dir = "bench_data";
    int numOps = 100000;
    int valueSize = 100;
    bool syncOnWrite = false;

    if (argc > 1) dir = argv[1];
    if (argc > 2) numOps = std::atoi(argv[2]);
    if (argc > 3) valueSize = std::atoi(argv[3]);
    if (argc > 4) syncOnWrite = std::atoi(argv[4]) != 0;

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    Options opts;
    opts.syncOnWrite = syncOnWrite;

    DB db(opts);
    if (!db.open(dir)) {
        std::fprintf(stderr, "open failed\n");
        return 1;
    }

    const std::string value = makeValue(static_cast<size_t>(valueSize), 42);

    // 顺序写
    double t0 = nowSeconds();
    for (int i = 0; i < numOps; ++i) {
        const std::string key = "key" + std::to_string(i);
        if (!db.put(key, value)) {
            std::fprintf(stderr, "put failed at %d\n", i);
            return 1;
        }
    }
    double t1 = nowSeconds();
    double secs = t1 - t0;
    std::printf("Sequential Put: %d ops in %.3f s => %.0f ops/s (sync=%d, value=%dB)\n",
                numOps, secs, rate(numOps, secs), syncOnWrite ? 1 : 0, valueSize);

    // 顺序读
    t0 = nowSeconds();
    int found = 0;
    for (int i = 0; i < numOps; ++i) {
        const std::string key = "key" + std::to_string(i);
        if (db.get(key).has_value()) {
            ++found;
        }
    }
    t1 = nowSeconds();
    secs = t1 - t0;
    std::printf("Sequential Get: %d ops (found=%d) in %.3f s => %.0f ops/s\n",
                numOps, found, secs, rate(numOps, secs));

    // 随机读
    std::mt19937 rng(12345);
    std::uniform_int_distribution<int> dist(0, numOps - 1);
    t0 = nowSeconds();
    found = 0;
    for (int i = 0; i < numOps; ++i) {
        const std::string key = "key" + std::to_string(dist(rng));
        if (db.get(key).has_value()) {
            ++found;
        }
    }
    t1 = nowSeconds();
    secs = t1 - t0;
    std::printf("Random Get:     %d ops (found=%d) in %.3f s => %.0f ops/s\n",
                numOps, found, secs, rate(numOps, secs));

    return 0;
}
