@echo off
rem ==========================================================================
rem  OBELISK - single command build (MSVC cl.exe or MinGW-w64 g++)
rem    build.bat            -> Release build into build\OBELISK.exe
rem    build.bat test       -> build + run --selftest
rem ==========================================================================
setlocal EnableDelayedExpansion
cd /d "%~dp0"
if not exist build mkdir build

set SOURCES=src\main.cpp src\core\compressor.cpp src\core\manifest.cpp src\core\packager.cpp src\core\shell_ops.cpp src\core\install_engine.cpp src\core\selftest.cpp src\ui\d2d_renderer.cpp src\ui\themed_dialogs.cpp src\ui\installer_window.cpp src\ui\studio_window.cpp
set LIBS_BASE=d2d1 dwrite dwmapi windowscodecs ole32 oleaut32 shell32 shlwapi comdlg32 uuid user32 gdi32 advapi32

where cl >nul 2>nul
if %errorlevel%==0 goto :msvc
where g++ >nul 2>nul
if %errorlevel%==0 goto :mingw
echo [OBELISK] Ne cl.exe ne de g++ bulundu. "Developer Command Prompt" acin veya MinGW-w64'u PATH'e ekleyin.
exit /b 1

:msvc
echo [OBELISK] MSVC ile derleniyor...
set MSLIBS=
for %%L in (%LIBS_BASE%) do set MSLIBS=!MSLIBS! %%L.lib
rc /nologo /fo build\app.res res\app.rc || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /W3 /DUNICODE /D_UNICODE /Fobuild\ /Fe:build\OBELISK.exe %SOURCES% build\app.res /link /SUBSYSTEM:WINDOWS /MANIFEST:NO %MSLIBS% || exit /b 1
goto :done

:mingw
echo [OBELISK] MinGW-w64 g++ ile derleniyor...
set GLIBS=
for %%L in (%LIBS_BASE%) do set GLIBS=!GLIBS! -l%%L
windres -i res\icon.rc -o build\icon_res.o -O coff || exit /b 1
g++ -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -municode -mwindows -DUNICODE -D_UNICODE -static -s -o build\OBELISK.exe %SOURCES% build\icon_res.o %GLIBS% || exit /b 1
goto :done

:done
for %%F in (build\OBELISK.exe) do echo [OBELISK] Basarili: build\OBELISK.exe (%%~zF byte)
if /i "%~1"=="test" (
    echo [OBELISK] Self-test calistiriliyor...
    start "" /wait build\OBELISK.exe --selftest build
    set RC=!errorlevel!
    type build\selftest_report.txt
    exit /b !RC!
)
exit /b 0
