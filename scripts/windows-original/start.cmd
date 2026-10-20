@echo off
powershell -NoProfile -File "%~dp0start.ps1"
if errorlevel 1 (pause & exit /b 1)
powershell -NoProfile -File "%~dp0connect-car.ps1"
if errorlevel 1 (pause & exit /b 1)
start "" "http://127.0.0.1:8768/"
