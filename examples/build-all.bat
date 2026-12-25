@echo off
rem Builds every package in this folder into out\ next to this file:
rem   hello.msi, full.msi, start-menu.msi, multi-folder.msi, desktop-app.msi, localized-pkg.msi,
rem   ui-<name>.msi (one per ui-showcase\*.ts),
rem   localized-en-US.msi, localized-ja-JP.msi, localized-de-DE.msi,
rem   audio-plugin.msi, and the .pkg and .dmg of hello, desktop-app, audio-plugin and localized-pkg for macOS
rem
rem   examples\build-all.bat [--validate] [other kompou build options]
rem
rem The options are passed to every "kompou build". --validate runs ICE validation on each package
rem and needs the Windows SDK (its MsiVal2 package). The macOS packages are built without them.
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
call :build localized\installer.ts localized "--culture=en-US,ja-JP,de-DE"
call :build audio-plugin\installer.ts audio-plugin
call :build localized-pkg\installer.ts localized-pkg
call :mac hello\installer.ts hello pkg
call :mac hello\installer.ts hello dmg
call :mac desktop-app\installer.ts desktop-app pkg
call :mac desktop-app\installer.ts desktop-app dmg
call :mac audio-plugin\installer.ts audio-plugin pkg
call :mac audio-plugin\installer.ts audio-plugin dmg
call :mac localized-pkg\installer.ts localized-pkg pkg
call :mac localized-pkg\installer.ts localized-pkg dmg
for %%f in (ui-showcase\*.ts) do call :showcase "%%f"

echo.
if %FAILED% neq 0 (
  echo build-all: %FAILED% package^(s^) failed
  exit /b 1
)
echo build-all: all packages are in %~dp0out\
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

rem A macOS package (pkg) or disk image (dmg): the options of .msi builds do not apply.
:mac
echo.
echo === %~2.%~3: %~1
"%KOMPOU%" build "%~1" --target %~3 -o "out\%~2.%~3" || set /a FAILED+=1
exit /b 0
