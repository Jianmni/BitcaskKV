#include "bitcask/file.h"

namespace bitcask {

namespace {

// 将 UTF-8 路径转为 UTF-16，供 CreateFileW 使用（支持非 ASCII 路径）。
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) {
        return std::wstring();
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(),
                                      static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        &w[0], n);
    return w;
}

} // namespace

File::~File() {
    close();
}

File::File(File&& other) noexcept
    : handle_(other.handle_), path_(std::move(other.path_)) {
    other.handle_ = INVALID_HANDLE_VALUE;
}

File& File::operator=(File&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        path_ = std::move(other.path_);
        other.handle_ = INVALID_HANDLE_VALUE;
    }
    return *this;
}

bool File::open(const std::string& path) {
    close();

    const std::wstring wpath = utf8ToWide(path);
    HANDLE h = CreateFileW(wpath.c_str(),
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ,
                           nullptr,
                           OPEN_ALWAYS, // 存在则打开，不存在则创建
                           FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    handle_ = h;
    path_ = path;
    return true;
}

void File::close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    path_.clear();
}

bool File::writeAt(uint64_t offset, const void* data, size_t len) {
    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }

    OVERLAPPED ov{};
    ov.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFull);
    ov.OffsetHigh = static_cast<DWORD>(offset >> 32);

    DWORD written = 0;
    if (!WriteFile(handle_, data, static_cast<DWORD>(len), &written, &ov)) {
        return false;
    }
    return written == len;
}

size_t File::readAt(uint64_t offset, void* buf, size_t len) {
    if (handle_ == INVALID_HANDLE_VALUE) {
        return 0;
    }

    OVERLAPPED ov{};
    ov.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFull);
    ov.OffsetHigh = static_cast<DWORD>(offset >> 32);

    DWORD read = 0;
    if (!ReadFile(handle_, buf, static_cast<DWORD>(len), &read, &ov)) {
        // 读到文件末尾（越界）时返回已读到的字节数，而不是当失败处理
        if (GetLastError() == ERROR_HANDLE_EOF) {
            return read;
        }
        return 0;
    }
    return read;
}

uint64_t File::size() const {
    if (handle_ == INVALID_HANDLE_VALUE) {
        return 0;
    }
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(handle_, &li)) {
        return 0;
    }
    return static_cast<uint64_t>(li.QuadPart);
}

bool File::sync() {
    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    return FlushFileBuffers(handle_) != 0;
}

} // namespace bitcask
