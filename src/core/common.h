// OBELISK — shared helpers (string conversion, file helpers, RAII handles)
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace obk {

inline std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

inline std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// RAII wrapper for kernel file handles
class FileHandle {
public:
    FileHandle() = default;
    explicit FileHandle(HANDLE h) : h_(h) {}
    ~FileHandle() { Close(); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    FileHandle(FileHandle&& o) noexcept : h_(o.h_) { o.h_ = INVALID_HANDLE_VALUE; }
    FileHandle& operator=(FileHandle&& o) noexcept {
        if (this != &o) { Close(); h_ = o.h_; o.h_ = INVALID_HANDLE_VALUE; }
        return *this;
    }
    void Close() {
        if (h_ != INVALID_HANDLE_VALUE && h_ != nullptr) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
    }
    bool Valid() const { return h_ != INVALID_HANDLE_VALUE && h_ != nullptr; }
    HANDLE Get() const { return h_; }

    static FileHandle OpenRead(const std::wstring& path) {
        return FileHandle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    }
    static FileHandle Create(const std::wstring& path) {
        return FileHandle(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    }
    static FileHandle OpenAppend(const std::wstring& path) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER z{}; SetFilePointerEx(h, z, nullptr, FILE_END);
        }
        return FileHandle(h);
    }

    bool Write(const void* data, size_t size) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        while (size > 0) {
            DWORD chunk = (DWORD)(size > 0x40000000 ? 0x40000000 : size), written = 0;
            if (!WriteFile(h_, p, chunk, &written, nullptr) || written != chunk) return false;
            p += written; size -= written;
        }
        return true;
    }
    bool Read(void* data, size_t size) {
        uint8_t* p = static_cast<uint8_t*>(data);
        while (size > 0) {
            DWORD chunk = (DWORD)(size > 0x40000000 ? 0x40000000 : size), got = 0;
            if (!ReadFile(h_, p, chunk, &got, nullptr) || got == 0) return false;
            p += got; size -= got;
        }
        return true;
    }
    template <class T> bool WriteT(const T& v) { return Write(&v, sizeof(T)); }
    template <class T> bool ReadT(T& v) { return Read(&v, sizeof(T)); }

    uint64_t Size() const { LARGE_INTEGER li{}; GetFileSizeEx(h_, &li); return (uint64_t)li.QuadPart; }
    uint64_t Tell() const {
        LARGE_INTEGER z{}, pos{}; SetFilePointerEx(h_, z, &pos, FILE_CURRENT); return (uint64_t)pos.QuadPart;
    }
    bool Seek(uint64_t off) { LARGE_INTEGER li; li.QuadPart = (LONGLONG)off; return SetFilePointerEx(h_, li, nullptr, FILE_BEGIN) != 0; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

inline bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out) {
    FileHandle f = FileHandle::OpenRead(path);
    if (!f.Valid()) return false;
    uint64_t sz = f.Size();
    if (sz > (512ull << 20)) return false;
    out.resize((size_t)sz);
    return sz == 0 || f.Read(out.data(), (size_t)sz);
}

inline bool WriteWholeFile(const std::wstring& path, const void* data, size_t size) {
    FileHandle f = FileHandle::Create(path);
    return f.Valid() && (size == 0 || f.Write(data, size));
}

inline bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
inline bool DirExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Creates every directory along the path (accepts both '\\' and '/').
inline bool CreateDirectoryTree(const std::wstring& path) {
    if (path.empty()) return false;
    std::wstring cur;
    for (size_t i = 0; i < path.size(); ++i) {
        wchar_t c = path[i] == L'/' ? L'\\' : path[i];
        cur.push_back(c);
        if (c == L'\\' && cur.size() > 3) CreateDirectoryW(cur.c_str(), nullptr);
    }
    CreateDirectoryW(cur.c_str(), nullptr);
    return DirExists(cur);
}

inline std::wstring PathJoin(std::wstring a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() != L'\\' && a.back() != L'/') a.push_back(L'\\');
    return a + b;
}
inline std::wstring PathFileName(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}
inline std::wstring PathParent(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring() : p.substr(0, s);
}

inline std::wstring GetSelfPath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
        if (n < buf.size()) { buf.resize(n); return buf; }
        buf.resize(buf.size() * 2);
    }
}

inline std::wstring ExpandEnv(const std::wstring& s) {
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (n == 0) return s;
    std::wstring out(n, L'\0');
    DWORD w = ExpandEnvironmentStringsW(s.c_str(), &out[0], n);
    if (w == 0) return s;
    if (w <= out.size() && out[w - 1] == L'\0') out.resize(w - 1);
    return out;
}

inline std::wstring FormatBytes(uint64_t b) {
    wchar_t buf[64];
    if (b < 1024) swprintf(buf, 64, L"%llu B", (unsigned long long)b);
    else if (b < 1024ull * 1024) swprintf(buf, 64, L"%.1f KB", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024) swprintf(buf, 64, L"%.2f MB", b / (1024.0 * 1024.0));
    else swprintf(buf, 64, L"%.2f GB", b / (1024.0 * 1024.0 * 1024.0));
    return buf;
}

} // namespace obk
