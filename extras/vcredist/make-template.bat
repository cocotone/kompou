@echo off
rem Kompou: writes what one way of delivering the Visual C++ runtime needs: the lines for your
rem installer.ts, the app-local DLLs, a setup folder (.msi + vc_redist + install.cmd) or the files
rem for deployment tools. Double-click it, or drop your programs, a folder or a .msi on it.
rem See README.md in this folder.
setlocal
chcp 65001 > nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\New-VcRuntimeTemplate.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
