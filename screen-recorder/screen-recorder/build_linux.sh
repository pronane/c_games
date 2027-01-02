#!/bin/sh
set -eu
cd "$(dirname "$0")"

python3 -m pip install -r requirements.txt 'pyinstaller>=6.8'
python3 -m PyInstaller --clean --noconfirm --onefile \
  --name c-games-screen-recorder \
  --add-data 'screen_recorder/web/capture.html:screen_recorder/web' \
  screen_recorder/__main__.py
printf 'Built dist/c-games-screen-recorder\n'
