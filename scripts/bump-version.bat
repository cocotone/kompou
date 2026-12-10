@echo off
rem Changes the Kompou version: project(VERSION) in CMakeLists.txt, which everything else is derived
rem from (the code's KOMPOU_VERSION, the CA host's version resource, the release zip names, and the
rem version the release workflow checks). See tools\bump-version.ps1.
rem
rem   scripts\bump-version.bat                                show the current version
rem   scripts\bump-version.bat major|minor|patch|x.y.z [--dry-run]
rem
rem Nothing is committed or tagged; the release workflow creates the tag v<version>.
setlocal
set "PS=powershell"
where pwsh >nul 2>nul && set "PS=pwsh"
%PS% -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\tools\bump-version.ps1" %*
exit /b %ERRORLEVEL%
