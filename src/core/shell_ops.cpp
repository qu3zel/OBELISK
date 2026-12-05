#include "shell_ops.h"
#include "manifest.h"
#include <shobjidl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <objbase.h>
#include <algorithm>

namespace obk {

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ------------------------------------------------------------------ dialogs
static void ApplyFilters(IFileDialog* dlg, const std::vector<FileFilter>& filters) {
    if (filters.empty()) return;
    std::vector<COMDLG_FILTERSPEC> specs;
    for (auto& f : filters) specs.push_back({f.name.c_str(), f.spec.c_str()});
    dlg->SetFileTypes((UINT)specs.size(), specs.data());
}

static void SetInitialFolder(IFileDialog* dlg, const std::wstring& initial) {
    if (initial.empty()) return;
    std::wstring p = ExpandEnv(initial);
    for (auto& c : p) if (c == L'/') c = L'\\';
    while (!p.empty() && !DirExists(p)) {
        p = PathParent(p);
        if (p.size() == 2 && p[1] == L':') { p += L"\\"; break; }
    }
    if (p.empty() || !DirExists(p)) return;
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        dlg->SetFolder(item);
        item->Release();
    }
}

static bool ItemPath(IShellItem* item, std::wstring& out) {
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return false;
    out = p;
    CoTaskMemFree(p);
    return true;
}

bool PickFolder(HWND owner, const std::wstring& initial, std::wstring& out, const std::wstring& title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    SetInitialFolder(dlg, initial);
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) { ok = ItemPath(item, out); item->Release(); }
    }
    dlg->Release();
    return ok;
}

bool PickOpenFile(HWND owner, const std::vector<FileFilter>& filters, std::wstring& out, const std::wstring& title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    ApplyFilters(dlg, filters);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) { ok = ItemPath(item, out); item->Release(); }
    }
    dlg->Release();
    return ok;
}

bool PickOpenFiles(HWND owner, const std::vector<FileFilter>& filters, std::vector<std::wstring>& out, const std::wstring& title) {
    out.clear();
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT);
    ApplyFilters(dlg, filters);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItemArray* arr = nullptr;
        if (SUCCEEDED(dlg->GetResults(&arr))) {
            DWORD n = 0;
            arr->GetCount(&n);
            for (DWORD i = 0; i < n; ++i) {
                IShellItem* it = nullptr;
                if (SUCCEEDED(arr->GetItemAt(i, &it))) {
                    std::wstring p;
                    if (ItemPath(it, p)) out.push_back(p);
                    it->Release();
                }
            }
            ok = !out.empty();
            arr->Release();
        }
    }
    dlg->Release();
    return ok;
}

bool PickSaveFile(HWND owner, const std::vector<FileFilter>& filters, const std::wstring& defaultName,
                  const std::wstring& defaultExt, std::wstring& out, const std::wstring& title) {
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    ApplyFilters(dlg, filters);
    if (!defaultName.empty()) dlg->SetFileName(defaultName.c_str());
    if (!defaultExt.empty()) dlg->SetDefaultExtension(defaultExt.c_str());
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) { ok = ItemPath(item, out); item->Release(); }
    }
    dlg->Release();
    return ok;
}

// ------------------------------------------------------------------ shortcuts & folders
bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& target, const std::wstring& args,
                    const std::wstring& workDir, const std::wstring& description, const std::wstring& iconPath) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return false;
    link->SetPath(target.c_str());
    if (!args.empty()) link->SetArguments(args.c_str());
    link->SetWorkingDirectory(workDir.empty() ? PathParent(target).c_str() : workDir.c_str());
    if (!description.empty()) link->SetDescription(description.c_str());
    link->SetIconLocation(iconPath.empty() ? target.c_str() : iconPath.c_str(), 0);
    IPersistFile* pf = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&pf)))) {
        std::wstring parent = PathParent(lnkPath);
        if (!parent.empty()) CreateDirectoryTree(parent);
        ok = SUCCEEDED(pf->Save(lnkPath.c_str(), TRUE));
        pf->Release();
    }
    link->Release();
    return ok;
}

static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}

std::wstring GetDesktopDir() { return KnownFolder(FOLDERID_Desktop); }
std::wstring GetStartMenuProgramsDir() { return KnownFolder(FOLDERID_Programs); }
std::wstring GetTempDir() {
    wchar_t buf[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    if (n == 0 || n > MAX_PATH) return L".";
    std::wstring s(buf, n);
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    return s;
}

bool GetFreeDiskSpace(const std::wstring& path, uint64_t& freeBytes) {
    std::wstring p = ExpandEnv(path);
    for (auto& c : p) if (c == L'/') c = L'\\';
    while (!p.empty() && !DirExists(p)) {
        p = PathParent(p);
        if (p.size() == 2 && p[1] == L':') { p += L"\\"; break; }
    }
    if (p.empty() || !DirExists(p)) return false;
    ULARGE_INTEGER avail{}, total{}, freeAll{};
    if (!GetDiskFreeSpaceExW(p.c_str(), &avail, &total, &freeAll)) return false;
    freeBytes = avail.QuadPart;
    return true;
}

std::wstring SanitizeName(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) o.push_back(wcschr(L"\\/:*?\"<>|", c) || c < 32 ? L'_' : c);
    while (!o.empty() && (o.front() == L' ' || o.front() == L'.')) o.erase(o.begin());
    while (!o.empty() && (o.back() == L' ' || o.back() == L'.')) o.pop_back();
    if (o.empty()) return L"App";
    static const wchar_t* const kReserved[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    for (const wchar_t* r : kReserved) if (_wcsicmp(o.c_str(), r) == 0) return L"_" + o;
    return o;
}

// ------------------------------------------------------------------ registry
static std::wstring UninstallKey(const std::wstring& appName) {
    return L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + SanitizeName(appName);
}

static void SetStr(HKEY k, const wchar_t* name, const std::wstring& v) {
    RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
static void SetDword(HKEY k, const wchar_t* name, DWORD v) {
    RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof v);
}

bool RegisterUninstall(const UninstallRegistration& r) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, UninstallKey(r.appName).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    SetStr(k, L"DisplayName", r.appName);
    SetStr(k, L"DisplayVersion", r.version);
    SetStr(k, L"Publisher", r.publisher);
    SetStr(k, L"InstallLocation", r.installDir);
    SetStr(k, L"UninstallString", L"\"" + r.uninstallExe + L"\" --uninstall");
    SetStr(k, L"QuietUninstallString", L"\"" + r.uninstallExe + L"\" --uninstall --silent");
    SetStr(k, L"DisplayIcon", r.displayIcon.empty() ? r.uninstallExe : r.displayIcon);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t date[16]; swprintf(date, 16, L"%04u%02u%02u", st.wYear, st.wMonth, st.wDay);
    SetStr(k, L"InstallDate", date);
    SetDword(k, L"EstimatedSize", (DWORD)std::min<uint64_t>(r.estimatedSizeBytes / 1024, 0xFFFFFFFFu));
    SetDword(k, L"NoModify", 1);
    SetDword(k, L"NoRepair", 1);
    RegCloseKey(k);
    return true;
}

bool RemoveUninstallRegistration(const std::wstring& appName) {
    LSTATUS s = RegDeleteTreeW(HKEY_CURRENT_USER, UninstallKey(appName).c_str());
    return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND;
}

bool UninstallRegistrationExists(const std::wstring& appName) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, UninstallKey(appName).c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

// ------------------------------------------------------------------ install log
std::wstring InstallLogPath(const std::wstring& installDir) { return PathJoin(installDir, L"obelisk_uninstall.json"); }

bool SaveInstallLog(const InstallLog& log) {
    Json j = Json::Object();
    j["format"] = "obelisk-install-log";
    j["appName"] = log.appName;
    j["installDir"] = log.installDir;
    j["registered"] = log.registered;
    auto arr = [](const std::vector<std::wstring>& v) { Json a = Json::Array(); for (auto& s : v) a.Push(Json(s)); return a; };
    j["files"] = arr(log.files);
    j["shortcuts"] = arr(log.shortcuts);
    j["shortcutDirs"] = arr(log.shortcutDirs);
    std::string s = j.Dump(true);
    return WriteWholeFile(InstallLogPath(log.installDir), s.data(), s.size());
}

bool LoadInstallLog(const std::wstring& installDir, InstallLog& log, std::wstring& error) {
    std::vector<uint8_t> buf;
    if (!ReadWholeFile(InstallLogPath(installDir), buf)) { error = L"Kaldırma bilgisi bulunamadı: " + InstallLogPath(installDir); return false; }
    Json j; std::string e;
    if (!Json::Parse(std::string(buf.begin(), buf.end()), j, &e) || j.Get("format").AsString() != "obelisk-install-log") {
        error = L"Kaldırma bilgisi bozuk."; return false;
    }
    log = InstallLog{};
    log.appName = j.Get("appName").AsWString();
    log.installDir = installDir;   // trust the actual location, not the stored one
    log.registered = j.Get("registered").AsBool();
    auto rd = [&](const char* k, std::vector<std::wstring>& v) { const Json& a = j.Get(k); for (size_t i = 0; i < a.Size(); ++i) v.push_back(a.At(i).AsWString()); };
    rd("files", log.files);
    rd("shortcuts", log.shortcuts);
    rd("shortcutDirs", log.shortcutDirs);
    return true;
}

static std::wstring NormalizeAbs(const std::wstring& p) {
    if (p.empty()) return L"";
    std::wstring in = p;
    for (auto& c : in) if (c == L'/') c = L'\\';
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetFullPathNameW(in.c_str(), MAX_PATH * 4, buf, nullptr);
    if (n == 0 || n >= MAX_PATH * 4) return L"";
    std::wstring out(buf, n);
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();
    return out;
}

static bool IsInside(const std::wstring& path, const std::wstring& dir) {
    std::wstring np = NormalizeAbs(path), nd = NormalizeAbs(dir);
    if (nd.size() < 4 || np.size() <= nd.size()) return false;
    return _wcsnicmp(np.c_str(), nd.c_str(), nd.size()) == 0 && np[nd.size()] == L'\\';
}

static void RemoveEmptyDirsUpTo(std::wstring dir, const std::wstring& stopAt) {
    dir = NormalizeAbs(dir);
    std::wstring stop = NormalizeAbs(stopAt);
    while (!dir.empty() && (IsInside(dir, stop) || _wcsicmp(dir.c_str(), stop.c_str()) == 0)) {
        if (!RemoveDirectoryW(dir.c_str())) break;
        if (_wcsicmp(dir.c_str(), stop.c_str()) == 0) break;
        dir = PathParent(dir);
    }
}

bool PerformUninstall(const InstallLog& log, const std::wstring& skipFile,
                      const std::function<void(size_t, size_t, const std::wstring&)>& progress, std::wstring& error) {
    std::wstring root = log.installDir;
    while (root.size() > 3 && root.back() == L'\\') root.pop_back();
    size_t total = log.files.size() + log.shortcuts.size() + 2, done = 0;
    size_t failures = 0;

    // Only delete .lnk shortcuts located inside Desktop or Start Menu Programs (log tampering guard).
    std::wstring desktop = GetDesktopDir(), programs = GetStartMenuProgramsDir();
    auto isSafeLnk = [&](const std::wstring& p) {
        if (p.size() < 5 || _wcsicmp(p.c_str() + p.size() - 4, L".lnk") != 0) return false;
        return (!desktop.empty() && IsInside(p, desktop)) || (!programs.empty() && IsInside(p, programs));
    };
    for (auto& s : log.shortcuts) {
        if (progress) progress(done, total, PathFileName(s));
        if (isSafeLnk(s)) DeleteFileW(s.c_str());
        ++done;
    }
    for (auto& d : log.shortcutDirs)
        if (!programs.empty() && IsInside(d, programs)) RemoveDirectoryW(d.c_str());

    // Only delete files that really live inside the install directory (log tampering guard).
    std::vector<std::wstring> dirs;
    for (auto& f : log.files) {
        if (progress) progress(done, total, PathFileName(f));
        ++done;
        if (!IsInside(f, root)) continue;
        if (!skipFile.empty() && _wcsicmp(f.c_str(), skipFile.c_str()) == 0) continue;
        SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileW(f.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) ++failures;
        dirs.push_back(PathParent(f));
    }
    DeleteFileW(InstallLogPath(root).c_str());
    std::sort(dirs.begin(), dirs.end(), [](const std::wstring& a, const std::wstring& b) {
        return a.size() != b.size() ? a.size() > b.size() : _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    dirs.erase(std::unique(dirs.begin(), dirs.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    }), dirs.end());
    for (auto& d : dirs) RemoveEmptyDirsUpTo(d, root);
    RemoveDirectoryW(root.c_str());

    if (progress) progress(++done, total, L"Kayıt defteri");
    if (log.registered) RemoveUninstallRegistration(log.appName);
    if (progress) progress(total, total, L"");
    if (failures) { error = std::to_wstring(failures) + L" dosya silinemedi (kullanımda olabilir)."; return false; }
    return true;
}

void ScheduleDeleteAfterExit(const std::wstring& file, const std::wstring& dirToRemove) {
    wchar_t comspec[MAX_PATH];
    if (!GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH)) wcscpy_s(comspec, L"cmd.exe");
    std::wstring cmd = L"/d /c ping 127.0.0.1 -n 3 >nul & del /f /q \"" + file + L"\"";
    if (!dirToRemove.empty()) cmd += L" & rmdir \"" + dirToRemove + L"\"";
    RunProcess(comspec, cmd, false, nullptr, 0, true);
}

bool LaunchFile(const std::wstring& path, const std::wstring& workDir) {
    HINSTANCE r = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, workDir.empty() ? nullptr : workDir.c_str(), SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

bool RunProcess(const std::wstring& exe, const std::wstring& args, bool wait, DWORD* outExit, DWORD timeoutMs, bool hidden) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{sizeof si};
    if (hidden) { si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; }
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, hidden ? CREATE_NO_WINDOW : 0, nullptr, nullptr, &si, &pi))
        return false;
    bool ok = true;
    if (wait) {
        ok = WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0;
        if (outExit) { DWORD c = 0; GetExitCodeProcess(pi.hProcess, &c); *outExit = c; }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok;
}

bool IsProcessElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION elev{};
    DWORD cb = 0;
    bool ok = GetTokenInformation(tok, TokenElevation, &elev, sizeof elev, &cb) && elev.TokenIsElevated != 0;
    CloseHandle(tok);
    return ok;
}

bool DirectoryNeedsElevation(const std::wstring& path) {
    std::wstring np = NormalizeAbs(ExpandEnv(path));
    if (np.size() < 4) return false;
    static const wchar_t* const kProtectedEnvs[] = {
        L"%ProgramFiles%", L"%ProgramFiles(x86)%", L"%ProgramW6432%", L"%SystemRoot%"
    };
    for (const wchar_t* env : kProtectedEnvs) {
        std::wstring ex = ExpandEnv(env);
        if (ex.empty() || ex[0] == L'%') continue;
        std::wstring root = NormalizeAbs(ex);
        if (root.size() >= 4 && (_wcsicmp(np.c_str(), root.c_str()) == 0 || IsInside(np, root)))
            return true;
    }
    return false;
}

bool RelaunchElevated(const std::wstring& exe, const std::wstring& args) {
    HINSTANCE r = ShellExecuteW(nullptr, L"runas", exe.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

} // namespace obk
