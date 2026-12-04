@echo off
setlocal
powershell.exe -NoProfile -File "%~dp0scripts\windows\start.ps1" -BotMatch %*
if errorlevel 1 (
    echo.
    echo The cNoH bot match could not start. Build it with Build-cNoH.cmd first.
    pause
    exit /b 1
)
endlocal
