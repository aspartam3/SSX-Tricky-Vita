@echo off
rem SSX Tricky Vita: prepares the game files from your own disc image. Double-click this file, or drag the .iso onto it.
rem The work happens in prepare.ps1, a text file you can open and read.
title SSX Tricky for PS Vita: prepare the game files
if not exist "%~dp0prepare.ps1" (
  echo prepare.ps1 is missing. Unzip the whole download into a folder first, then start this file from there.
  echo.
  pause
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -STA -File "%~dp0prepare.ps1" %*
set RESULT=%ERRORLEVEL%
echo.
pause
exit /b %RESULT%
