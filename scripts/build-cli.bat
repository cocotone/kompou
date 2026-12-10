@echo off
rem Builds kompou.exe (x64, Release) into build\x64\src\Release\kompou.exe
rem and copies it to .out\cli\x64\kompou.exe, with esbuild.exe from node_modules next to it.
rem Needs Visual Studio 2022 (C++ desktop workload) and CMake 3.25 or later.
rem esbuild is copied only when node_modules is installed (npm ci).
setlocal
cd /d "%~dp0.."

set "ARCH=x64"

where cmake >nul 2>nul || (echo build-cli: cmake is not on PATH & exit /b 1)

cmake --preset %ARCH% || exit /b 1
cmake --build --preset %ARCH%-release || exit /b 1

if not exist ".out\cli\%ARCH%" mkdir ".out\cli\%ARCH%"
copy /y "build\%ARCH%\src\Release\kompou.exe" ".out\cli\%ARCH%\" >nul || exit /b 1
call "%~dp0..\tools\copy-esbuild.bat" ".out\cli\%ARCH%" %ARCH% || exit /b 1

echo.
echo build-cli: .out\cli\%ARCH%\kompou.exe
