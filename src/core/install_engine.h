// OBELISK — installation / uninstallation engine (UI independent; used by the wizard, --silent and --selftest).
#pragma once
#include "packager.h"
#include "shell_ops.h"
#include <mutex>

namespace obk {

struct InstallOptions {
    std::wstring targetDir;        // may contain %ENV% variables
    bool desktopShortcut = false;
    bool startMenuShortcut = false;
    bool registerUninstall = false;
};

// Thread-safe progress snapshot shared between the worker thread and the UI.
struct InstallProgress {
    std::atomic<uint64_t> done{0};
    std::atomic<uint64_t> total{0};
    std::atomic<bool> finished{false};
    std::atomic<bool> success{false};
    std::mutex mtx;
    std::wstring currentFile;
    std::wstring error;
    std::wstring phase;
    void SetFile(const std::wstring& f) { std::lock_guard<std::mutex> l(mtx); currentFile = f; }
    void SetPhase(const std::wstring& p) { std::lock_guard<std::mutex> l(mtx); phase = p; }
    std::wstring File() { std::lock_guard<std::mutex> l(mtx); return currentFile; }
    std::wstring Phase() { std::lock_guard<std::mutex> l(mtx); return phase; }
};

std::wstring ResolveInstallDir(const std::wstring& dir);
bool IsValidInstallTarget(const std::wstring& rawOrExpandedDir);

// Full installation. On failure or cancel everything written so far is rolled back.
bool RunInstall(const LoadedSetup& setup, const InstallOptions& opt, InstallProgress* progress,
                const std::atomic<bool>* cancel, InstallLog& outLog, std::wstring& error);

// Main executable path after installation ("" if none configured).
std::wstring InstalledMainExe(const LoadedSetup& setup, const std::wstring& installDir);

// Uninstall entry point used by main(): handles the temp-copy relaunch so the uninstaller can delete itself.
//   stage2Dir empty  -> stage 1 (running from the install dir): copy to %TEMP% and relaunch.
//   stage2Dir set    -> stage 2: actually remove everything.
int RunUninstallMode(const LoadedSetup* setup, const std::wstring& stage2Dir, DWORD parentPid, bool silent);

} // namespace obk
