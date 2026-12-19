@echo off
rem Local MSVC build with Meson: build\ColorBalance.dll for AviSynth+ and VapourSynth (static runtime),
rem for the architecture of the Visual Studio environment Meson finds (x64 or ARM64).
rem Needs meson and ninja on PATH (e.g. pip install meson ninja).
setlocal
cd /d "%~dp0"
if not exist build\build.ninja (
  meson setup build --vsenv -Db_vscrt=mt || exit /b 1
)
meson compile -C build || exit /b 1
meson test -C build --print-errorlogs || exit /b 1

echo OK: build\ColorBalance.dll
