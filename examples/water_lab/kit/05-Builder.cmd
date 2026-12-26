@echo off
if not exist "%~dp0SDK\bin\xrLevelBuilder.exe" (
    echo SDK is missing. Run 01-Install.cmd first.
    pause
    exit /b 1
)
cd /d "%~dp0SDK"
start "" bin\xrLevelBuilder.exe -fsltx fs.ltx
