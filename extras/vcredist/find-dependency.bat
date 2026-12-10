@echo off
rem Kompou: which Visual C++ runtime do your programs need? Drop programs, DLLs, a folder or a .msi
rem on this file. It shows the redistributable package, the minimum version and the recommended ways
rem to deliver the runtime with your product. See README.md in this folder.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\Find-VcRuntimeDependency.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
