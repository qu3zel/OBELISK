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
                     _wcsicmp(v[i].c_str(), L"--ppid") == 0) && i + 1 < v.size())
                    ++i;
                continue;
            }
            return v[i];
        }
        return L"";
    }
};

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

    if (args.Has(L"--selftest")) {
        rc = RunSelfTest(args.FirstPositional());
        CoUninitialize();
        return rc;
    }

    const bool silent = args.Has(L"--silent");
    std::wstring self = GetSelfPath();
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
            ui::InstallerWindow win(std::move(setup));
            rc = win.Init() ? win.RunMessageLoop() : 11;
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
