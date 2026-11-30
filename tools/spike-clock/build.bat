@echo off
rem M0 spike build: VS18 x64 environment, one translation unit, no CMake yet.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1

set "OUT=%~dp0"
cl /nologo /std:c++20 /O2 /W4 /EHsc "%OUT%clock_floor.cpp" /Fe:"%OUT%clock_floor.exe" /Fo:"%OUT%clock_floor.obj" advapi32.lib
if errorlevel 1 exit /b 1
echo built: %OUT%clock_floor.exe
