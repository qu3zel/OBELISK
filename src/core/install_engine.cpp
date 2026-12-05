#include "install_engine.h"
#include "i18n.h"
#include "../ui/themed_dialogs.h"

namespace obk {

std::wstring ResolveInstallDir(const std::wstring& dir) {
    size_t a = dir.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = dir.find_last_not_of(L" \t\r\n");
    std::wstring d = ExpandEnv(dir.substr(a, b - a + 1));
    a = d.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    b = d.find_last_not_of(L" \t\r\n");
    d = d.substr(a, b - a + 1);
    for (auto& c : d) if (c == L'/') c = L'\\';
    while (d.size() > 3 && d.back() == L'\\') d.pop_back();
    wchar_t full[MAX_PATH * 4];
    DWORD n = GetFullPathNameW(d.c_str(), MAX_PATH * 4, full, nullptr);
    if (n > 0 && n < MAX_PATH * 4) d = full;
    while (d.size() > 3 && d.back() == L'\\') d.pop_back();
    return d;
}

bool IsValidInstallTarget(const std::wstring& rawOrExpandedDir) {
    size_t a = rawOrExpandedDir.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return false;
    size_t b = rawOrExpandedDir.find_last_not_of(L" \t\r\n");
    std::wstring ex = ExpandEnv(rawOrExpandedDir.substr(a, b - a + 1));
    a = ex.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return false;
    b = ex.find_last_not_of(L" \t\r\n");
    ex = ex.substr(a, b - a + 1);
    for (auto& c : ex) if (c == L'/') c = L'\\';

    bool isDrive = ex.size() >= 3 && ((ex[0] >= L'A' && ex[0] <= L'Z') || (ex[0] >= L'a' && ex[0] <= L'z')) &&
                   ex[1] == L':' && ex[2] == L'\\';
    bool isUnc = ex.size() >= 5 && ex[0] == L'\\' && ex[1] == L'\\';
    if (!isDrive && !isUnc) return false;

    size_t checkStart = isDrive ? 3 : 2;
    for (size_t i = checkStart; i < ex.size(); ++i) {
        wchar_t c = ex[i];
        if (c < 32 || wcschr(L":*?\"<>|", c)) return false;
    }

    std::wstring resolved = ResolveInstallDir(ex);
    if (isDrive) return resolved.size() > 3;
    // UNC must have at least \\server\share\dir (3rd backslash after "\\")
    size_t s1 = resolved.find(L'\\', 2);
    if (s1 == std::wstring::npos) return false;
    size_t s2 = resolved.find(L'\\', s1 + 1);
    return s2 != std::wstring::npos && s2 + 1 < resolved.size();
}

std::wstring InstalledMainExe(const LoadedSetup& setup, const std::wstring& installDir) {
    if (setup.config.mainExe.empty()) return L"";
    return PathJoin(installDir, setup.config.mainExe);
}

bool RunInstall(const LoadedSetup& setup, const InstallOptions& opt, InstallProgress* progress,
                const std::atomic<bool>* cancel, InstallLog& log, std::wstring& error) {
    const ProjectConfig& cfg = setup.config;
    const Lang lang = ResolveLang(cfg.language);
    std::wstring dir = ResolveInstallDir(opt.targetDir);
    log = InstallLog{};
    log.appName = cfg.appName;
    log.installDir = dir;

    auto finish = [&](bool ok) {
        if (progress) {
            if (!ok) { std::lock_guard<std::mutex> l(progress->mtx); progress->error = error; }
            progress->success = ok;
            progress->finished = true;
        }
        return ok;
    };
    auto rollback = [&]() {
        std::wstring ignored;
        PerformUninstall(log, L"", nullptr, ignored);
    };

    if (!IsValidInstallTarget(opt.targetDir) || dir.size() <= 3) {
        error = T(lang, L"Geçersiz kurulum dizini (tam yol olmalı ve sürücü köküne kurulamaz).",
                        L"Invalid directory (must be a full path and cannot install directly to drive root).");
        return finish(false);
    }

    // Disk space check
    if (progress) progress->SetPhase(T(lang, L"DİSK ALANI DENETLENİYOR", L"CHECKING DISK SPACE"));
    uint64_t freeBytes = 0;
    uint64_t need = cfg.totalInstallSize + (opt.registerUninstall ? setup.footer.payloadOffset : 0) + (1u << 20);
    if (GetFreeDiskSpace(dir, freeBytes) && freeBytes < need) {
        error = std::wstring(T(lang, L"Yetersiz disk alanı. Gerekli: ", L"Insufficient disk space. Required: ")) +
                FormatBytes(need) + T(lang, L", boş: ", L", free: ") + FormatBytes(freeBytes);
        return finish(false);
    }
    if (!CreateDirectoryTree(dir)) { error = std::wstring(T(lang, L"Kurulum dizini oluşturulamadı: ", L"Could not create directory: ")) + dir; return finish(false); }

    // Extract
    if (progress) { progress->SetPhase(T(lang, L"DOSYALAR ÇIKARILIYOR", L"EXTRACTING FILES")); progress->total = cfg.totalInstallSize; }
    FileHandle arc;
    if (!OpenSetupArchive(setup, arc, error)) return finish(false);
    bool ok = ExtractArchive(arc, setup.footer.archiveSize, dir,
        [&](uint64_t d, uint64_t t, const std::wstring& f) {
            if (progress) { progress->done = d; progress->total = t; if (!f.empty()) progress->SetFile(f); }
        }, cancel, &log.files, error);
    arc.Close();
    if (!ok) { rollback(); return finish(false); }

    std::wstring mainExe = InstalledMainExe(setup, dir);

    // Uninstaller + registry
    if (progress) progress->SetPhase(T(lang, L"KALDIRMA BİLGİSİ YAZILIYOR", L"WRITING UNINSTALLER"));
    if (opt.registerUninstall) {
        std::wstring un = PathJoin(dir, L"uninstall.exe");
        if (!WriteUninstaller(setup, un, error)) { rollback(); return finish(false); }
        log.files.push_back(un);
        UninstallRegistration r;
        r.appName = cfg.appName; r.version = cfg.version; r.publisher = cfg.publisher;
        r.installDir = dir; r.uninstallExe = un;
        r.displayIcon = FileExists(mainExe) ? mainExe : un;
        r.estimatedSizeBytes = cfg.totalInstallSize;
        if (RegisterUninstall(r)) log.registered = true;
    }

    // Shortcuts
    if (progress) progress->SetPhase(T(lang, L"KISAYOLLAR OLUŞTURULUYOR", L"CREATING SHORTCUTS"));
    if (!mainExe.empty() && FileExists(mainExe)) {
        std::wstring name = SanitizeName(cfg.appName) + L".lnk";
        if (opt.desktopShortcut) {
            std::wstring lnk = PathJoin(GetDesktopDir(), name);
            if (CreateShortcut(lnk, mainExe, L"", PathParent(mainExe), cfg.appName, L"")) log.shortcuts.push_back(lnk);
        }
        if (opt.startMenuShortcut) {
            std::wstring folder = PathJoin(GetStartMenuProgramsDir(), SanitizeName(cfg.appName));
            std::wstring lnk = PathJoin(folder, name);
            if (CreateShortcut(lnk, mainExe, L"", PathParent(mainExe), cfg.appName, L"")) {
                log.shortcuts.push_back(lnk);
                log.shortcutDirs.push_back(folder);
            }
        }
    }

    if (!SaveInstallLog(log)) { error = T(lang, L"Kaldırma günlüğü yazılamadı.", L"Could not write uninstall log."); rollback(); return finish(false); }
    if (progress) { progress->SetPhase(T(lang, L"TAMAMLANDI", L"COMPLETE")); progress->done = progress->total.load(); }
    return finish(true);
}

int RunUninstallMode(const LoadedSetup* setup, const std::wstring& stage2Dir, DWORD parentPid, bool silent) {
    std::wstring self = GetSelfPath();
    const ThemeConfig theme = setup ? setup->config.theme : ThemeConfig{};
    const Lang lang = ResolveLang(setup ? setup->config.language : L"auto");
    std::wstring appName = setup ? setup->config.appName : T(lang, L"Uygulama", L"Application");
    std::wstring dlgTitle = appName + T(lang, L" — Kaldırma", L" — Uninstall");

    if (stage2Dir.empty()) {
        std::wstring installDir = PathParent(self);
        while (installDir.size() > 3 && installDir.back() == L'\\') installDir.pop_back();
        if (installDir.size() <= 3 || !FileExists(InstallLogPath(installDir))) {
            if (!silent) ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Error, dlgTitle,
                T(lang, L"Bu klasörde OBELISK kaldırma bilgisi bulunamadı.", L"No OBELISK uninstall log was found in this folder."));
            return 3;
        }
        if (!silent && !IsProcessElevated() && DirectoryNeedsElevation(installDir)) {
            if (RelaunchElevated(self, L"--uninstall")) return 0;
            ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Warning, dlgTitle,
                T(lang, L"Bu klasörden kaldırma için yönetici izni gerekiyor.",
                        L"Administrator privileges are required to uninstall from this folder."));
            return 5;
        }
        if (!silent && !ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Question, dlgTitle,
                lang == Lang::Tr ? (appName + L" ve tüm bileşenleri bilgisayarınızdan kaldırılsın mı?")
                                 : (L"Remove " + appName + L" and all of its components from your computer?"), true))
            return 1;
        wchar_t tmpName[64];
        swprintf(tmpName, 64, L"obelisk_uninst_%lu_%lu.exe", GetCurrentProcessId(), GetTickCount());
        std::wstring tmp = PathJoin(GetTempDir(), tmpName);
        if (!CopyFileW(self.c_str(), tmp.c_str(), FALSE)) {
            if (!silent) ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Error, dlgTitle,
                T(lang, L"Geçici kaldırıcı oluşturulamadı.", L"Could not create temporary uninstaller."));
            return 4;
        }
        std::wstring args = L"--uninstall-stage2 \"" + installDir + L"\" --ppid " + std::to_wstring(GetCurrentProcessId()) +
                            (silent ? L" --silent" : L"");
        if (!RunProcess(tmp, args, false, nullptr)) { DeleteFileW(tmp.c_str()); return 5; }
        return 0;
    }

    if (parentPid) {
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
        if (hp) { WaitForSingleObject(hp, 15000); CloseHandle(hp); }
    }
    InstallLog log;
    std::wstring err;
    int rc = 0;
    if (!LoadInstallLog(stage2Dir, log, err)) {
        rc = 6;
    } else if (!PerformUninstall(log, L"", nullptr, err)) {
        for (int i = 0; i < 10 && DirExists(stage2Dir); ++i) {
            Sleep(300);
            std::wstring e2;
            InstallLog rest = log; rest.registered = false;
            if (PerformUninstall(rest, L"", nullptr, e2)) { err.clear(); break; }
        }
        if (!DirExists(stage2Dir)) err.clear();
        rc = err.empty() ? 0 : 7;
    }
    if (!silent) {
        if (rc == 0) ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Success, dlgTitle,
            lang == Lang::Tr ? (appName + L" başarıyla kaldırıldı.") : (appName + L" was successfully removed."));
        else ui::ShowThemedMessage(nullptr, theme, lang, ui::DialogKind::Warning, dlgTitle,
            std::wstring(T(lang, L"Kaldırma tamamlanamadı:\n", L"Uninstall could not complete:\n")) + err);
    }
    ScheduleDeleteAfterExit(self, L"");
    return rc;
}

} // namespace obk
