@echo off
setlocal
chcp 65001 >nul
set "PYTHONUTF8=1"
python -X utf8 "%~dp0package.py" %*
set "rc=%errorlevel%"
if "%~1"=="" pause
exit /b %rc%
