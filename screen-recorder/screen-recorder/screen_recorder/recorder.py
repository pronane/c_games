"""Threaded screen capture with pausing and FFmpeg-backed MP4 output."""
from __future__ import annotations

import enum
import os
import shutil
import subprocess
import threading
import time
from pathlib import Path
from typing import Callable, Optional, Protocol


class RecorderState(str, enum.Enum):
    IDLE = "idle"
    STARTING = "starting"
    RECORDING = "recording"
    PAUSED = "paused"
    STOPPING = "stopping"
    STOPPED = "stopped"
    FAILED = "failed"


class FrameSource(Protocol):
    @property
    def size(self) -> tuple[int, int]: ...
    def read(self): ...
    def close(self) -> None: ...


class VideoSink(Protocol):
    def write(self, frame) -> None: ...
    def close(self) -> None: ...


class MSSFrameSource:
    """Monitor/region source. Import screen-capture dependencies only on use."""

    def __init__(self, monitor: int = 1, region: Optional[tuple[int, int, int, int]] = None):
        try:
            import mss
            import numpy as np
        except ImportError as exc:
            raise RuntimeError(
                f"Install screen-recorder/requirements.txt (mss, numpy): {exc}"
            ) from exc
        self._np = np
        self._capture = mss.mss()
        monitors = self._capture.monitors
        if monitor < 1 or monitor >= len(monitors):
            self._capture.close()
            raise ValueError(f"Monitor {monitor} is unavailable; choose 1..{len(monitors)-1}.")
        bounds = dict(monitors[monitor])
        if region is not None:
            left, top, width, height = map(int, region)
            if width < 2 or height < 2:
                self._capture.close()
                raise ValueError("Region width and height must be at least 2 pixels.")
            bounds = {"left": left, "top": top, "width": width, "height": height}
        self._bounds = bounds
        self._size = (bounds["width"], bounds["height"])

    @property
    def size(self) -> tuple[int, int]:
        return self._size

    def read(self):
        shot = self._capture.grab(self._bounds)
        # MSS provides BGRA bytes; FFmpeg consumes packed BGR24.
        bgra = self._np.asarray(shot, dtype=self._np.uint8)
        return self._np.ascontiguousarray(bgra[:, :, :3])

    def close(self) -> None:
        self._capture.close()


class FFmpegSink:
    def __init__(self, path: str, size: tuple[int, int], fps: float,
                 ffmpeg: str = "ffmpeg", crf: int = 18):
        binary = shutil.which(ffmpeg)
        if binary is None:
            raise RuntimeError("FFmpeg was not found on PATH; install FFmpeg with libx264 support.")
        width, height = size
        # yuv420p requires even dimensions; crop only the final row/column if needed.
        width -= width % 2
        height -= height % 2
        self.size = (width, height)
        self.process = subprocess.Popen(
            [binary, "-hide_banner", "-loglevel", "error", "-y",
             "-f", "rawvideo", "-pixel_format", "bgr24", "-video_size", f"{width}x{height}",
             "-framerate", str(fps), "-i", "-", "-an", "-c:v", "libx264",
             "-preset", "veryfast", "-crf", str(int(crf)), "-pix_fmt", "yuv420p",
             "-movflags", "+faststart", path],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            bufsize=0,
        )

    def write(self, frame) -> None:
        import numpy as np
        width, height = self.size
        frame = np.ascontiguousarray(frame[:height, :width, :3])
        if self.process.stdin is None:
            raise RuntimeError("FFmpeg input pipe is closed.")
        self.process.stdin.write(frame.tobytes())

    def close(self) -> None:
        if self.process.stdin and not self.process.stdin.closed:
            self.process.stdin.close()
        code = self.process.wait(timeout=20)
        if code:
            raise RuntimeError(f"FFmpeg exited with status {code}; MP4 could not be finalized.")


class ScreenRecorder:
    """Record a monitor/region to MP4. ``pause`` excludes the interrupted span."""

    def __init__(self, output_path: str | os.PathLike, fps: float = 30.0,
                 monitor: int = 1, region: Optional[tuple[int, int, int, int]] = None,
                 ffmpeg: str = "ffmpeg", crf: int = 18,
                 frame_source_factory: Optional[Callable[[], FrameSource]] = None,
                 video_sink_factory: Optional[Callable[[str, tuple[int, int], float], VideoSink]] = None):
        if fps <= 0 or fps > 120:
            raise ValueError("fps must be > 0 and <= 120")
        if not 0 <= crf <= 51:
            raise ValueError("CRF must be between 0 and 51")
        self.output_path = str(Path(output_path).expanduser().resolve())
        if Path(self.output_path).suffix.lower() != ".mp4":
            raise ValueError("Output filename must end in .mp4")
        self.fps = float(fps)
        self.monitor = int(monitor)
        self.region = region
        self.ffmpeg = ffmpeg
        self.crf = int(crf)
        self._source_factory = frame_source_factory or (lambda: MSSFrameSource(self.monitor, self.region))
        self._sink_factory = video_sink_factory or (
            lambda path, size, rate: FFmpegSink(path, size, rate, self.ffmpeg, self.crf))
        self._state = RecorderState.IDLE
        self._state_lock = threading.RLock()
        self._stop = threading.Event()
        self._paused = threading.Event()
        self._ready = threading.Event()
        self._sink_ready = threading.Event()
        self._thread: Optional[threading.Thread] = None
        self._source: Optional[FrameSource] = None
        self._sink: Optional[VideoSink] = None
        self._error: Optional[BaseException] = None
        self._frame_count = 0

    @property
    def state(self) -> RecorderState:
        with self._state_lock:
            return self._state

    @property
    def frame_count(self) -> int:
        return self._frame_count

    @property
    def duration(self) -> float:
        return self._frame_count / self.fps

    @property
    def error(self) -> Optional[BaseException]:
        return self._error

    def start(self, startup_timeout: float = 15.0) -> None:
        with self._state_lock:
            if self._state not in (RecorderState.IDLE,):
                raise RuntimeError(f"Cannot start from {self._state.value} state")
            self._state = RecorderState.STARTING
        Path(self.output_path).parent.mkdir(parents=True, exist_ok=True)
        self._thread = threading.Thread(target=self._capture_loop, name="screen-recorder", daemon=True)
        self._thread.start()
        if not self._ready.wait(startup_timeout):
            self._stop.set()
            self._sink_ready.set()
            self._thread.join(2)
            self._set_state(RecorderState.FAILED)
            raise TimeoutError("Timed out initializing screen capture.")
        if self._error:
            self._thread.join(1)
            self._set_state(RecorderState.FAILED)
            raise RuntimeError(f"Could not initialize screen capture: {self._error}") from self._error
        try:
            self._sink = self._sink_factory(self.output_path, self._source.size, self.fps)
        except BaseException as exc:
            self._error = exc
            self._stop.set()
            self._sink_ready.set()
            self._thread.join(2)
            self._set_state(RecorderState.FAILED)
            raise
        self._set_state(RecorderState.RECORDING)
        self._sink_ready.set()

    def pause(self) -> None:
        with self._state_lock:
            if self._state != RecorderState.RECORDING:
                raise RuntimeError("Pause is only valid while recording")
            self._paused.set()
            self._set_state(RecorderState.PAUSED)

    def resume(self) -> None:
        with self._state_lock:
            if self._state != RecorderState.PAUSED:
                raise RuntimeError("Resume is only valid while paused")
            self._paused.clear()
            self._set_state(RecorderState.RECORDING)

    def stop(self, timeout: float = 30.0) -> str:
        with self._state_lock:
            if self._state in (RecorderState.IDLE, RecorderState.STOPPED):
                raise RuntimeError("Recorder is not running")
            if self._state == RecorderState.FAILED and self._thread is None:
                raise RuntimeError(f"Recorder failed: {self._error}")
            self._set_state(RecorderState.STOPPING)
        self._stop.set()
        self._paused.clear()
        self._sink_ready.set()
        if self._thread:
            self._thread.join(timeout)
            if self._thread.is_alive():
                self._set_state(RecorderState.FAILED)
                raise TimeoutError("Screen-capture thread did not stop in time.")
        try:
            if self._sink:
                self._sink.close()
        except BaseException as exc:
            self._error = self._error or exc
        if self._error:
            self._set_state(RecorderState.FAILED)
            raise RuntimeError(f"Recording failed: {self._error}") from self._error
        self._set_state(RecorderState.STOPPED)
        return self.output_path

    def _capture_loop(self) -> None:
        try:
            self._source = self._source_factory()
            self._ready.set()
            self._sink_ready.wait()
            if self._stop.is_set():
                return
            interval = 1.0 / self.fps
            next_frame = time.monotonic()
            while not self._stop.is_set():
                if self._paused.wait(timeout=0) and self._paused.is_set():
                    self._stop.wait(0.05)
                    next_frame = time.monotonic()
                    continue
                frame = self._source.read()
                if self._paused.is_set() or self._stop.is_set():
                    continue
                self._sink.write(frame)
                self._frame_count += 1
                next_frame += interval
                delay = next_frame - time.monotonic()
                if delay > 0:
                    self._stop.wait(delay)
                elif delay < -interval * 4:
                    next_frame = time.monotonic()
        except BaseException as exc:
            self._error = exc
            self._stop.set()
            self._ready.set()
            self._set_state(RecorderState.FAILED)
        finally:
            if self._source:
                try:
                    self._source.close()
                except Exception:
                    pass

    def _set_state(self, state: RecorderState) -> None:
        with self._state_lock:
            self._state = state
