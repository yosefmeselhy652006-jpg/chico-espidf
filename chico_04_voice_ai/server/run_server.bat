@echo off
chcp 65001 >nul
title Chico server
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

%PY% -c "import websockets,numpy" >nul 2>nul
if errorlevel 1 %PY% -m pip install --quiet --disable-pip-version-check -r requirements.txt

if not exist ".env" (
  echo.
  echo  مفيش ملف .env لسه. شغّل setup.bat الأول عشان تحط المفتاح.
  echo.
  pause
  exit /b 1
)

echo.
echo  السيرفر بيشتغل... سيب النافذة دي مفتوحة.
echo  لو ويندوز سأل عن Firewall اضغط Allow.
echo.
%PY% server.py
echo.
echo  السيرفر وقف.
pause
