cmake_minimum_required(VERSION 3.16)
project(OBELISK LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(OBELISK_SOURCES
  src/main.cpp
  src/core/compressor.cpp
  src/core/manifest.cpp
  src/core/packager.cpp
  src/core/shell_ops.cpp
  src/core/install_engine.cpp
  src/core/selftest.cpp
  src/ui/d2d_renderer.cpp
  src/ui/themed_dialogs.cpp
  src/ui/installer_window.cpp
  src/ui/studio_window.cpp
)
if(MSVC)
  list(APPEND OBELISK_SOURCES res/app.rc)
else()
  list(APPEND OBELISK_SOURCES res/icon.rc)
endif()

add_executable(OBELISK WIN32 ${OBELISK_SOURCES})

target_compile_definitions(OBELISK PRIVATE UNICODE _UNICODE)
target_link_libraries(OBELISK PRIVATE
  d2d1 dwrite dwmapi windowscodecs ole32 oleaut32 shell32 shlwapi comdlg32 uuid user32 gdi32 advapi32)

if(MSVC)
  target_compile_options(OBELISK PRIVATE /utf-8 /W3 /EHsc)
  set_property(TARGET OBELISK PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(OBELISK PRIVATE /MANIFEST:NO)
else()
  target_compile_options(OBELISK PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(OBELISK PRIVATE -municode -static -s)
endif()
