@echo off
rem Copies esbuild.exe and its license next to kompou.exe / kompou-gui.exe.
rem   copy-esbuild.bat <destination folder> <x64|x86|arm64>
rem kompou finds an esbuild.exe in its own folder when the project has no node_modules\esbuild.
rem esbuild.exe is the one for the destination's CPU (tools\resolve-esbuild.bat), so an x64 build on
rem an ARM64 PC gets the x64 esbuild.exe. Without node_modules (run npm ci first) it prints a warning
rem and copies nothing.
setlocal
cd /d "%~dp0.."

set "DEST=%~1"
set "ARCH=%~2"
if "%DEST%"=="" (echo copy-esbuild: no destination folder & exit /b 1)

set "SRC="
for /f "delims=" %%p in ('call "%~dp0resolve-esbuild.bat" %ARCH%') do set "SRC=%%p"
if not defined SRC (
  echo copy-esbuild: warning: esbuild.exe for %ARCH% not found, esbuild.exe is not bundled. Run npm ci first.
  exit /b 0
)

copy /y "%SRC%" "%DEST%\esbuild.exe" >nul || exit /b 1
copy /y "node_modules\esbuild\LICENSE.md" "%DEST%\esbuild-LICENSE.txt" >nul || exit /b 1
for /f "delims=" %%v in ('"%DEST%\esbuild.exe" --version') do echo copy-esbuild: esbuild %%v -^> %DEST%\esbuild.exe
exit /b 0
