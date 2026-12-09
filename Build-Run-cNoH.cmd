@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\windows\build-and-run.ps1" %*
if errorlevel 1 (
    echo.
    echo cNoH could not build and start. See the error above and .local\logs.
    pause
    exit /b 1
)
endlocal
