@echo off
rem Update: double-click. Gets the latest code from GitHub and rebuilds every
rem game built here before, each from the disc it was built from.
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "tools\build-avf.ps1" -Pull -All
if errorlevel 1 (
    echo.
    echo The update stopped. The red line above says where.
    pause
)
