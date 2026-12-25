@echo off
rem Builds every package in examples\ with ICE validation into build\examples\, then copies them
rem to .out\examples\<platform>\ (x64, x86 or arm64, read from each package):
rem   hello.msi, full.msi, start-menu.msi, multi-folder.msi, desktop-app.msi, localized-pkg.msi, ui-<name>.msi (one per examples\ui-showcase\*.ts),
rem   localized-en-US.msi, localized-ja-JP.msi, localized-de-DE.msi, audio-plugin.msi;
rem and the macOS packages and disk images of hello, desktop-app, audio-plugin and localized-pkg to .out\examples\macos\.
rem Uses a kompou.exe that is already built, whichever architecture that is: build\<arch>\src\Release\kompou.exe
rem for an <arch> this PC runs, this PC's own first (ARM64 PC: arm64, x64, x86; x64 PC: x64, x86;
rem x86 PC: x86). build-cli.bat builds the x64 one, build-release.bat all three. It does not rebuild
rem one that is found: rebuild it first after changing kompou. When none is found, it runs build-cli.bat.
rem Installs esbuild when node_modules is missing (npm ci).
setlocal EnableDelayedExpansion
cd /d "%~dp0.."

set "STAGE=build\examples"

set "HOST=%PROCESSOR_ARCHITECTURE%"
if defined PROCESSOR_ARCHITEW6432 set "HOST=%PROCESSOR_ARCHITEW6432%"
set "ARCHS=x86"
if /i "%HOST%"=="AMD64" set "ARCHS=x64 x86"
if /i "%HOST%"=="ARM64" set "ARCHS=arm64 x64 x86"

call :find_kompou
if not defined KOMPOU (
  call "%~dp0build-cli.bat" || exit /b 1
  call :find_kompou
)
if not defined KOMPOU (
  echo build-examples: no kompou.exe this PC can run in build\{%ARCHS: =,%}\src\Release
  exit /b 1
)
echo build-examples: %KOMPOU%
if not exist "node_modules\@esbuild" (
  call npm ci || exit /b 1
)

rem Start clean so that a failed or removed example leaves no old package behind.
if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%STAGE%"

set FAILED=0
call :build examples\hello\installer.ts hello
call :build examples\full\installer.ts full
call :build examples\start-menu\installer.ts start-menu
call :build examples\multi-folder\installer.ts multi-folder
call :build examples\desktop-app\installer.ts desktop-app
call :build examples\localized\installer.ts localized "--culture=en-US,ja-JP,de-DE"
call :build examples\audio-plugin\installer.ts audio-plugin
call :build examples\localized-pkg\installer.ts localized-pkg
call :mac examples\hello\installer.ts hello pkg
call :mac examples\hello\installer.ts hello dmg
call :mac examples\desktop-app\installer.ts desktop-app pkg
call :mac examples\desktop-app\installer.ts desktop-app dmg
call :mac examples\audio-plugin\installer.ts audio-plugin pkg
call :mac examples\audio-plugin\installer.ts audio-plugin dmg
call :mac examples\localized-pkg\installer.ts localized-pkg pkg
call :mac examples\localized-pkg\installer.ts localized-pkg dmg
for %%f in (examples\ui-showcase\*.ts) do (
  set "NAME=%%~nf"
  rem Files starting with "_" are shared modules, not packages.
  if not "!NAME:~0,1!"=="_" call :build %%f ui-%%~nf
)

if exist ".out\examples" rmdir /s /q ".out\examples"
for %%m in ("%STAGE%\*.msi") do call :copy "%%m"
if exist "%STAGE%\macos" xcopy /q /i "%STAGE%\macos" ".out\examples\macos" >nul

echo.
if %FAILED% neq 0 (
  echo build-examples: %FAILED% package^(s^) failed
  exit /b 1
)
echo build-examples: all packages are in .out\examples\
exit /b 0

rem Sets KOMPOU to the first build\<arch>\src\Release\kompou.exe of ARCHS that exists.
:find_kompou
set "KOMPOU="
for %%a in (%ARCHS%) do if not defined KOMPOU if exist "build\%%a\src\Release\kompou.exe" set "KOMPOU=build\%%a\src\Release\kompou.exe"
exit /b 0

:build
echo.
echo === %~2: %~1
"%KOMPOU%" build "%~1" -o "%STAGE%\%~2.msi" --validate %~3 || set /a FAILED+=1
exit /b 0

rem A macOS package (pkg) or disk image (dmg) into %STAGE%\macos\.
:mac
echo.
echo === %~2.%~3: %~1
if not exist "%STAGE%\macos" mkdir "%STAGE%\macos"
"%KOMPOU%" build "%~1" --target %~3 -o "%STAGE%\macos\%~2.%~3" || set /a FAILED+=1
exit /b 0

rem Copies a package to .out\examples\<platform>\. The platform is the first part of the
rem summary Template: Intel (x86), x64 or Arm64.
:copy
set "PLATFORM=x64"
"%KOMPOU%" dump "%~1" | findstr /r /c:"Template.: .Intel;" >nul && set "PLATFORM=x86"
"%KOMPOU%" dump "%~1" | findstr /r /c:"Template.: .Arm64;" >nul && set "PLATFORM=arm64"
if not exist ".out\examples\%PLATFORM%" mkdir ".out\examples\%PLATFORM%"
copy /y "%~1" ".out\examples\%PLATFORM%\" >nul || set /a FAILED+=1
echo %~nx1 -^> .out\examples\%PLATFORM%\
exit /b 0
