@echo off
rem Play Super Monkey Ball 2: double-click. Starts the game; the first time (or if it isn't
rem built yet) it asks for your disc and builds it first, which takes a while.
rem It is in development: it may stop, show errors or not start.
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "tools\build-avf.ps1" -Game supermonkeyball2 -Play %*
if errorlevel 1 (
    echo.
    echo The build stopped. The red line above says where.
    pause
)
