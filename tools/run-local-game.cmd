@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0run-local-game.ps1" %*
exit /b %ERRORLEVEL%
