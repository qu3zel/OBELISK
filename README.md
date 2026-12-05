# OBELISK

**Dual-Mode, Single-EXE, Zero-Dependency Native Windows Setup Builder & Installer**
*(Çift Modlu, Tek EXE, Sıfır Dış Bağımlılıklı Native Windows Kurulum Sihirbazı Oluşturucu)*

![OBELISK Preview](docs/preview.png)

---

## Overview / Genel Bakış

**OBELISK** compiles into a single ~1 MB native `.exe` (`C++17` + `Win32` + `Direct2D` + `DirectWrite` + `WIC` + `DWM`) with **zero external runtimes** — no Electron, WebView2, Qt, .NET, or third-party DLLs.

The same executable operates as both:
1. **Builder Studio** — when no `OBLK0001` footer is present at EOF, launches the **Noir Atelier** interactive setup designer with a real-time Live Preview and an optional animated first-run Quick Tour.
2. **Generated Setup & Uninstaller** — when packaged, the stub replicates itself, updates PE icon resources (`RT_GROUP_ICON` / `RT_ICON`) *before* appending the compressed `ObeliskArchive` (`ntdll` `LZNT1`), embedded image assets (`IWICStream` from RAM), UTF-8 JSON manifest, and 40-byte `ObeliskFooter`.

---

## Key Features / Özellikler

- **Self-Replicating Single-EXE Architecture:** 40-byte `ObeliskFooter` (`OBLK0001`), PE-safe `UpdateResourceW` icon replacement prior to overlay write, and compact archive-free `uninstall.exe` generation.
- **Zero-Library Compression Engine:** Dynamic `ntdll.dll` `RtlCompressBuffer` / `RtlDecompressBuffer` (`LZNT1 | MAXIMUM`) in 1 MiB streaming chunks, zero-block elision, IEEE CRC32 integrity verification, and worker-thread progress reporting.
- **Hardware-Accelerated Custom UI:** Frameless DWM rounded window (`DWMWCP_ROUND`), custom Direct2D controls, themed HSV Color Picker, themed modal dialogs, borderless native `EDIT` inputs with brushed-brass focus glow, context-aware Drag & Drop (`.obelisk`, folders/files, `.ico`, logo/background images), unsaved-changes protection, and an animated spotlight Quick Tour on first launch (re-playable via `?`).
- **Full Theme & Layout Customization:**
  - **5 Presets:** *Noir Atelier*, *Frost Glass*, *Obsidian Crimson*, *Emerald Vault*, *Brutalist Mono*
  - **3 Layouts:** *Split-Sidebar*, *Hero-Banner*, *Minimal-Card*
  - **5 Procedural Backdrop Effects:** *None*, *Ambient Glow*, *Dot Grid*, *Aurora* (animated), *Geometric Mesh* + intensity slider
  - **3 Progress Bar Styles:** *Slim Line*, *Glow Fill*, *Segmented* + corner radius (`0–20 px`) & image vignette sliders
- **Bilingual (TR / EN) + Adjustable UI Scale:** Automatic system UI language detection (`GetUserDefaultUILanguage`) + instant `AUTO | TR | EN` & `80%–130%` UI scale controls in Studio, plus configurable installer language.
- **Complete Windows Integration:** `IFileDialog` folder picker, `GetDiskFreeSpaceExW` check, automatic UAC elevation (`runas`) for `%ProgramFiles%` / `requireAdmin`, `IShellLinkW` Desktop & Start Menu `.lnk` shortcuts, `HKCU\...\Uninstall` registration, transactional rollback on cancel/error, headless CLI builds (`--build ... --out ...`), silent CLI (`--silent --dir=...`), and 2-stage self-deleting uninstaller (`--uninstall`).

---

## Download / İndirme

Download the latest portable `OBELISK.exe` from [Releases](https://github.com/qu3zel/OBELISK/releases/latest).

---

## Project Structure / Proje Yapısı

```text
OBELISK/
├── src/
│   ├── main.cpp                   # Mode detection (Studio / Installer / Uninstall / Silent / Self-Test)
│   ├── core/
│   │   ├── common.h               # UTF-8/UTF-16 helpers, RAII FileHandle, path utilities
│   │   ├── compressor.h/.cpp      # ntdll LZNT1 streaming archiver & IEEE CRC32
│   │   ├── manifest.h/.cpp        # Dependency-free JSON parser/serializer & ProjectConfig
│   │   ├── packager.h/.cpp        # Self-replicating stub, PE icon updater, overlay reader/writer
│   │   ├── shell_ops.h/.cpp       # IFileDialog, IShellLinkW, disk space, Uninstall registry & log
│   │   ├── install_engine.h/.cpp  # Transactional install, rollback & 2-stage self-deleting uninstall
│   │   ├── i18n.h                 # Bilingual TR/EN strings & persisted Studio settings
│   │   └── selftest.h/.cpp        # 43-check automated end-to-end verification suite
│   └── ui/
│       ├── d2d_renderer.h/.cpp    # Direct2D / DirectWrite / WIC engine & frameless DWM window base
│       ├── themed_dialogs.h/.cpp  # Theme-matched modal message/confirm dialogs & HSV color picker
│       ├── studio_window.h/.cpp   # Noir Atelier Builder Studio + Live Preview + Quick Tour
│       └── installer_window.h/.cpp# Generated setup wizard renderer & worker-thread host
├── res/
│   ├── obelisk.ico                # Multi-resolution (16–256 px) application icon
│   ├── app.manifest               # PerMonitorV2 DPI & Common Controls v6 manifest
│   ├── app.rc                     # MSVC resource script
│   └── icon.rc                    # MinGW resource script
├── docs/
│   └── preview.png                # Studio showcase preview
├── build.bat                      # Single-command build script (MSVC cl.exe or MinGW-w64 g++)
└── CMakeLists.txt                 # CMake 3.16+ build configuration
```

---

## Building & Self-Test / Derleme ve Doğrulama

### Single-Command Build (`build.bat`)
Works out of the box with either **MSVC** (*Developer Command Prompt*) or **MinGW-w64 `g++`**:

```bat
:: Build Release binary -> build\OBELISK.exe
build.bat

:: Build + run automated 43-point end-to-end self-test
build.bat test
```

### CMake
```bat
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Command-Line Arguments / Komut Satırı Parametreleri

| Executable | Arguments | Description |
|---|---|---|
| `OBELISK.exe` | `[project.obelisk]` | Opens Builder Studio (optionally loading a `.obelisk` project) |
| `OBELISK.exe` | `--build <project.obelisk> [--out <Setup.exe>]` | Builds a single-EXE setup headlessly from CLI / CI pipelines |
| `OBELISK.exe` | `--selftest [outDir]` | Runs the 43-point automated packaging, CRC32, CLI build, silent install & uninstall test suite |
| `<Setup>.exe` | *(none)* | Launches the interactive custom-themed installation wizard |
| `<Setup>.exe` | `--silent [--dir="C:\Path"] [--no-shortcuts]` | Performs unattended silent installation |
| `uninstall.exe` | `--uninstall [--silent]` | Removes installed files, shortcuts, empty folders, and registry entries |
