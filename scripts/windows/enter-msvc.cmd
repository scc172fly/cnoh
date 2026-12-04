@echo off
if "%~1"=="" exit /b 2
if "%~2"=="" exit /b 2
call "%~1\VC\Auxiliary\Build\vcvarsall.bat" x64 -vcvars_ver=%~2 >nul
if errorlevel 1 exit /b %errorlevel%
set
