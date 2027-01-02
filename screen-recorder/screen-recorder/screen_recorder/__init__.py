"""Standalone c_games desktop and browser-tab recorder."""

from .server import CaptureServer
from .recorder import RecorderState, ScreenRecorder

__all__ = ["CaptureServer", "RecorderState", "ScreenRecorder"]
