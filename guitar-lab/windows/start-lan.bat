@echo off
title Guitar Lab LAN
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0start.ps1" -Lan %*
if errorlevel 1 pause
