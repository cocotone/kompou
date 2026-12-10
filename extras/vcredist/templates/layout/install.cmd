@echo off
rem Installs the product of this folder and, before it, the Visual C++ runtime it needs.
rem Double-click it. Windows asks for administrator rights. See README.txt.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
