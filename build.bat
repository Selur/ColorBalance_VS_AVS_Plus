@echo off
rem ColorBalance v0.7 - MSVC x64 build (must match official MSVC-built Avisynth+ ABI)
rem Usage: build.bat
set VCVARS="C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist %VCVARS% set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
call %VCVARS% || exit /b 1
cd /d "%~dp0"
cl /nologo /EHsc /O2 /W3 /utf-8 /LD ColorBalance.cpp /Fe:ColorBalance_x64.dll || exit /b 1
echo OK: ColorBalance_x64.dll (x64, MSVC)