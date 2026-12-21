@echo off
rem The tests of .github\workflows\test.yml on this PC (docs\build.md, "Tests"):
rem   build     kompou for x64 (minimum) or x64, x86 and ARM64 with the zips (full), and the tests at the level
rem             (minimum: ctest -L minimum)
rem   produce   the cross test: every definition and the macOS test packages built with this kompou.exe, into
rem             .out\cross\<name>\ (name: windows-x64, windows-arm64)
rem   check     the cross test: every producer of .out\cross\ read with this kompou.exe and msi.dll (ICE validation),
rem             compared with windows-x64
rem   report    the matrix of every check-*.json of .out\cross\, producers by consumers
rem   fetch     the producers of a run of test.yml (macOS, Linux) into .out\cross\ (gh)
rem
rem   scripts\test.bat [<command>...] [--level minimum|full] [--cross-dir <dir>] [--name <name>] [--kompou <file>]
rem                    [--sample-bin <dir>] [--cahost-dir <dir>] [--install-tests] [--strict] [--run <id>]
rem   scripts\test.bat --help
rem
rem Without a command: build, produce, check. --install-tests installs and uninstalls test packages on this PC.
rem The steps are in scripts\test\ (Node.js); the log of each run is .out\test\logs\.
setlocal
cd /d "%~dp0.."
where node >nul 2>nul || (echo test: node is not on PATH ^(install Node.js^) & exit /b 1)
node scripts\test\main.mjs %*
exit /b %ERRORLEVEL%
