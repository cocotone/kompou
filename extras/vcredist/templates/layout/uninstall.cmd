@echo off
rem Removes the product of this folder. The Visual C++ runtime stays: other programs use it too.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Uninstall %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
