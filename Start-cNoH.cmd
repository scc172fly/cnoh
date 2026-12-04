@echo off
setlocal
powershell.exe -NoProfile -File "%~dp0scripts\windows\start.ps1" %*
if errorlevel 1 (
    echo.
    echo cNoH could not start. Build it with Build-cNoH.cmd first.
    pause
    exit /b 1
)
endlocal
