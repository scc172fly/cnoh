@echo off
setlocal
powershell.exe -NoProfile -File "%~dp0scripts\windows\build.ps1" %*
if errorlevel 1 (
    echo.
    echo cNoH build failed. See .local\logs.
    pause
    exit /b 1
)
endlocal
