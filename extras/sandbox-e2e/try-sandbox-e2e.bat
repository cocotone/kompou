@echo off
rem Kompou sandbox E2E: double-click to install the examples in a disposable Windows Sandbox and
rem check them, or drop a .msi or a scenario (.json) on this file. See README.md in this folder.
rem Needs Windows 11 22H2 or later (Pro, Enterprise or Education) with Windows Sandbox turned on.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Invoke-SandboxE2E.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
