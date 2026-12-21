@echo off
rem Changes the Kompou version: project(VERSION) in CMakeLists.txt, which everything else is derived
rem from (the code's KOMPOU_VERSION, the CA host's version resource, the release zip names, and the
rem version the release workflows check). See tools\bump-version.ps1.
rem
rem   scripts\bump-version.bat                                show the current version
rem   scripts\bump-version.bat major|minor|patch|x.y.z [--dry-run]
rem
rem Nothing is committed or tagged; the tag v<version> is made when the release is published.
setlocal
set "PS=powershell"
where pwsh >nul 2>nul && set "PS=pwsh"
%PS% -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\tools\bump-version.ps1" %*
exit /b %ERRORLEVEL%
