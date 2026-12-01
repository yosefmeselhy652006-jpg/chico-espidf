@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo Installing packages (first time only)...
py -m pip install -q -r requirements.txt
echo.
echo Chico server starting on port 8765. Keep this window open.
py server.py
pause
