@echo off
rem Builds the release files the same way as .github/workflows/release-windows.yml, into .out\release\:
rem   kompou-<version>-win-x64.zip    kompou.exe, kompou-gui.exe, esbuild.exe, msi.d.ts, signing.schema.json, LICENSE,
rem                                   README.md, docs, examples, practices, extras, licenses, sbom.spdx.json
rem   kompou-<version>-win-x86.zip    the same files, with the 32-bit kompou.exe, kompou-gui.exe, esbuild.exe
rem   kompou-<version>-win-arm64.zip  the same files, with the ARM64 kompou.exe, kompou-gui.exe, esbuild.exe
rem   SHA256SUMS-windows.txt
rem <version> is project(VERSION) in CMakeLists.txt. docs\build.md shows how the steps and files fit.
rem
rem   scripts\build-release.bat [--skip-tests] [--minimum-tests] [--install-tests] [--no-package]
rem
rem --minimum-tests runs only the minimum tests (ctest -L minimum; tests\minimum-tests.txt) of each
rem architecture instead of all of them (release-windows.yml with tests: minimum).
rem --no-package stops before tools\package-release.ps1 and prints "build-release: built <archs>"
rem (scripts\workflow-windows.bat signs the programs, then packages them).
rem Steps: npm ci (when node_modules is missing), type checks, the x86 and ARM64 CA hosts, kompou and
rem kompou-gui for x64, x86 and ARM64 (each with the three CA hosts embedded), the tests of the ones
rem this PC can run, then tools\package-release.ps1 -Arch x64,x86,arm64.
rem --install-tests also runs tests\security\tamper.ps1 after the tests: it installs and uninstalls
rem the per-user platform test packages with msiexec (x64 and x86, and ARM64 on an Arm64 PC) with a
rem forged CustomActionData. It is off by default because it installs on this PC; test.yml always runs it, and
rem release-windows.yml with tests minimum or full. Its logs go to .out\install-tests\.
rem Needs Visual Studio 2022 or later (C++ desktop workload), CMake 3.25 or later, Node.js, and for
rem the tests the Windows SDK (its MsiVal2 package, for ICE validation).
rem
rem On an x64 PC, everything ARM64 needs the MSVC ARM64 build tools. When vswhere does not find
rem them, ARM64 is skipped with a warning: no win-arm64 zip, and the x64 and x86 kompou.exe embed the
rem x64 and x86 hosts only, unlike release-windows.yml, so they cannot build ARM64 packages with
rem script custom actions. With the tools, the ARM64 kompou.exe is built but its tests are not run
rem (they need an Arm64 PC; release-windows.yml runs them on an Arm64 runner).
rem On an ARM64 PC, ARM64 is the native target, and x86 and x64 need the MSVC x64/x86 build tools.
rem The tests of all three run there (x64 and x86 under emulation), and the zips get the x64 and x86
rem esbuild.exe (npm ci installs only the ARM64 one there; tools\resolve-esbuild.bat downloads them).
setlocal
cd /d "%~dp0.."

set "SKIP_TESTS="
set "CTEST_LABEL="
set "INSTALL_TESTS="
set "NO_PACKAGE="
:args
if "%~1"=="" goto :args_done
if /i "%~1"=="--skip-tests" (
  set "SKIP_TESTS=1"
) else if /i "%~1"=="--minimum-tests" (
  set "CTEST_LABEL=-L minimum"
) else if /i "%~1"=="--install-tests" (
  set "INSTALL_TESTS=1"
) else if /i "%~1"=="--no-package" (
  set "NO_PACKAGE=1"
) else (
  echo build-release: unknown option %~1 ^(use --skip-tests, --minimum-tests, --install-tests or --no-package^)
  exit /b 1
)
shift
goto :args
:args_done

set "PS=powershell"
where pwsh >nul 2>nul && set "PS=pwsh"

set "HOST=%PROCESSOR_ARCHITECTURE%"
if defined PROCESSOR_ARCHITEW6432 set "HOST=%PROCESSOR_ARCHITEW6432%"

where cmake >nul 2>nul || (echo build-release: cmake is not on PATH & exit /b 1)
where npm >nul 2>nul || (echo build-release: npm is not on PATH ^(install Node.js^) & exit /b 1)

rem node_modules\esbuild is there on every CPU; the binary package (@esbuild\win32-*) is this PC's.
if not exist "node_modules\esbuild\package.json" (
  call npm ci || exit /b 1
)

rem ARM64=1 when the ARM64 CA host can be built: always on an ARM64 PC (native), otherwise when the
rem newest Visual Studio has the MSVC ARM64 build tools. Without vswhere, try anyway.
set "ARM64=1"
if /i "%HOST%"=="ARM64" goto :arm64_checked
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :arm64_checked
set "ARM64="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath`) do set "ARM64=1"
:arm64_checked

echo.
echo === type checks
call npm run typecheck || exit /b 1

echo.
echo === x86 custom action host
cmake --preset x86 || goto :x86_x64_failed
cmake --build --preset x86-release || exit /b 1

if defined ARM64 (
  echo.
  echo === ARM64 custom action host
  cmake --preset arm64 || goto :arm64_failed
  cmake --build --preset arm64-release || goto :arm64_failed
  echo.
  echo === kompou and kompou-gui ^(x64, with the x86 and ARM64 CA hosts^)
  cmake --preset x64-all-hosts || goto :x86_x64_failed
) else (
  echo.
  echo build-release: warning: the MSVC ARM64 build tools are not installed, the ARM64 CA host is skipped
  echo.
  echo === kompou and kompou-gui ^(x64, with the x86 CA host^)
  cmake --preset x64-all-hosts -DKOMPOU_CAHOST_ARM64= || goto :x86_x64_failed
)
cmake --build --preset x64-all-hosts-release || exit /b 1

rem The x86 tree (build\x86) is configured again, now with the x64 CA host built above.
if defined ARM64 (
  echo.
  echo === kompou and kompou-gui ^(x86, with the x64 and ARM64 CA hosts^)
  cmake --preset x86-all-hosts || goto :x86_x64_failed
) else (
  echo.
  echo === kompou and kompou-gui ^(x86, with the x64 CA host^)
  cmake --preset x86-all-hosts -DKOMPOU_CAHOST_ARM64= || goto :x86_x64_failed
)
cmake --build --preset x86-all-hosts-release || exit /b 1

rem The ARM64 tree (build\arm64) is configured again, now with the x64 and x86 CA hosts built above.
set "ARCHS=x64,x86"
if not defined ARM64 goto :arm64_kompou_done
echo.
echo === kompou and kompou-gui ^(ARM64, with the x64 and x86 CA hosts^)
cmake --preset arm64-all-hosts || goto :arm64_failed
cmake --build --preset arm64-all-hosts-release || goto :arm64_failed
set "ARCHS=x64,x86,arm64"
:arm64_kompou_done

if defined SKIP_TESTS (
  echo.
  echo build-release: tests skipped
  goto :tests_done
)
echo.
echo === tests ^(x64^) %CTEST_LABEL%
ctest --preset x64-all-hosts-release %CTEST_LABEL% || exit /b 1
echo.
echo === tests ^(x86^)
ctest --preset x86-all-hosts-release %CTEST_LABEL% || exit /b 1
if not defined ARM64 goto :tests_done
if /i not "%HOST%"=="ARM64" (
  echo.
  echo build-release: the ARM64 tests are not run: they need an Arm64 PC
  goto :tests_done
)
echo.
echo === tests ^(ARM64^)
ctest --preset arm64-all-hosts-release %CTEST_LABEL% || exit /b 1
:tests_done

rem The platform test packages were built by the x64 tests (build\x64\tests\out).
if not defined INSTALL_TESTS goto :install_tests_done
if defined SKIP_TESTS (
  echo build-release: --install-tests is ignored with --skip-tests
  goto :install_tests_done
)
echo.
echo === install tests ^(tampered CustomActionData; installs and uninstalls per-user packages^)
%PS% -NoProfile -ExecutionPolicy Bypass -File tests\security\tamper.ps1 -Msi build\x64\tests\out\platform-x64.msi -WorkDir .out\install-tests\x64 || exit /b 1
%PS% -NoProfile -ExecutionPolicy Bypass -File tests\security\tamper.ps1 -Msi build\x64\tests\out\platform-x86.msi -WorkDir .out\install-tests\x86 || exit /b 1
if not defined ARM64 goto :install_tests_done
if /i not "%HOST%"=="ARM64" (
  echo build-release: the ARM64 install tests are not run: they need an Arm64 PC
  goto :install_tests_done
)
%PS% -NoProfile -ExecutionPolicy Bypass -File tests\security\tamper.ps1 -Msi build\x64\tests\out\platform-arm64.msi -WorkDir .out\install-tests\arm64 || exit /b 1
:install_tests_done

if not defined NO_PACKAGE goto :package
echo.
echo build-release: built %ARCHS%
if not defined ARM64 echo build-release: warning: the x64 and x86 kompou.exe have no ARM64 CA host ^(the MSVC ARM64 build tools are not installed^)
exit /b 0

:package
echo.
echo === package
%PS% -NoProfile -ExecutionPolicy Bypass -File tools\package-release.ps1 -Arch %ARCHS% -Out .out\release || exit /b 1

echo.
echo build-release: .out\release\
if not defined ARM64 echo build-release: warning: no win-arm64 zip, and the x64 and x86 kompou.exe have no ARM64 CA host ^(the MSVC ARM64 build tools are not installed^)
if defined ARM64 if /i not "%HOST%"=="ARM64" echo build-release: warning: the ARM64 kompou.exe was built but not tested ^(that needs an Arm64 PC^)
exit /b 0

:x86_x64_failed
echo.
echo build-release: the x86 or x64 preset did not configure ^(see the errors above^).
if /i "%HOST%"=="ARM64" echo On an ARM64 PC, x86 and x64 need the MSVC x64/x86 build tools ^(Visual Studio Installer, Individual components^).
exit /b 1

:arm64_failed
echo.
echo build-release: the ARM64 tree did not build. On an x64 PC it needs the MSVC ARM64 build tools
echo (Visual Studio Installer, Individual components: "MSVC ... ARM64/ARM64EC build tools").
exit /b 1
