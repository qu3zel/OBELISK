// OBELISK — ntdll LZNT1 compressor, CRC32 and the ObeliskArchive container format.
//
// Archive layout (little endian):
//   ArchiveHeader { char magic[8] = "OBARC001"; uint32 fileCount; uint32 reserved; uint64 totalOriginal; }
//   repeated fileCount times:
//     uint16 pathLen; char utf8Path[pathLen];          // relative path, '\\' separators
//     uint64 originalSize; uint64 compressedSize;     // compressedSize = bytes of all chunk records
//     uint32 crc32; uint32 chunkCount;
//     repeated chunkCount: ChunkHeader { uint32 rawSize; uint32 storedSize; uint8 flags; } + data[storedSize]
//   flags: 0 = LZNT1, 1 = stored raw, 2 = all-zero (no data)
#pragma once
#include "common.h"
#include <atomic>
#include <functional>

namespace obk {

uint32_t Crc32Update(uint32_t crc, const void* data, size_t len);
inline uint32_t Crc32(const void* data, size_t len) { return Crc32Update(0, data, len); }
bool Crc32File(const std::wstring& path, uint32_t& outCrc);

// Thin dynamic binding to ntdll's Rtl compression API.
class Lznt1 {
public:
    static Lznt1& Instance();
    bool Available() const { return compress_ && decompress_ && wsSize_; }
    // Returns false on failure. outAllZero is set when the input contains only zero bytes.
    bool Compress(const uint8_t* src, uint32_t srcLen, std::vector<uint8_t>& dst, uint32_t& outLen, bool& outAllZero);
    bool Decompress(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstLen);

private:
    Lznt1();
    typedef LONG(NTAPI* PfnWsSize)(USHORT, PULONG, PULONG);
    typedef LONG(NTAPI* PfnCompress)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, ULONG, PULONG, PVOID);
    typedef LONG(NTAPI* PfnDecompress)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG);
    PfnWsSize wsSize_ = nullptr;
    PfnCompress compress_ = nullptr;
    PfnDecompress decompress_ = nullptr;
    USHORT format_ = 0;
    std::vector<uint8_t> workspace_;
};

struct ArchiveSource {
    std::wstring absolutePath;  // file on disk
    std::wstring relativePath;  // path stored in the archive
};

struct ArchiveEntryInfo {
    std::wstring relativePath;
    uint64_t originalSize = 0;
    uint64_t compressedSize = 0;
    uint32_t crc32 = 0;
};

struct ArchiveStats {
    uint64_t totalOriginal = 0;
    uint64_t totalWritten = 0;  // bytes the archive occupies
    uint32_t fileCount = 0;
};

// done/total in original bytes; currentFile = relative path currently being processed.
using ProgressFn = std::function<void(uint64_t done, uint64_t total, const std::wstring& currentFile)>;

// Expands a list of files/folders to archive sources. Folders keep their tree (rooted at folder name).
void CollectSources(const std::vector<std::wstring>& inputs, std::vector<ArchiveSource>& out, uint64_t* totalBytes = nullptr);

// Streams a complete archive into an already-open file at its current position.
bool WriteArchive(FileHandle& out, const std::vector<ArchiveSource>& files, ArchiveStats& stats,
                  const ProgressFn& progress, const std::atomic<bool>* cancel, std::wstring& error);

// Reads entry table only (skips data). `in` must be positioned at archive start.
bool ListArchive(FileHandle& in, uint64_t archiveSize, std::vector<ArchiveEntryInfo>& entries, uint64_t& totalOriginal, std::wstring& error);

// Extracts archive (in positioned at archive start) into destDir, verifying CRC32 of every file.
// writtenFiles receives absolute paths of created files (for the uninstall log).
bool ExtractArchive(FileHandle& in, uint64_t archiveSize, const std::wstring& destDir,
                    const ProgressFn& progress, const std::atomic<bool>* cancel,
                    std::vector<std::wstring>* writtenFiles, std::wstring& error);

} // namespace obk
