@echo off
rem The example program: finds its folders in the registry and lists what was installed there.
setlocal
set "KEY=HKLM\Software\Kompou examples\MultiFolder"
for /f "tokens=2,*" %%a in ('reg query "%KEY%" /v SharedDir ^| find "SharedDir"') do set "SHARED=%%b"
for /f "tokens=2,*" %%a in ('reg query "%KEY%" /v DataDir ^| find "DataDir"') do set "DATA=%%b"

echo Kompou Multi-Folder Example
echo.
echo Program : %~dp0
echo Library : %SHARED%
dir /b "%SHARED%"
echo.
echo Assets  : %DATA%
dir /b /s "%DATA%"
echo.
pause
