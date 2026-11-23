@echo off
setlocal
pushd "%~dp0" || exit /b 1

where node.exe >nul 2>&1
if errorlevel 1 (
    echo Node.js was not found on PATH.
    pause
    exit /b 1
)

node server.mjs --open
set "result=%errorlevel%"
if not "%result%"=="0" pause
popd
exit /b %result%
