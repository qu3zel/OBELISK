#include "packager.h"
#include <cstring>
#include <algorithm>

namespace obk {

const char kObeliskMagic[8] = {'O', 'B', 'L', 'K', '0', '0', '0', '1'};

bool ReadOverlayInfo(const std::wstring& exePath, OverlayInfo& info) {
    info = OverlayInfo{};
    FileHandle f = FileHandle::OpenRead(exePath);
    if (!f.Valid()) return false;
    info.fileSize = f.Size();
    if (info.fileSize < sizeof(ObeliskFooter) + 64) return true;
    ObeliskFooter ft{};
    if (!f.Seek(info.fileSize - sizeof(ObeliskFooter)) || !f.ReadT(ft)) return true;
    if (memcmp(ft.magic, kObeliskMagic, 8) != 0) return true;
    // Structural validation (overflow-safe): all sections must exactly tile the file.
    if (ft.payloadOffset == 0 || ft.payloadOffset > info.fileSize) return true;
    uint64_t rem = info.fileSize - ft.payloadOffset;
    if (rem < sizeof(ObeliskFooter)) return true;
    rem -= sizeof(ObeliskFooter);
    if (ft.archiveSize > rem) return true;
    rem -= ft.archiveSize;
    if (ft.assetsSize > rem) return true;
    rem -= ft.assetsSize;
    if (ft.manifestSize != rem) return true;
    info.present = true;
    info.footer = ft;
    return true;
}

uint64_t GetStubSize(const std::wstring& exePath) {
    OverlayInfo oi;
    if (!ReadOverlayInfo(exePath, oi)) return 0;
    return oi.present ? oi.footer.payloadOffset : oi.fileSize;
}

bool CopyStub(const std::wstring& src, const std::wstring& dst, uint64_t stubSize, std::wstring& error) {
    FileHandle in = FileHandle::OpenRead(src);
    if (!in.Valid()) { error = L"Stub okunamadı: " + src; return false; }
    if (stubSize == 0 || stubSize > in.Size()) { error = L"Geçersiz stub boyutu."; return false; }
    std::wstring parent = PathParent(dst);
    if (!parent.empty()) CreateDirectoryTree(parent);
    SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
    FileHandle out = FileHandle::Create(dst);
    if (!out.Valid()) { error = L"Çıktı dosyası oluşturulamadı: " + dst; return false; }
    std::vector<uint8_t> buf(1 << 20);
    uint64_t left = stubSize;
    while (left) {
        size_t n = (size_t)std::min<uint64_t>(left, buf.size());
        if (!in.Read(buf.data(), n) || !out.Write(buf.data(), n)) { error = L"Stub kopyalanamadı."; return false; }
        left -= n;
    }
    return true;
}

// ------------------------------------------------------------------ ICO -> PE resources
#pragma pack(push, 1)
struct IcoDir { WORD reserved, type, count; };
struct IcoDirEntry { BYTE w, h, colors, reserved; WORD planes, bitCount; DWORD bytes, offset; };
#pragma pack(pop)
#pragma pack(push, 2)
struct GrpIconEntry { BYTE w, h, colors, reserved; WORD planes, bitCount; DWORD bytes; WORD id; };
#pragma pack(pop)

struct ExistingRes {
    std::vector<std::pair<WORD, WORD>> icons, groups;
};
static BOOL CALLBACK EnumIconLangProc(HMODULE, LPCWSTR type, LPCWSTR name, WORD lang, LONG_PTR param) {
    auto* ex = reinterpret_cast<ExistingRes*>(param);
    if (IS_INTRESOURCE(name)) {
        WORD id = (WORD)(uintptr_t)name;
        if (type == RT_ICON) ex->icons.push_back({id, lang});
        else if (type == RT_GROUP_ICON) ex->groups.push_back({id, lang});
    }
    return TRUE;
}
static BOOL CALLBACK EnumIconIdsProc(HMODULE mod, LPCWSTR type, LPWSTR name, LONG_PTR param) {
    if (IS_INTRESOURCE(name)) EnumResourceLanguagesW(mod, type, name, EnumIconLangProc, param);
    return TRUE;
}

bool UpdateExeIcon(const std::wstring& exePath, const std::wstring& icoPath, std::wstring& error) {
    std::vector<uint8_t> ico;
    if (!ReadWholeFile(icoPath, ico) || ico.size() < sizeof(IcoDir)) { error = L"İkon dosyası okunamadı: " + icoPath; return false; }
    const IcoDir* dir = reinterpret_cast<const IcoDir*>(ico.data());
    if (dir->reserved != 0 || dir->type != 1 || dir->count == 0 ||
        ico.size() < sizeof(IcoDir) + dir->count * sizeof(IcoDirEntry)) {
        error = L"Geçersiz .ico dosyası."; return false;
    }
    const IcoDirEntry* entries = reinterpret_cast<const IcoDirEntry*>(ico.data() + sizeof(IcoDir));

    // Enumerate existing icon frames in the stub so stale frames from OBELISK's own icon are removed cleanly.
    ExistingRes existing;
    if (HMODULE mod = LoadLibraryExW(exePath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)) {
        EnumResourceNamesW(mod, RT_ICON, EnumIconIdsProc, reinterpret_cast<LONG_PTR>(&existing));
        EnumResourceNamesW(mod, RT_GROUP_ICON, EnumIconIdsProc, reinterpret_cast<LONG_PTR>(&existing));
        FreeLibrary(mod);
    }

    std::vector<uint8_t> group(sizeof(IcoDir) + dir->count * sizeof(GrpIconEntry));
    IcoDir* gd = reinterpret_cast<IcoDir*>(group.data());
    *gd = {0, 1, dir->count};
    GrpIconEntry* ge = reinterpret_cast<GrpIconEntry*>(group.data() + sizeof(IcoDir));

    HANDLE h = BeginUpdateResourceW(exePath.c_str(), FALSE);
    if (!h) { error = L"BeginUpdateResourceW başarısız."; return false; }
    const WORD lang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
    for (auto& kv : existing.icons) UpdateResourceW(h, RT_ICON, MAKEINTRESOURCEW(kv.first), kv.second, nullptr, 0);
    for (auto& kv : existing.groups) UpdateResourceW(h, RT_GROUP_ICON, MAKEINTRESOURCEW(kv.first), kv.second, nullptr, 0);

    for (WORD i = 0; i < dir->count; ++i) {
        const IcoDirEntry& e = entries[i];
        if (e.bytes == 0 || (uint64_t)e.offset + e.bytes > ico.size()) {
            EndUpdateResourceW(h, TRUE);
            error = L"Bozuk .ico girdisi."; return false;
        }
        WORD id = (WORD)(i + 1);
        if (!UpdateResourceW(h, RT_ICON, MAKEINTRESOURCEW(id), lang, (LPVOID)(ico.data() + e.offset), e.bytes)) {
            EndUpdateResourceW(h, TRUE);
            error = L"UpdateResourceW (RT_ICON) başarısız."; return false;
        }
        ge[i] = {e.w, e.h, e.colors, 0, e.planes, e.bitCount, e.bytes, id};
    }
    if (!UpdateResourceW(h, RT_GROUP_ICON, MAKEINTRESOURCEW(1), lang, group.data(), (DWORD)group.size())) {
        EndUpdateResourceW(h, TRUE);
        error = L"UpdateResourceW (RT_GROUP_ICON) başarısız."; return false;
    }
    if (!EndUpdateResourceW(h, FALSE)) { error = L"EndUpdateResourceW başarısız."; return false; }
    return true;
}

// ------------------------------------------------------------------ build pipeline
bool BuildSetup(const ProjectConfig& project, const std::wstring& stubSource, const std::wstring& outputPath,
                BuildResult& result, const BuildProgressFn& progress, const std::atomic<bool>* cancel) {
    result = BuildResult{};
    auto fail = [&](const std::wstring& e) {
        result.error = e;
        DeleteFileW(outputPath.c_str());
        return false;
    };
    auto report = [&](BuildPhase ph, uint64_t d, uint64_t t, const std::wstring& item) { if (progress) progress(ph, d, t, item); };

    auto normPath = [](const std::wstring& p) {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 4, buf, nullptr);
        return (n > 0 && n < MAX_PATH * 4) ? std::wstring(buf) : p;
    };
    report(BuildPhase::Preparing, 0, 1, L"");
    if (outputPath.empty()) { result.error = L"Çıktı yolu belirtilmedi."; return false; }
    std::wstring normOut = normPath(outputPath), normStub = normPath(stubSource);
    if (_wcsicmp(normOut.c_str(), normStub.c_str()) == 0) { result.error = L"Çıktı, çalışan EXE ile aynı olamaz."; return false; }

    std::vector<ArchiveSource> files;
    uint64_t total = 0;
    CollectSources(project.sources, files, &total);
    // Guard: never package the output file itself if saved inside a selected source folder.
    files.erase(std::remove_if(files.begin(), files.end(), [&](const ArchiveSource& s) {
        return _wcsicmp(normPath(s.absolutePath).c_str(), normOut.c_str()) == 0;
    }), files.end());
    if (files.empty()) { result.error = L"Paketlenecek dosya bulunamadı."; return false; }

    // 1) Stub (pure PE image only, even if we are ourselves a generated setup)
    report(BuildPhase::Stub, 0, 1, PathFileName(stubSource));
    uint64_t stubSize = GetStubSize(stubSource);
    if (!CopyStub(stubSource, outputPath, stubSize, result.error)) return fail(result.error);

    // 2) Icon — MUST happen before any overlay is appended (EndUpdateResource rewrites the PE).
    if (!project.iconPath.empty()) {
        report(BuildPhase::Icon, 0, 1, PathFileName(project.iconPath));
        std::wstring err;
        if (!UpdateExeIcon(outputPath, project.iconPath, err)) return fail(err);
    }

    FileHandle out = FileHandle::OpenAppend(outputPath);
    if (!out.Valid()) return fail(L"Çıktı dosyası açılamadı.");
    ObeliskFooter footer{};
    footer.payloadOffset = out.Tell();
    result.stubBytes = footer.payloadOffset;

    // 3) Archive (streamed)
    ArchiveStats stats;
    std::wstring err;
    bool ok = WriteArchive(out, files, stats,
        [&](uint64_t d, uint64_t t, const std::wstring& f) { report(BuildPhase::Archive, d, t, f); }, cancel, err);
    if (!ok) { out.Close(); return fail(err); }
    footer.archiveSize = stats.totalWritten;

    // 4) Assets
    report(BuildPhase::Assets, 0, 1, L"");
    ProjectConfig manifest = project;
    manifest.sources.clear();
    manifest.iconPath.clear();
    manifest.outputPath.clear();
    uint64_t assetPos = 0;
    auto addAsset = [&](const std::wstring& path, AssetRef& ref) -> bool {
        ref = AssetRef{};
        if (path.empty()) return true;
        std::vector<uint8_t> data;
        if (!ReadWholeFile(path, data)) { err = L"Görsel okunamadı: " + path; return false; }
        if (!out.Write(data.data(), data.size())) { err = L"Görsel yazılamadı."; return false; }
        ref.offset = assetPos; ref.size = data.size();
        assetPos += data.size();
        return true;
    };
    if (!addAsset(project.logoPath, manifest.logoAsset) || !addAsset(project.backgroundPath, manifest.backgroundAsset)) {
        out.Close(); return fail(err);
    }
    manifest.logoPath.clear();
    manifest.backgroundPath.clear();
    footer.assetsSize = assetPos;

    // 5) Manifest + footer
    report(BuildPhase::Finalizing, 0, 1, L"");
    manifest.totalInstallSize = stats.totalOriginal;
    manifest.fileCount = stats.fileCount;
    manifest.uninstallerMode = false;
    std::string json = ProjectToJson(manifest, false).Dump(false);
    if (!out.Write(json.data(), json.size())) { out.Close(); return fail(L"Manifest yazılamadı."); }
    footer.manifestSize = json.size();
    memcpy(footer.magic, kObeliskMagic, 8);
    if (!out.WriteT(footer)) { out.Close(); return fail(L"Footer yazılamadı."); }
    FlushFileBuffers(out.Get());

    result.originalBytes = stats.totalOriginal;
    result.archiveBytes = stats.totalWritten;
    result.fileCount = stats.fileCount;
    result.finalSize = out.Size();
    result.ratio = stats.totalOriginal ? (double)stats.totalWritten / (double)stats.totalOriginal : 1.0;
    out.Close();
    report(BuildPhase::Done, 1, 1, L"");
    return true;
}

// ------------------------------------------------------------------ installer side
bool LoadSetup(const std::wstring& exePath, LoadedSetup& out, std::wstring& error) {
    OverlayInfo oi;
    if (!ReadOverlayInfo(exePath, oi) || !oi.present) { error = L"OBLK0001 imzası bulunamadı."; return false; }
    out.exePath = exePath;
    out.footer = oi.footer;
    FileHandle f = FileHandle::OpenRead(exePath);
    if (!f.Valid()) { error = L"Setup dosyası açılamadı."; return false; }
    const ObeliskFooter& ft = oi.footer;
    if (ft.manifestSize > (64u << 20) || ft.assetsSize > (512ull << 20)) { error = L"Manifest/asset boyutu makul değil."; return false; }

    out.assets.resize((size_t)ft.assetsSize);
    if (!f.Seek(ft.payloadOffset + ft.archiveSize) || (ft.assetsSize && !f.Read(out.assets.data(), out.assets.size()))) {
        error = L"Gömülü görseller okunamadı."; return false;
    }
    out.manifestJson.resize((size_t)ft.manifestSize);
    if (ft.manifestSize && !f.Read(&out.manifestJson[0], out.manifestJson.size())) { error = L"Manifest okunamadı."; return false; }
    Json j; std::string perr;
    if (!Json::Parse(out.manifestJson, j, &perr)) { error = L"Manifest ayrıştırılamadı: " + FromUtf8(perr); return false; }
    out.config = ProjectFromJson(j);
    return true;
}

bool OpenSetupArchive(const LoadedSetup& setup, FileHandle& file, std::wstring& error) {
    file = FileHandle::OpenRead(setup.exePath);
    if (!file.Valid() || !file.Seek(setup.footer.payloadOffset)) { error = L"Arşiv açılamadı."; return false; }
    return true;
}

bool WriteUninstaller(const LoadedSetup& setup, const std::wstring& dstPath, std::wstring& error) {
    if (!CopyStub(setup.exePath, dstPath, setup.footer.payloadOffset, error)) return false;
    FileHandle out = FileHandle::OpenAppend(dstPath);
    if (!out.Valid()) { error = L"Uninstaller yazılamadı."; return false; }
    ObeliskFooter ft{};
    ft.payloadOffset = out.Tell();
    ft.archiveSize = 0;
    ft.assetsSize = 0;
    ProjectConfig cfg = setup.config;
    cfg.uninstallerMode = true;
    cfg.logoAsset = AssetRef{};
    cfg.backgroundAsset = AssetRef{};
    std::string json = ProjectToJson(cfg, false).Dump(false);
    if (!out.Write(json.data(), json.size())) { error = L"Uninstaller yazılamadı."; return false; }
    ft.manifestSize = json.size();
    memcpy(ft.magic, kObeliskMagic, 8);
    if (!out.WriteT(ft)) { error = L"Uninstaller yazılamadı."; return false; }
    FlushFileBuffers(out.Get());
    return true;
}

} // namespace obk
