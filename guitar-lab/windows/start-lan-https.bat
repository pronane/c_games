@echo off
title Guitar Lab LAN HTTPS
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0start.ps1" -Lan -Https %*
if errorlevel 1 pause
