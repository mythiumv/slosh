@echo off
rem Asks for admin rights, then runs files\setup.ps1
if not exist "%~dp0files\setup.ps1" (
  echo Extract the whole ZIP first, then run this file again.
  pause
  exit /b 1
)
fltmc >nul 2>&1
if errorlevel 1 (
  set "SELF=%~f0"
  powershell -NoProfile -Command "Start-Process -Verb RunAs -FilePath $env:ComSpec -ArgumentList ('/c \"\"' + $env:SELF + '\"\"')"
  exit /b
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0files\setup.ps1" -Uninstall %*
pause
