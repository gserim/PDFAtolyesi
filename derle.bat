@echo off
rem PDF Atolyesi - Windows derlemesi. Ayrintilar icin OKUBENI.md
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-windows.ps1 %*
pause
