@echo off
rem Builds every package in this folder into out\ next to this file:
rem   hello.msi, full.msi, start-menu.msi, multi-folder.msi, desktop-app.msi,
rem   ui-<name>.msi (one per ui-showcase\*.ts),
rem   localized-msi-en-US.msi, localized-msi-ja-JP.msi, localized-msi-de-DE.msi,
rem   audio-plugin.msi, the .pkg and .dmg of hello, desktop-app, audio-plugin and localized-pkg for macOS, and with a kompou
rem   that has the experimental Linux targets (docs\linux.md) the .deb and .rpm of hello, desktop-app and audio-plugin
rem
rem   examples\build-all.bat [--validate] [other kompou build options]
rem
rem The options are passed to every "kompou build". --validate runs ICE validation on each package
rem and needs the Windows SDK (its MsiVal2 package). The packages for macOS and Linux are built
rem without them.
rem Made for the release zip: uses the kompou.exe in the folder above. In the repository, use
rem scripts\build-examples.bat instead.
setlocal
cd /d "%~dp0"

set "KOMPOU=%~dp0..\kompou.exe"
if not exist "%KOMPOU%" (
  echo build-all: kompou.exe not found in %~dp0..\ ^(run this from the examples folder of the release zip^)
  exit /b 1
)
set "OPTS=%*"

rem Start clean so that a failed or removed example leaves no old package behind.
if exist out rmdir /s /q out
mkdir out

set FAILED=0
call :build hello\installer.ts hello
call :build full\installer.ts full
call :build start-menu\installer.ts start-menu
call :build multi-folder\installer.ts multi-folder
call :build desktop-app\installer.ts desktop-app
call :build localized-msi\installer.ts localized-msi "--culture=en-US,ja-JP,de-DE"
call :build audio-plugin\installer.ts audio-plugin
call :other hello\installer.ts hello pkg
call :other hello\installer.ts hello dmg
call :other desktop-app\installer.ts desktop-app pkg
call :other desktop-app\installer.ts desktop-app dmg
call :other audio-plugin\installer.ts audio-plugin pkg
call :other audio-plugin\installer.ts audio-plugin dmg
call :other localized-pkg\installer.ts localized-pkg pkg
call :other localized-pkg\installer.ts localized-pkg dmg
call :find_linux
if defined LINUX (
  call :other hello\installer.ts hello deb
  call :other hello\installer.ts hello rpm
  call :other desktop-app\installer.ts desktop-app deb
  call :other desktop-app\installer.ts desktop-app rpm
  call :other audio-plugin\installer.ts audio-plugin deb
  call :other audio-plugin\installer.ts audio-plugin rpm
)
for %%f in (ui-showcase\*.ts) do call :showcase "%%f"

echo.
if %FAILED% neq 0 (
  echo build-all: %FAILED% package^(s^) failed
  exit /b 1
)
echo build-all: all packages are in %~dp0out\
if not defined LINUX echo build-all: no .deb and .rpm: this kompou is built without the experimental Linux targets
exit /b 0

rem Sets LINUX when the kompou has the experimental Linux targets (docs\linux.md); the released one does not.
:find_linux
set "LINUX=1"
"%KOMPOU%" targets | findstr /b /c:"deb " | findstr /c:"not in this build" >nul && set "LINUX="
exit /b 0

rem Files starting with "_" are shared modules, not packages.
:showcase
set "NAME=%~n1"
if "%NAME:~0,1%"=="_" exit /b 0
call :build "%~1" "ui-%NAME%"
exit /b 0

:build
echo.
echo === %~2: %~1
"%KOMPOU%" build "%~1" -o "out\%~2.msi" %~3 %OPTS% || set /a FAILED+=1
exit /b 0

rem A package for macOS (pkg, dmg) or Linux (deb, rpm): the options of .msi builds do not apply.
:other
echo.
echo === %~2.%~3: %~1
"%KOMPOU%" build "%~1" --target %~3 -o "out\%~2.%~3" || set /a FAILED+=1
exit /b 0
