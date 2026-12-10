cmake_minimum_required(VERSION 3.16)
project(bitcask_kv CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BITCASK_BUILD_TESTS "Build unit tests" ON)

# 核心库
add_library(bitcask
    src/crc32.cpp
    src/record.cpp
    src/file.cpp
    src/storage.cpp
    src/db.cpp
    src/hint.cpp
)
target_include_directories(bitcask PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(MSVC)
    target_compile_options(bitcask PRIVATE /W4)
else()
    target_compile_options(bitcask PRIVATE -Wall -Wextra)
endif()

# 基准测试工具
add_executable(bench bench/bench.cpp)
target_link_libraries(bench PRIVATE bitcask)

# 测试
if(BITCASK_BUILD_TESTS)
    enable_testing()
    include(FetchContent)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.14.0
    )
    # Windows 下统一 CRT，避免与 gtest 的运行时库不匹配
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    add_executable(record_test tests/record_test.cpp)
    target_link_libraries(record_test PRIVATE bitcask GTest::gtest_main)

    add_executable(storage_test tests/storage_test.cpp)
    target_link_libraries(storage_test PRIVATE bitcask GTest::gtest_main)

    add_executable(db_test tests/db_test.cpp)
    target_link_libraries(db_test PRIVATE bitcask GTest::gtest_main)

    include(GoogleTest)
    gtest_discover_tests(record_test)
    gtest_discover_tests(storage_test)
    gtest_discover_tests(db_test)
endif()
