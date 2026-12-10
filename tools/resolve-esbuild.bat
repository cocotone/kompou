@echo off
rem Prints the full path of esbuild.exe for a target CPU, the version npm ci installed:
rem   resolve-esbuild.bat <x64|x86|arm64>
rem npm ci installs only the esbuild binary for this PC's CPU (win32-arm64 on an ARM64 PC), but
rem kompou.exe and kompou-gui.exe can be built for another CPU (x64 on an ARM64 PC) and ship with the
rem esbuild.exe for theirs. So: node_modules\@esbuild\win32-<cpu>\esbuild.exe when npm ci installed
rem it, otherwise build\esbuild\<version>\win32-<cpu>\esbuild.exe, downloaded with npm pack and checked
rem against the integrity in package-lock.json (tools\verify-npm-tarball.mjs) when it is not there yet.
rem Needs npm ci first (node_modules\esbuild). Messages go to stderr; exit code 1 when esbuild.exe
rem cannot be found or downloaded.
setlocal
cd /d "%~dp0.."

set "PKG="
if /i "%~1"=="x64" set "PKG=win32-x64"
if /i "%~1"=="x86" set "PKG=win32-ia32"
if /i "%~1"=="arm64" set "PKG=win32-arm64"
if "%PKG%"=="" (echo resolve-esbuild: unknown architecture '%~1' 1>&2 & exit /b 1)

if exist "node_modules\@esbuild\%PKG%\esbuild.exe" (
  set "EXE=%CD%\node_modules\@esbuild\%PKG%\esbuild.exe"
  goto :found
)
if not exist "node_modules\esbuild\package.json" (echo resolve-esbuild: node_modules\esbuild not found, run npm ci first 1>&2 & exit /b 1)

set "VER="
for /f "usebackq delims=" %%v in (`node -p "require('./node_modules/esbuild/package.json').version"`) do set "VER=%%v"
if "%VER%"=="" (echo resolve-esbuild: cannot read the esbuild version from node_modules\esbuild 1>&2 & exit /b 1)

set "DIR=build\esbuild\%VER%\%PKG%"
set "EXE=%CD%\%DIR%\esbuild.exe"
if exist "%EXE%" goto :found

echo resolve-esbuild: downloading @esbuild/%PKG%@%VER% into %DIR% 1>&2
if not exist "%DIR%" mkdir "%DIR%"
call npm pack "@esbuild/%PKG%@%VER%" --pack-destination "%DIR%" --loglevel=warn --no-progress --color=false 1>&2 || (echo resolve-esbuild: npm pack failed 1>&2 & exit /b 1)
rem The tarball must be the one package-lock.json pins (its sha512 integrity), not just any the registry serves.
node tools\verify-npm-tarball.mjs "@esbuild/%PKG%" %VER% "%DIR%\esbuild-%PKG%-%VER%.tgz" || (del "%DIR%\esbuild-%PKG%-%VER%.tgz" & exit /b 1)
"%SystemRoot%\System32\tar.exe" -xzf "%DIR%\esbuild-%PKG%-%VER%.tgz" -C "%DIR%" --strip-components=1 package/esbuild.exe 1>&2 || (echo resolve-esbuild: cannot extract esbuild.exe 1>&2 & exit /b 1)
del "%DIR%\esbuild-%PKG%-%VER%.tgz"
if not exist "%EXE%" (echo resolve-esbuild: %EXE% was not extracted 1>&2 & exit /b 1)

:found
echo %EXE%
exit /b 0
