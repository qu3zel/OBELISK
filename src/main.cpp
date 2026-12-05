// OBELISK — entry point and mode detection (Studio / Installer / Uninstall / Silent / Self-test).
#include "core/common.h"
#include "core/packager.h"
#include "core/install_engine.h"
#include "core/selftest.h"
#include "core/i18n.h"
#include "ui/studio_window.h"
#include "ui/installer_window.h"
#include "ui/themed_dialogs.h"
#include <shellapi.h>
#include <objbase.h>
#include <cstdio>

using namespace obk;

namespace {

struct Args {
    std::vector<std::wstring> v;
    bool Has(const wchar_t* name) const {
        for (auto& a : v) if (_wcsicmp(a.c_str(), name) == 0) return true;
        return false;
    }
    // Supports "--key=value" and "--key value".
    std::wstring Value(const wchar_t* name) const {
        size_t n = wcslen(name);
        for (size_t i = 0; i < v.size(); ++i) {
            if (_wcsnicmp(v[i].c_str(), name, n) == 0) {
                if (v[i].size() > n && v[i][n] == L'=') return v[i].substr(n + 1);
                if (v[i].size() == n && i + 1 < v.size()) return v[i + 1];
            }
        }
        return L"";
    }
    std::wstring FirstPositional() const {
        for (size_t i = 1; i < v.size(); ++i) {
            if (v[i].rfind(L"--", 0) == 0) {
                if ((_wcsicmp(v[i].c_str(), L"--dir") == 0 || _wcsicmp(v[i].c_str(), L"--uninstall-stage2") == 0 ||
                     _wcsicmp(v[i].c_str(), L"--ppid") == 0 || _wcsicmp(v[i].c_str(), L"--build") == 0 ||
                     _wcsicmp(v[i].c_str(), L"--out") == 0 || _wcsicmp(v[i].c_str(), L"--desktop") == 0 ||
                     _wcsicmp(v[i].c_str(), L"--startmenu") == 0 || _wcsicmp(v[i].c_str(), L"--launch") == 0) &&
                    i + 1 < v.size())
                    ++i;
                continue;
            }
            return v[i];
        }
        return L"";
    }
};

void ConsoleOut(const std::wstring& line, bool err = false) {
    HANDLE h = GetStdHandle(err ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    std::wstring full = line + L"\r\n";
    DWORD w = 0;
    if (GetFileType(h) == FILE_TYPE_CHAR) WriteConsoleW(h, full.c_str(), (DWORD)full.size(), &w, nullptr);
    else { std::string u = ToUtf8(full); WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); }
}

int ParseTriBool(const std::wstring& v) {
    if (v.empty()) return -1;
    if (v == L"1" || _wcsicmp(v.c_str(), L"true") == 0) return 1;
    if (v == L"0" || _wcsicmp(v.c_str(), L"false") == 0) return 0;
    return -1;
}

int CliBuild(const std::wstring& self, const Args& args) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    std::wstring projPath = args.Value(L"--build");
    if (projPath.empty()) projPath = args.FirstPositional();
    if (projPath.empty()) {
        ConsoleOut(L"[OBELISK] Usage: OBELISK.exe --build <project.obelisk> [--out <Setup.exe>]", true);
        return 20;
    }
    projPath = ResolveInstallDir(projPath);
    ProjectConfig cfg;
    std::wstring err;
    if (!LoadProjectFile(projPath, cfg, err)) {
        ConsoleOut(L"[OBELISK] Error loading project: " + err, true);
        return 21;
    }
    if (cfg.appName.find_first_not_of(L" \t\r\n") == std::wstring::npos) cfg.appName = L"Application";

    std::wstring outPath = args.Value(L"--out");
    if (outPath.empty()) outPath = cfg.outputPath;
    if (outPath.empty()) outPath = PathJoin(PathParent(projPath), SanitizeName(cfg.appName) + L"_Setup.exe");
    outPath = ResolveInstallDir(outPath);

    ConsoleOut(L"[OBELISK] Building: " + cfg.appName + L" v" + cfg.version + L" -> " + outPath);
    BuildResult res;
    bool ok = BuildSetup(cfg, self, outPath, res, nullptr, nullptr);
    if (!ok) {
        ConsoleOut(L"[OBELISK] Build failed: " + res.error, true);
        return 22;
    }
    wchar_t summary[256];
    swprintf(summary, 256, L"[OBELISK] OK: %u files, %ls -> %ls (%.1f%%), setup %ls",
             res.fileCount, FormatBytes(res.originalBytes).c_str(), FormatBytes(res.archiveBytes).c_str(),
             res.ratio * 100.0, FormatBytes(res.finalSize).c_str());
    ConsoleOut(summary);
    return 0;
}

int PrintUsage() {
    AttachConsole(ATTACH_PARENT_PROCESS);
    ConsoleOut(L"OBELISK — Native Windows Setup Builder & Installer");
    ConsoleOut(L"  OBELISK.exe [project.obelisk]                       Open Builder Studio");
    ConsoleOut(L"  OBELISK.exe --build <file.obelisk> [--out <out.exe>] Headless CLI build");
    ConsoleOut(L"  OBELISK.exe --selftest [output_dir]                 Run built-in test suite");
    ConsoleOut(L"  <Setup.exe> --silent [--dir=<path>] [--no-shortcuts] Silent installation");
    ConsoleOut(L"  <uninstall.exe> --uninstall [--silent]              Uninstall application");
    return 0;
}

Args ParseArgs() {
    Args a;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 0; i < argc; ++i) a.v.push_back(argv[i]);
        LocalFree(argv);
    }
    return a;
}

void EnableDpiAwareness() {
    typedef BOOL(WINAPI * PfnCtx)(HANDLE);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    auto ctx = reinterpret_cast<PfnCtx>(reinterpret_cast<void*>(GetProcAddress(u, "SetProcessDpiAwarenessContext")));
    if (ctx && ctx((HANDLE)-4 /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */)) return;
    SetProcessDPIAware();
}

int SilentInstall(const LoadedSetup& setup, const Args& args) {
    InstallOptions opt;
    std::wstring dir = args.Value(L"--dir");
    opt.targetDir = dir.empty() ? setup.config.installDir : dir;
    opt.desktopShortcut = setup.config.options.desktopShortcut && !args.Has(L"--no-shortcuts");
    opt.startMenuShortcut = setup.config.options.startMenuShortcut && !args.Has(L"--no-shortcuts");
    opt.registerUninstall = setup.config.options.registerUninstall;
    InstallLog log;
    std::wstring err;
    return RunInstall(setup, opt, nullptr, nullptr, log, err) ? 0 : 2;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Args args = ParseArgs();
    int rc = 0;

    if (args.Has(L"--help") || args.Has(L"-h") || args.Has(L"/?")) {
        rc = PrintUsage();
        CoUninitialize();
        return rc;
    }

    if (args.Has(L"--selftest")) {
        rc = RunSelfTest(args.FirstPositional());
        CoUninitialize();
        return rc;
    }

    const bool silent = args.Has(L"--silent");
    std::wstring self = GetSelfPath();

    if (args.Has(L"--build") || !args.Value(L"--build").empty()) {
        rc = CliBuild(self, args);
        CoUninitialize();
        return rc;
    }

    OverlayInfo overlay;
    ReadOverlayInfo(self, overlay);

    if (overlay.present) {
        auto setup = std::make_unique<LoadedSetup>();
        std::wstring err;
        if (!LoadSetup(self, *setup, err)) {
            if (!silent) {
                Lang l = DetectSystemLang();
                ui::ShowStudioMessage(nullptr, l, ui::DialogKind::Error, L"OBELISK",
                                      std::wstring(T(l, L"Kurulum verisi okunamadı:\n", L"Could not read setup payload:\n")) + err);
            }
            CoUninitialize();
            return 10;
        }
        std::wstring stage2 = args.Value(L"--uninstall-stage2");
        if (!stage2.empty() || args.Has(L"--uninstall") || setup->config.uninstallerMode) {
            DWORD ppid = (DWORD)_wtoi(args.Value(L"--ppid").c_str());
            rc = RunUninstallMode(setup.get(), stage2, ppid, silent);
        } else if (silent) {
            rc = SilentInstall(*setup, args);
        } else {
            if (!ui::Graphics::InitFactories()) {
                Lang l = DetectSystemLang();
                MessageBoxW(nullptr, T(l, L"Direct2D / DirectWrite başlatılamadı.", L"Failed to initialize Direct2D / DirectWrite."), L"OBELISK", MB_ICONERROR);
                CoUninitialize();
                return 12;
            }
            if (setup->config.options.requireAdmin && !IsProcessElevated() && !args.Has(L"--no-elevate")) {
                std::wstring relaunchArgs;
                for (size_t i = 1; i < args.v.size(); ++i) {
                    if (!relaunchArgs.empty()) relaunchArgs += L' ';
                    relaunchArgs += L"\"" + args.v[i] + L"\"";
                }
                if (RelaunchElevated(self, relaunchArgs)) {
                    CoUninitialize();
                    return 0;
                }
                Lang l = ResolveLang(setup->config.language);
                ui::ShowThemedMessage(nullptr, setup->config.theme, l, ui::DialogKind::Warning, setup->config.appName,
                                      T(l, L"Bu kurulum yönetici izni gerektiriyor.", L"This installer requires Administrator privileges."));
                CoUninitialize();
                return 5;
            }
            ui::InstallerLaunchArgs la;
            la.overrideDir = args.Value(L"--dir");
            la.autoInstall = args.Has(L"--auto-install");
            la.desktop = ParseTriBool(args.Value(L"--desktop"));
            la.startMenu = ParseTriBool(args.Value(L"--startmenu"));
            la.launchAfter = ParseTriBool(args.Value(L"--launch"));
            ui::InstallerWindow win(std::move(setup));
            rc = win.Init(la) ? win.RunMessageLoop() : 11;
        }
    } else {
        if (!ui::Graphics::InitFactories()) {
            Lang l = DetectSystemLang();
            MessageBoxW(nullptr, T(l, L"Direct2D / DirectWrite başlatılamadı.", L"Failed to initialize Direct2D / DirectWrite."), L"OBELISK", MB_ICONERROR);
            CoUninitialize();
            return 12;
        }
        ui::StudioWindow win;
        std::wstring project = args.FirstPositional();
        rc = win.Init(project) ? win.RunMessageLoop() : 13;
    }
    CoUninitialize();
    return rc;
}
