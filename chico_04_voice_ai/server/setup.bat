@echo off
chcp 65001 >nul
title Chico setup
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
if not defined PY goto :nopython

%PY% -c "import sys;sys.exit(0 if sys.version_info>=(3,8) else 1)" >nul 2>nul
if errorlevel 1 goto :oldpython

echo.
echo  بنجهز الحزم... أول مرة بس، ممكن تاخد دقيقة أو دقيقتين.
echo.
%PY% -m pip install --quiet --disable-pip-version-check --upgrade pip
%PY% -m pip install --quiet --disable-pip-version-check -r requirements.txt
if errorlevel 1 goto :pipfail

echo.
%PY% setup_env.py
echo.
pause
exit /b 0

:nopython
echo.
echo  Python مش متسطّب على الجهاز.
echo  1) افتح python.org واضغط Download
echo  2) وانت بتسطّب، علّم على "Add python.exe to PATH"
echo  3) بعد ما تخلص، شغّل setup.bat تاني
echo.
pause
exit /b 1

:oldpython
echo.
echo  نسخة Python قديمة. نزّل نسخة جديدة من python.org وشغّل setup.bat تاني.
echo.
pause
exit /b 1

:pipfail
echo.
echo  الحزم مش راضية تتحمّل. غالباً مفيش نت أو النت واقف.
echo  اتأكد من النت وشغّل setup.bat تاني.
echo.
pause
exit /b 1
