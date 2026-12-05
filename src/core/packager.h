// OBELISK — self-replicating stub, PE icon update, overlay read/write.
#pragma once
#include "common.h"
#include "compressor.h"
#include "manifest.h"

namespace obk {

#pragma pack(push, 1)
struct ObeliskFooter {
    uint64_t payloadOffset;   // end of the original EXE == start of payload
    uint64_t archiveSize;     // ObeliskArchive block
    uint64_t assetsSize;      // embedded logo / background images
    uint64_t manifestSize;    // UTF-8 JSON manifest
    char     magic[8];        // "OBLK0001"
};
#pragma pack(pop)
static_assert(sizeof(ObeliskFooter) == 40, "ObeliskFooter must be exactly 40 bytes");

extern const char kObeliskMagic[8];

struct OverlayInfo {
    bool present = false;
    ObeliskFooter footer{};
    uint64_t fileSize = 0;
};

// Reads + validates the footer of an executable. present=false when there is no (valid) overlay.
bool ReadOverlayInfo(const std::wstring& exePath, OverlayInfo& info);

// Size of the pure PE image part of an executable (payloadOffset when an overlay exists).
uint64_t GetStubSize(const std::wstring& exePath);

// Copies the first `stubSize` bytes of src into dst.
bool CopyStub(const std::wstring& src, const std::wstring& dst, uint64_t stubSize, std::wstring& error);

// Replaces / adds RT_ICON + RT_GROUP_ICON in a PE file from a .ico file (must run BEFORE overlay append).
bool UpdateExeIcon(const std::wstring& exePath, const std::wstring& icoPath, std::wstring& error);

struct BuildResult {
    uint64_t originalBytes = 0;   // uncompressed source total
    uint64_t archiveBytes = 0;
    uint64_t stubBytes = 0;
    uint64_t finalSize = 0;
    uint32_t fileCount = 0;
    double ratio = 0;             // archive / original (0..1+)
    std::wstring error;
};

enum class BuildPhase { Preparing, Stub, Icon, Archive, Assets, Finalizing, Done };
using BuildProgressFn = std::function<void(BuildPhase phase, uint64_t done, uint64_t total, const std::wstring& item)>;

// Full "Create single EXE setup" pipeline. `stubSource` is usually GetSelfPath().
bool BuildSetup(const ProjectConfig& project, const std::wstring& stubSource, const std::wstring& outputPath,
                BuildResult& result, const BuildProgressFn& progress, const std::atomic<bool>* cancel);

// Installer side: manifest + assets loaded fully into RAM, archive read on demand.
struct LoadedSetup {
    std::wstring exePath;
    ObeliskFooter footer{};
    ProjectConfig config;
    std::vector<uint8_t> assets;
    std::string manifestJson;

    const uint8_t* AssetData(const AssetRef& a) const {
        return (a.size && a.offset <= assets.size() && a.size <= assets.size() - a.offset)
            ? assets.data() + a.offset : nullptr;
    }
};

bool LoadSetup(const std::wstring& exePath, LoadedSetup& out, std::wstring& error);

// Opens exePath and positions the handle at the archive start.
bool OpenSetupArchive(const LoadedSetup& setup, FileHandle& file, std::wstring& error);

// Writes a compact uninstaller (stub + assets + manifest with uninstallerMode=true, empty archive).
bool WriteUninstaller(const LoadedSetup& setup, const std::wstring& dstPath, std::wstring& error);

} // namespace obk
