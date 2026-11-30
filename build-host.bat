@echo off
rem ---------------------------------------------------------------------------
rem Host build: the clock layer and its tests. This is the configuration the
rem `host` CI job runs, and it needs no GPU and no CUDA toolkit.
rem
rem Toolchain: Visual Studio 18 (Community) + Ninja.
rem
rem Usage:  build-host.bat [clean]
rem    clean   delete the build directory first (a from-scratch build + test)
rem ---------------------------------------------------------------------------
setlocal
set "VCVARS=%VCVARS%"
if "%VCVARS%"=="" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo error: vcvars64.bat not found at "%VCVARS%"
    echo set VCVARS to your own Visual Studio x64 prompt and run again
    exit /b 1
)
call "%VCVARS%"
if errorlevel 1 exit /b 1

set "BUILD=%~dp0build-host"
if /i "%~1"=="clean" rmdir /s /q "%BUILD%" 2>nul

cmake -S "%~dp0." -B "%BUILD%" -G Ninja ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DPATICK_BUILD_TESTS=ON ^
    -DPATICK_BUILD_TOOLS=ON
if errorlevel 1 exit /b 1

cmake --build "%BUILD%"
if errorlevel 1 exit /b 1

ctest --test-dir "%BUILD%" --output-on-failure --timeout 600
exit /b %errorlevel%
