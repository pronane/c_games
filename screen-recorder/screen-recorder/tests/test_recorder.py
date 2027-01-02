import os
import tempfile
import time
import unittest
from contextlib import redirect_stderr
from io import StringIO
from unittest.mock import patch

from screen_recorder import RecorderState, ScreenRecorder
from screen_recorder.__main__ import main


class FakeSource:
    size = (64, 48)
    def __init__(self):
        self.closed = False
        self.value = 0
    def read(self):
        self.value += 1
        return self.value
    def close(self):
        self.closed = True


class FakeSink:
    def __init__(self, path, size, fps):
        self.path, self.size, self.fps = path, size, fps
        self.frames = []
        self.closed = False
    def write(self, frame):
        self.frames.append(frame)
    def close(self):
        self.closed = True


class ScreenRecorderTests(unittest.TestCase):
    def test_pause_resume_excludes_frames_and_finalizes(self):
        source = FakeSource()
        made = {}
        def sink_factory(path, size, fps):
            made['sink'] = FakeSink(path, size, fps)
            return made['sink']
        with tempfile.TemporaryDirectory() as tmp:
            recorder = ScreenRecorder(
                os.path.join(tmp, 'capture.mp4'), fps=60,
                frame_source_factory=lambda: source,
                video_sink_factory=sink_factory,
            )
            recorder.start()
            self.assertEqual(recorder.state, RecorderState.RECORDING)
            time.sleep(0.15)
            recorder.pause()
            self.assertEqual(recorder.state, RecorderState.PAUSED)
            paused_at = recorder.frame_count
            time.sleep(0.18)
            self.assertEqual(recorder.frame_count, paused_at)
            recorder.resume()
            time.sleep(0.12)
            output = recorder.stop()
            self.assertEqual(recorder.state, RecorderState.STOPPED)
            self.assertEqual(output, recorder.output_path)
            self.assertTrue(made['sink'].closed)
            self.assertTrue(source.closed)
            self.assertGreater(recorder.frame_count, paused_at)
            self.assertEqual(len(made['sink'].frames), recorder.frame_count)

    def test_rejects_invalid_options(self):
        with self.assertRaises(ValueError):
            ScreenRecorder('clip.mp4', fps=0)
        with self.assertRaises(ValueError):
            ScreenRecorder('clip.avi')


class RecorderCLITests(unittest.TestCase):
    def test_duration_stops_and_finalizes_recording(self):
        recorder = unittest.mock.Mock()
        recorder.output_path = "clip.mp4"
        recorder.state = RecorderState.RECORDING
        recorder.frame_count = 30
        recorder.duration = 1.0
        recorder.stop.return_value = "clip.mp4"
        with patch("screen_recorder.__main__.ScreenRecorder", return_value=recorder), \
                patch("screen_recorder.__main__.time.monotonic", side_effect=[10.0, 10.0, 10.25]), \
                patch("screen_recorder.__main__.time.sleep"):
            result = main(["--output", "clip.mp4", "--duration", "0.25"])
        self.assertEqual(result, 0)
        recorder.start.assert_called_once()
        recorder.stop.assert_called_once()

    def test_select_region_is_forwarded_to_recorder(self):
        recorder = unittest.mock.Mock()
        recorder.output_path = "clip.mp4"
        recorder.state = RecorderState.RECORDING
        recorder.frame_count = 30
        recorder.duration = 1.0
        recorder.stop.return_value = "clip.mp4"
        region = (12, 34, 320, 240)
        with patch("screen_recorder.__main__.ScreenRecorder", return_value=recorder) as make_recorder, \
                patch("screen_recorder.__main__.select_region", return_value=region) as pick_region, \
                patch("screen_recorder.__main__.time.monotonic", side_effect=[10.0, 10.25]), \
                patch("screen_recorder.__main__.time.sleep"):
            result = main(["--output", "clip.mp4", "--select-region", "--duration", "0.25"])
        self.assertEqual(result, 0)
        pick_region.assert_called_once_with(1)
        self.assertEqual(make_recorder.call_args.kwargs["region"], region)

    def test_manual_and_interactive_regions_are_mutually_exclusive(self):
        with redirect_stderr(StringIO()):
            with self.assertRaises(SystemExit) as raised:
                main(["--output", "clip.mp4", "--region", "0", "0", "320", "240",
                      "--select-region"])
        self.assertEqual(raised.exception.code, 2)

    def test_duration_must_be_finite_and_positive(self):
        for value in ("0", "-1", "nan", "inf"):
            with self.subTest(value=value), redirect_stderr(StringIO()):
                with self.assertRaises(SystemExit) as raised:
                    main(["--output", "clip.mp4", "--duration", value])
                self.assertEqual(raised.exception.code, 2)


class DesktopEntryTests(unittest.TestCase):
    def test_no_arguments_opens_desktop_ui(self):
        with patch("screen_recorder.ui.main") as ui_main:
            self.assertIsNone(main([]))
        ui_main.assert_called_once_with()

    def test_ui_flag_opens_desktop_ui(self):
        with patch("screen_recorder.ui.main") as ui_main:
            self.assertIsNone(main(["--ui"]))
        ui_main.assert_called_once_with()


if __name__ == '__main__':
    unittest.main()
