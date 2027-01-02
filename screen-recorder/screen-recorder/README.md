# c_games Screen Recorder

Standalone Windows/Linux desktop recorder for browser tabs, application
windows, monitors, or a selected area. The browser-powered desktop UI records
to WebM and can include shared tab/system audio when the browser and operating
system offer an audio track and sharing is enabled. The original CLI/API also
records monitor or region video to MP4 through FFmpeg.

The recorder does not bypass protected content or OS capture permissions.
Audio availability varies by browser and source; some browser pickers only
offer audio for tabs. See the [package overview](../PACKAGE_README.txt).

## Desktop UI

Requires Python 3.10+, Tkinter, and a browser supporting `getDisplayMedia()`
and `MediaRecorder` (current Chromium-based browsers recommended).

```sh
python -m pip install -r requirements.txt
python -m screen_recorder
```

Choose an output `.webm` file and select **Start recording**. In the browser's
native picker, choose a tab, window, or screen and enable audio sharing if
available. Optionally drag over the live preview to crop the recording. Start
recording in the browser page and use **Stop and save** in either window to
finalize the WebM. Keep the page open until finalization completes.

## MP4 CLI

The CLI captures a monitor or desktop-coordinate region to MP4 with FFmpeg
(`libx264` required); it is video-only. Install FFmpeg on `PATH`.

```sh
python -m screen_recorder --output recordings/gameplay.mp4 --fps 30 --monitor 1
python -m screen_recorder --output recordings/test.mp4 --fps 30 --monitor 1 --duration 90
python -m screen_recorder --output clip.mp4 --region 100 100 1280 720
python -m screen_recorder --output clip.mp4 --select-region
```

Omit `--duration` to record until Ctrl+C. `--select-region` opens an interactive
picker; drag to select and press Esc to cancel. A selected region is fixed for
the recording even if its window moves.

## Python API

```python
from screen_recorder import ScreenRecorder

recorder = ScreenRecorder("clip.mp4", fps=30, monitor=1)
recorder.start()
recorder.pause()
recorder.resume()
recorder.stop()
```

Call `stop()` to finalize the MP4; paused time is excluded.

## Build standalone desktop executables

Build on the target OS; PyInstaller does not cross-compile. The packaged app
still requires an installed supported browser.

Windows:

```bat
build_windows.bat
```

Linux:

```sh
sh build_linux.sh
```

The executable is written to `dist/`. Linux may require installing Tkinter
separately as `python3-tk`. WebM encoding comes from the browser; FFmpeg is
only needed for the MP4 CLI.

## Tests

```sh
python -m unittest discover -s tests -v
```

Tests use fake frame/encoder backends and the localhost receiver; no real
capture permission or display is needed.
