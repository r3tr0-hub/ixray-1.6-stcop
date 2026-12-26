@echo off
if not exist "%~dp0Play\bin\xrEngine.exe" (
    echo Play is missing. Run 01-Install.cmd first.
    pause
    exit /b 1
)
cd /d "%~dp0Play\bin"
start "" xrEngine.exe -r4 -nointro -start server(all/single/alife/new) client(localhost)
