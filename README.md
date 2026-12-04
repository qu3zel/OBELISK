# OBELISK

Lightweight native Windows setup builder and installer in a single executable.

![OBELISK Preview](docs/preview.png)

## Features

- **Single portable `.exe`** — builds standalone installers with zero external runtimes or DLLs.
- **Live interactive preview** — test themes, layouts, and every wizard step as you design.
- **Themes & layouts** — 5 built-in themes, 3 layouts (*Split-Sidebar*, *Hero-Banner*, *Minimal-Card*), custom colors with an HSV picker, logos, background images, and backdrop effects.
- **Built-in compression & uninstaller** — compresses your files with CRC32 verification, creates optional Desktop/Start Menu shortcuts, and registers a clean uninstaller.
- **Bilingual & scalable UI** — English and Turkish (`AUTO | TR | EN`) with adjustable `80%–130%` UI scaling and a first-run quick tour.

## Download

Grab the latest `OBELISK.exe` from [Releases](https://github.com/qu3zel/OBELISK/releases/latest).

## Build from Source

Requires **MSVC** (*Developer Command Prompt*) or **MinGW-w64 `g++`** on Windows:

```bat
build.bat
```

Or with CMake:

```bat
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

## CLI Usage

| Command | Action |
|---|---|
| `OBELISK.exe [project.obelisk]` | Open Builder Studio (optionally load a saved project) |
| `Setup.exe --silent --dir="C:\Path"` | Unattended silent install (add `--no-shortcuts` to skip shortcuts) |
| `uninstall.exe --uninstall [--silent]` | Uninstall files, shortcuts, and registry entry |
