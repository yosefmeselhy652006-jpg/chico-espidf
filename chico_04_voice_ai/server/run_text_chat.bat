@echo off
chcp 65001 >nul
title Chico - type instead of talking
cd /d "%~dp0"
setlocal
set "PYTHONIOENCODING=utf-8"
set "PYTHONUTF8=1"

set "PY="
where py >nul 2>nul
if not errorlevel 1 set "PY=py"
if not defined PY (
  where python >nul 2>nul
  if not errorlevel 1 set "PY=python"
)
if not defined PY (
  echo Python مش متسطّب. شغّل setup.bat الأول.
  pause
  exit /b 1
)

%PY% -c "import websockets,numpy,sounddevice" >nul 2>nul
if errorlevel 1 %PY% -m pip install --quiet --disable-pip-version-check -r requirements.txt

echo.
echo  اكتب رسالتك في النافذة دي ودوس Enter، وشيكو هيرد عليك بصوته.
echo.
%PY% laptop_client.py --text
echo.
pause
