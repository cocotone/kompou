@echo off
rem Kompou: shows in a disposable Windows Sandbox each way of delivering the Visual C++ runtime with
rem your product (prerequisite check, app-local DLLs, static linking, setup folder), and what goes
rem wrong without one. Needs Windows Sandbox. See README.md in this folder.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\Invoke-VcRedistE2E.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
