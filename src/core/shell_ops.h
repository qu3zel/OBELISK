// OBELISK — shell operations: dialogs, shortcuts, disk space, uninstall registry & log.
#pragma once
#include "common.h"
#include <functional>

namespace obk {

struct FileFilter { std::wstring name; std::wstring spec; };   // e.g. {L"Görseller", L"*.png;*.jpg"}

bool PickFolder(HWND owner, const std::wstring& initial, std::wstring& out, const std::wstring& title = L"");
bool PickOpenFile(HWND owner, const std::vector<FileFilter>& filters, std::wstring& out, const std::wstring& title = L"");
bool PickOpenFiles(HWND owner, const std::vector<FileFilter>& filters, std::vector<std::wstring>& out, const std::wstring& title = L"");
bool PickSaveFile(HWND owner, const std::vector<FileFilter>& filters, const std::wstring& defaultName,
                  const std::wstring& defaultExt, std::wstring& out, const std::wstring& title = L"");

bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& target, const std::wstring& args,
                    const std::wstring& workDir, const std::wstring& description, const std::wstring& iconPath);

std::wstring GetDesktopDir();
std::wstring GetStartMenuProgramsDir();
std::wstring GetTempDir();

// Free bytes on the volume containing `path` (walks up to the nearest existing parent).
bool GetFreeDiskSpace(const std::wstring& path, uint64_t& freeBytes);

std::wstring SanitizeName(const std::wstring& s);   // safe for registry key / file names

struct UninstallRegistration {
    std::wstring appName, version, publisher, installDir, uninstallExe, displayIcon;
    uint64_t estimatedSizeBytes = 0;
};
bool RegisterUninstall(const UninstallRegistration& r);
bool RemoveUninstallRegistration(const std::wstring& appName);
bool UninstallRegistrationExists(const std::wstring& appName);

// Install log stored in <installDir>\obelisk_uninstall.json
struct InstallLog {
    std::wstring appName;
    std::wstring installDir;
    std::vector<std::wstring> files;
    std::vector<std::wstring> shortcuts;
    std::vector<std::wstring> shortcutDirs;   // e.g. Start Menu\Programs\<App> (removed when empty)
    bool registered = false;
};
std::wstring InstallLogPath(const std::wstring& installDir);
bool SaveInstallLog(const InstallLog& log);
bool LoadInstallLog(const std::wstring& installDir, InstallLog& log, std::wstring& error);

// Removes files, shortcuts, empty dirs and the registry entry. `skipFile` (e.g. the running exe) is left alone.
bool PerformUninstall(const InstallLog& log, const std::wstring& skipFile,
                      const std::function<void(size_t done, size_t total, const std::wstring& item)>& progress,
                      std::wstring& error);

// Deletes `file` (and then tries to remove `dirToRemove` if empty) after this process exits.
void ScheduleDeleteAfterExit(const std::wstring& file, const std::wstring& dirToRemove);

bool LaunchFile(const std::wstring& path, const std::wstring& workDir);

// Runs a process and optionally waits for it; returns exit code in outExit when waiting.
bool RunProcess(const std::wstring& exe, const std::wstring& args, bool wait, DWORD* outExit, DWORD timeoutMs = INFINITE, bool hidden = false);

// UAC / elevation helpers (zero external dependencies).
bool IsProcessElevated();
bool DirectoryNeedsElevation(const std::wstring& path);
bool RelaunchElevated(const std::wstring& exe, const std::wstring& args);

} // namespace obk
