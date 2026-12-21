@echo off
rem Builds, signs and packages Kompou on this PC, with the certificate and passwords of
rem .secrets\workflow.json (docs\build.md, "Local signed releases"):
rem   build    scripts\build-release.bat --no-package (type checks, CA hosts, kompou and kompou-gui
rem            for x64, x86 and ARM64 as far as this PC can, tests)
rem   sign     signtool on copies of kompou.exe and kompou-gui.exe (.out\workflow\signed\<arch>\)
rem   package  tools\package-release.ps1 with the signed copies: .out\release\
rem   verify   the signatures inside each zip, and SHA256SUMS-windows.txt
rem
rem   scripts\workflow-windows.bat [--doctor] [--only <steps>] [--skip <steps>] [--no-sign]
rem                                [--tests full|minimum|none] [--install-tests] [--settings <file>]
rem   scripts\workflow-windows.bat --init    makes .secrets\workflow.json from scripts\workflow\settings.example.json
rem   scripts\workflow-windows.bat --help
rem
rem The steps are in scripts\workflow\ (Node.js); the log of each run is .out\workflow\logs\.
setlocal
cd /d "%~dp0.."
where node >nul 2>nul || (echo workflow-windows: node is not on PATH ^(install Node.js^) & exit /b 1)
node scripts\workflow\main.mjs windows %*
exit /b %ERRORLEVEL%
