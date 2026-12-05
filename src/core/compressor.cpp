#include "compressor.h"
#include <mutex>
#include <algorithm>
#include <set>
#include <cwctype>

namespace obk {

#ifndef COMPRESSION_FORMAT_LZNT1
#define COMPRESSION_FORMAT_LZNT1 0x0002
#endif
#ifndef COMPRESSION_ENGINE_STANDARD
#define COMPRESSION_ENGINE_STANDARD 0x0000
#endif
#ifndef COMPRESSION_ENGINE_MAXIMUM
#define COMPRESSION_ENGINE_MAXIMUM 0x0100
#endif

static const LONG kStatusSuccess = 0;
static const LONG kStatusBufferAllZeros = 0x00000117;
static const uint32_t kChunkSize = 1u << 20;          // 1 MiB processing blocks
static const uint32_t kMaxChunkSize = 64u << 20;      // sanity cap when reading
static const char kArchiveMagic[8] = {'O', 'B', 'A', 'R', 'C', '0', '0', '1'};

#pragma pack(push, 1)
struct ArchiveHeader {
    char magic[8];
    uint32_t fileCount;
    uint32_t reserved;
    uint64_t totalOriginal;
};
struct ChunkHeader {
    uint32_t rawSize;
    uint32_t storedSize;
    uint8_t flags;
};
#pragma pack(pop)

enum : uint8_t { kChunkLznt1 = 0, kChunkRaw = 1, kChunkZero = 2 };

// ---------------------------------------------------------------- CRC32 (IEEE 802.3)
static uint32_t g_crcTable[256];
static std::once_flag g_crcOnce;

uint32_t Crc32Update(uint32_t crc, const void* data, size_t len) {
    std::call_once(g_crcOnce, [] {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            g_crcTable[i] = c;
        }
    });
    const uint8_t* p = static_cast<const uint8_t*>(data);
    crc = ~crc;
    while (len--) crc = g_crcTable[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

bool Crc32File(const std::wstring& path, uint32_t& outCrc) {
    FileHandle f = FileHandle::OpenRead(path);
    if (!f.Valid()) return false;
    std::vector<uint8_t> buf(kChunkSize);
    uint32_t crc = 0;
    uint64_t left = f.Size();
    while (left) {
        uint32_t n = (uint32_t)std::min<uint64_t>(left, buf.size());
        if (!f.Read(buf.data(), n)) return false;
        crc = Crc32Update(crc, buf.data(), n);
        left -= n;
    }
    outCrc = crc;
    return true;
}

// ---------------------------------------------------------------- LZNT1 via ntdll
static std::mutex g_compressMutex;

Lznt1& Lznt1::Instance() {
    static Lznt1 inst;
    return inst;
}

Lznt1::Lznt1() {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) return;
    wsSize_ = reinterpret_cast<PfnWsSize>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetCompressionWorkSpaceSize")));
    compress_ = reinterpret_cast<PfnCompress>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlCompressBuffer")));
    decompress_ = reinterpret_cast<PfnDecompress>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlDecompressBuffer")));
    if (!Available()) return;
    ULONG bufWs = 0, fragWs = 0;
    format_ = COMPRESSION_FORMAT_LZNT1 | COMPRESSION_ENGINE_MAXIMUM;
    if (wsSize_(format_, &bufWs, &fragWs) != kStatusSuccess) {
        format_ = COMPRESSION_FORMAT_LZNT1 | COMPRESSION_ENGINE_STANDARD;  // graceful fallback
        if (wsSize_(format_, &bufWs, &fragWs) != kStatusSuccess) { compress_ = nullptr; return; }
    }
    workspace_.resize(bufWs ? bufWs : 4096);
}

bool Lznt1::Compress(const uint8_t* src, uint32_t srcLen, std::vector<uint8_t>& dst, uint32_t& outLen, bool& outAllZero) {
    outAllZero = false;
    outLen = 0;
    if (srcLen == 0) { outAllZero = true; return true; }
    if (!Available()) return false;
    std::lock_guard<std::mutex> lock(g_compressMutex);
    size_t cap = (size_t)srcLen + srcLen / 8 + 4096;
    if (dst.size() < cap) dst.resize(cap);
    ULONG finalSize = 0;
    LONG st = compress_(format_, const_cast<PUCHAR>(src), srcLen, dst.data(), (ULONG)dst.size(), 4096, &finalSize, workspace_.data());
    if (st == kStatusBufferAllZeros) { outAllZero = true; return true; }
    if (st != kStatusSuccess) return false;
    outLen = finalSize;
    return true;
}

bool Lznt1::Decompress(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstLen) {
    if (!decompress_) return false;
    ULONG finalSize = 0;
    LONG st = decompress_(COMPRESSION_FORMAT_LZNT1, dst, dstLen, const_cast<PUCHAR>(src), srcLen, &finalSize);
    return st == kStatusSuccess && finalSize == dstLen;
}

// ---------------------------------------------------------------- source collection
static void CollectDir(const std::wstring& dir, const std::wstring& rel, std::vector<ArchiveSource>& out, uint64_t& total) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(PathJoin(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::pair<std::wstring, bool>> items;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // avoid junction loops
        items.emplace_back(fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(items.begin(), items.end());
    for (auto& it : items) {
        std::wstring abs = PathJoin(dir, it.first), r = rel.empty() ? it.first : rel + L"\\" + it.first;
        if (it.second) {
            CollectDir(abs, r, out, total);
        } else {
            WIN32_FILE_ATTRIBUTE_DATA ad{};
            if (GetFileAttributesExW(abs.c_str(), GetFileExInfoStandard, &ad))
                total += ((uint64_t)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
            out.push_back({abs, r});
        }
    }
}

static std::wstring LowerKey(const std::wstring& s) {
    std::wstring o = s;
    if (!o.empty()) CharLowerBuffW(&o[0], (DWORD)o.size());
    return o;
}

void CollectSources(const std::vector<std::wstring>& inputs, std::vector<ArchiveSource>& out, uint64_t* totalBytes) {
    std::vector<ArchiveSource> raw;
    uint64_t ignored = 0;
    for (const auto& in : inputs) {
        std::wstring p = in;
        while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        if (DirExists(p)) {
            CollectDir(p, PathFileName(p), raw, ignored);
        } else if (FileExists(p)) {
            raw.push_back({p, PathFileName(p)});
        }
    }
    // Deduplicate relative paths (preserving first occurrence) so duplicate inputs never corrupt archives.
    std::set<std::wstring> seen;
    uint64_t total = 0;
    for (auto& s : raw) {
        if (!seen.insert(LowerKey(s.relativePath)).second) continue;
        WIN32_FILE_ATTRIBUTE_DATA ad{};
        if (GetFileAttributesExW(s.absolutePath.c_str(), GetFileExInfoStandard, &ad))
            total += ((uint64_t)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
        out.push_back(std::move(s));
    }
    if (totalBytes) *totalBytes = total;
}

// ---------------------------------------------------------------- writing
bool WriteArchive(FileHandle& out, const std::vector<ArchiveSource>& files, ArchiveStats& stats,
                  const ProgressFn& progress, const std::atomic<bool>* cancel, std::wstring& error) {
    Lznt1& lz = Lznt1::Instance();
    if (!lz.Available()) { error = L"ntdll LZNT1 API kullanılamıyor."; return false; }

    stats = ArchiveStats{};
    uint64_t start = out.Tell();

    // Pre-compute total for progress.
    uint64_t total = 0;
    for (auto& f : files) {
        WIN32_FILE_ATTRIBUTE_DATA ad{};
        if (GetFileAttributesExW(f.absolutePath.c_str(), GetFileExInfoStandard, &ad))
            total += ((uint64_t)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
    }

    ArchiveHeader hdr{};
    memcpy(hdr.magic, kArchiveMagic, 8);
    hdr.fileCount = (uint32_t)files.size();
    hdr.totalOriginal = total;
    if (!out.WriteT(hdr)) { error = L"Arşiv başlığı yazılamadı."; return false; }

    std::vector<uint8_t> raw(kChunkSize), comp;
    uint64_t done = 0, realTotal = 0;

    for (const auto& f : files) {
        if (cancel && cancel->load()) { error = L"İptal edildi."; return false; }
        FileHandle in = FileHandle::OpenRead(f.absolutePath);
        if (!in.Valid()) { error = L"Dosya açılamadı: " + f.absolutePath; return false; }
        uint64_t size = in.Size();
        if (progress) progress(done, total, f.relativePath);

        std::string path8 = ToUtf8(f.relativePath);
        if (path8.size() > 0xFFFF) { error = L"Yol çok uzun: " + f.relativePath; return false; }
        uint16_t plen = (uint16_t)path8.size();
        uint32_t chunkCount = (uint32_t)((size + kChunkSize - 1) / kChunkSize);

        // Entry header: we patch compressedSize + crc after streaming the chunks.
        uint64_t metaPos = 0;
        uint64_t zero64 = 0; uint32_t zero32 = 0;
        bool hdrOk = out.WriteT(plen) && (plen == 0 || out.Write(path8.data(), plen));
        metaPos = out.Tell();
        hdrOk = hdrOk && out.WriteT(size) && out.WriteT(zero64) && out.WriteT(zero32) && out.WriteT(chunkCount);
        if (!hdrOk) { error = L"Arşiv yazılamadı (disk dolu olabilir)."; return false; }

        uint64_t dataStart = out.Tell();
        uint32_t crc = 0;
        uint64_t left = size;
        while (left) {
            if (cancel && cancel->load()) { error = L"İptal edildi."; return false; }
            uint32_t n = (uint32_t)std::min<uint64_t>(left, kChunkSize);
            if (!in.Read(raw.data(), n)) { error = L"Okuma hatası: " + f.absolutePath; return false; }
            crc = Crc32Update(crc, raw.data(), n);

            uint32_t clen = 0; bool allZero = false;
            ChunkHeader ch{n, 0, kChunkRaw};
            bool ok = lz.Compress(raw.data(), n, comp, clen, allZero);
            if (ok && allZero) { ch.flags = kChunkZero; ch.storedSize = 0; }
            else if (ok && clen > 0 && clen < n) { ch.flags = kChunkLznt1; ch.storedSize = clen; }
            else { ch.flags = kChunkRaw; ch.storedSize = n; }

            bool w = out.WriteT(ch);
            if (ch.flags == kChunkLznt1) w = w && out.Write(comp.data(), clen);
            else if (ch.flags == kChunkRaw) w = w && out.Write(raw.data(), n);
            if (!w) { error = L"Arşiv yazılamadı (disk dolu olabilir)."; return false; }

            left -= n; done += n; realTotal += n;
            if (progress) progress(done, total, f.relativePath);
        }
        uint64_t dataEnd = out.Tell();
        uint64_t csize = dataEnd - dataStart;
        if (!out.Seek(metaPos + 8) || !out.WriteT(csize) || !out.WriteT(crc) || !out.Seek(dataEnd)) {
            error = L"Arşiv üstverisi güncellenemedi."; return false;
        }
        stats.fileCount++;
    }
    stats.totalOriginal = realTotal;
    stats.totalWritten = out.Tell() - start;
    if (realTotal != total) {  // file changed size during packaging: patch header total
        uint64_t endPos = out.Tell();
        out.Seek(start + offsetof(ArchiveHeader, totalOriginal));
        out.WriteT(realTotal);
        out.Seek(endPos);
    }
    if (progress) progress(realTotal, realTotal, L"");
    return true;
}

// ---------------------------------------------------------------- reading
static bool SafeRelativePath(const std::wstring& p) {
    if (p.empty() || p[0] == L'\\' || p[0] == L'/' || p.find(L':') != std::wstring::npos) return false;
    size_t s = 0;
    while (s <= p.size()) {
        size_t e = p.find_first_of(L"\\/", s);
        if (e == std::wstring::npos) e = p.size();
        std::wstring part = p.substr(s, e - s);
        if (part == L".." || part == L"." || part.empty()) return false;
        s = e + 1;
    }
    return true;
}

static bool ReadHeader(FileHandle& in, uint64_t archiveSize, ArchiveHeader& hdr, std::wstring& error) {
    if (archiveSize < sizeof(ArchiveHeader) || !in.ReadT(hdr) || memcmp(hdr.magic, kArchiveMagic, 8) != 0) {
        error = L"Geçersiz arşiv başlığı.";
        return false;
    }
    return true;
}

struct EntryMeta {
    std::wstring path;
    uint64_t originalSize = 0, compressedSize = 0;
    uint32_t crc = 0, chunkCount = 0;
};

static bool ReadEntryMeta(FileHandle& in, uint64_t archiveEnd, EntryMeta& m, std::wstring& error) {
    uint64_t pos0 = in.Tell();
    if (pos0 > archiveEnd || archiveEnd - pos0 < 26) { error = L"Arşiv girdisi sınır dışı."; return false; }
    uint16_t plen = 0;
    if (!in.ReadT(plen)) { error = L"Arşiv kesik."; return false; }
    uint64_t pos1 = in.Tell();
    if (pos1 > archiveEnd || plen > archiveEnd - pos1 || (uint64_t)plen + 24 > archiveEnd - pos1) {
        error = L"Arşiv girdisi sınır dışı."; return false;
    }
    std::string p8(plen, '\0');
    if (plen && !in.Read(&p8[0], plen)) { error = L"Arşiv kesik."; return false; }
    m.path = FromUtf8(p8);
    if (!in.ReadT(m.originalSize) || !in.ReadT(m.compressedSize) || !in.ReadT(m.crc) || !in.ReadT(m.chunkCount)) {
        error = L"Arşiv kesik."; return false;
    }
    uint64_t pos = in.Tell();
    if (pos > archiveEnd || m.compressedSize > archiveEnd - pos) { error = L"Arşiv girdisi sınır dışı: " + m.path; return false; }
    return true;
}

bool ListArchive(FileHandle& in, uint64_t archiveSize, std::vector<ArchiveEntryInfo>& entries, uint64_t& totalOriginal, std::wstring& error) {
    uint64_t start = in.Tell(), end = start + archiveSize;
    ArchiveHeader hdr;
    if (!ReadHeader(in, archiveSize, hdr, error)) return false;
    totalOriginal = hdr.totalOriginal;
    entries.clear();
    for (uint32_t i = 0; i < hdr.fileCount; ++i) {
        EntryMeta m;
        if (!ReadEntryMeta(in, end, m, error)) return false;
        entries.push_back({m.path, m.originalSize, m.compressedSize, m.crc});
        uint64_t pos = in.Tell();
        if (m.compressedSize > end - pos || !in.Seek(pos + m.compressedSize)) {
            error = L"Arşiv girdisi sınır dışı: " + m.path; return false;
        }
    }
    return true;
}

bool ExtractArchive(FileHandle& in, uint64_t archiveSize, const std::wstring& destDir,
                    const ProgressFn& progress, const std::atomic<bool>* cancel,
                    std::vector<std::wstring>* writtenFiles, std::wstring& error) {
    uint64_t start = in.Tell(), end = start + archiveSize;
    ArchiveHeader hdr;
    if (!ReadHeader(in, archiveSize, hdr, error)) return false;
    if (!CreateDirectoryTree(destDir)) { error = L"Hedef klasör oluşturulamadı: " + destDir; return false; }

    Lznt1& lz = Lznt1::Instance();
    std::vector<uint8_t> raw, comp;
    uint64_t done = 0;

    for (uint32_t i = 0; i < hdr.fileCount; ++i) {
        if (cancel && cancel->load()) { error = L"İptal edildi."; return false; }
        EntryMeta m;
        if (!ReadEntryMeta(in, end, m, error)) return false;
        if (!SafeRelativePath(m.path)) { error = L"Güvensiz yol reddedildi: " + m.path; return false; }

        std::wstring target = PathJoin(destDir, m.path);
        std::wstring parent = PathParent(target);
        if (!parent.empty()) CreateDirectoryTree(parent);
        SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL);  // allow overwriting read-only files
        FileHandle out = FileHandle::Create(target);
        if (!out.Valid()) { error = L"Dosya yazılamadı: " + target; return false; }
        if (writtenFiles) writtenFiles->push_back(target);
        if (progress) progress(done, hdr.totalOriginal, m.path);

        uint32_t crc = 0;
        uint64_t produced = 0;
        uint64_t entryEnd = in.Tell() + m.compressedSize;
        for (uint32_t c = 0; c < m.chunkCount; ++c) {
            if (cancel && cancel->load()) { error = L"İptal edildi."; return false; }
            ChunkHeader ch;
            uint64_t curPos = in.Tell();
            if (curPos > entryEnd || entryEnd - curPos < sizeof(ChunkHeader) || !in.ReadT(ch) ||
                ch.rawSize == 0 || ch.rawSize > kMaxChunkSize || ch.storedSize > kMaxChunkSize + 4096 ||
                ch.storedSize > entryEnd - in.Tell()) {
                error = L"Bozuk blok: " + m.path; return false;
            }
            if (raw.size() < ch.rawSize) raw.resize(ch.rawSize);
            if (ch.flags == kChunkZero) {
                if (ch.storedSize != 0) { error = L"Bozuk blok: " + m.path; return false; }
                memset(raw.data(), 0, ch.rawSize);
            } else if (ch.flags == kChunkRaw) {
                if (ch.storedSize != ch.rawSize || !in.Read(raw.data(), ch.rawSize)) { error = L"Bozuk blok: " + m.path; return false; }
            } else if (ch.flags == kChunkLznt1) {
                if (ch.storedSize == 0) { error = L"Bozuk blok: " + m.path; return false; }
                if (comp.size() < ch.storedSize) comp.resize(ch.storedSize);
                if (!in.Read(comp.data(), ch.storedSize) || !lz.Decompress(comp.data(), ch.storedSize, raw.data(), ch.rawSize)) {
                    error = L"Açma hatası: " + m.path; return false;
                }
            } else {
                error = L"Bilinmeyen blok türü: " + m.path; return false;
            }
            crc = Crc32Update(crc, raw.data(), ch.rawSize);
            if (!out.Write(raw.data(), ch.rawSize)) { error = L"Yazma hatası (disk dolu olabilir): " + target; return false; }
            produced += ch.rawSize; done += ch.rawSize;
            if (progress) progress(done, hdr.totalOriginal, m.path);
        }
        if (in.Tell() != entryEnd || produced != m.originalSize || crc != m.crc) {
            error = L"CRC32 doğrulaması başarısız: " + m.path; return false;
        }
    }
    if (progress) progress(hdr.totalOriginal, hdr.totalOriginal, L"");
    return true;
}

} // namespace obk
