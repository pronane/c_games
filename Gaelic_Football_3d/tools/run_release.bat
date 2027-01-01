@echo off
setlocal
pushd "%~dp0"
gaelic_football.exe %*
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
