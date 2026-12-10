@echo off
rem Builds kompou-gui.exe (x64, Release) into build\x64\src\Release\kompou-gui.exe
rem and copies it to .out\gui\x64\kompou-gui.exe, with esbuild.exe from node_modules next to it.
rem Needs Visual Studio 2022 (C++ desktop workload) and CMake 3.25 or later.
rem esbuild is copied only when node_modules is installed (npm ci).
rem Running it needs the Microsoft Edge WebView2 Runtime (part of Windows 11 and current Windows 10).
setlocal
cd /d "%~dp0.."

set "ARCH=x64"

where cmake >nul 2>nul || (echo build-gui: cmake is not on PATH & exit /b 1)

cmake --preset %ARCH% || exit /b 1
cmake --build --preset %ARCH%-release --target kompou-gui || exit /b 1

if not exist ".out\gui\%ARCH%" mkdir ".out\gui\%ARCH%"
copy /y "build\%ARCH%\src\Release\kompou-gui.exe" ".out\gui\%ARCH%\" >nul || exit /b 1
call "%~dp0..\tools\copy-esbuild.bat" ".out\gui\%ARCH%" %ARCH% || exit /b 1

echo.
echo build-gui: .out\gui\%ARCH%\kompou-gui.exe
