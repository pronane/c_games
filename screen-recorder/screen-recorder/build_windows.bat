@echo off
setlocal
cd /d "%~dp0"

py -m pip install -r requirements.txt "pyinstaller>=6.8"
if errorlevel 1 exit /b 1

py -m PyInstaller --clean --noconfirm --onefile --windowed ^
  --name c-games-screen-recorder ^
  --hidden-import=mss ^
  --hidden-import=numpy ^
  --collect-all=mss ^
  --collect-all=numpy ^
  --add-data "screen_recorder\web\capture.html;screen_recorder\web" ^
  launcher.py
if errorlevel 1 exit /b 1

echo Built dist\c-games-screen-recorder.exe
