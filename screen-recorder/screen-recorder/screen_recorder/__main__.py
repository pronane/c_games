"""CLI: python -m screen_recorder."""
from __future__ import annotations

import argparse
import math
import sys
import time

from screen_recorder.recorder import ScreenRecorder
from screen_recorder.region_picker import select_region


def _positive_duration(value: str) -> float:
    try:
        seconds = float(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("duration must be a number") from exc
    if not math.isfinite(seconds) or seconds <= 0:
        raise argparse.ArgumentTypeError("duration must be finite and greater than zero")
    return seconds


def cli_main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Capture a monitor/region to an MP4 screen recording.")
    parser.add_argument("--output", "-o", required=True, help="Output .mp4 path")
    parser.add_argument("--fps", type=float, default=30.0, help="Capture frame rate (default: 30)")
    parser.add_argument("--monitor", type=int, default=1, help="1-based monitor number (default: 1)")
    region_group = parser.add_mutually_exclusive_group()
    region_group.add_argument("--region", nargs=4, type=int, metavar=("LEFT", "TOP", "WIDTH", "HEIGHT"),
                              help="Capture a rectangle in desktop coordinates")
    region_group.add_argument("--select-region", action="store_true",
                              help="Drag to choose a capture rectangle before recording")
    parser.add_argument("--crf", type=int, default=18, help="H.264 quality: lower is higher quality (0 is codec-lossless; YUV conversion still applies; default: 18)")
    parser.add_argument("--duration", type=_positive_duration,
                        help="Stop and finalize automatically after this many seconds")
    args = parser.parse_args(argv)
    try:
        region = select_region(args.monitor) if args.select_region else (
            tuple(args.region) if args.region else None
        )
    except (RuntimeError, ValueError) as exc:
        print(f"screen-recorder: {exc}", file=sys.stderr)
        return 2
    recorder = ScreenRecorder(args.output, fps=args.fps, monitor=args.monitor,
                              region=region, crf=args.crf)
    try:
        recorder.start()
    except Exception as exc:
        print(f"screen-recorder: {exc}", file=sys.stderr)
        return 2
    if args.duration is None:
        print(f"Recording {recorder.output_path} at {args.fps:g} fps. Ctrl+C stops and finalizes the MP4.")
    else:
        print(f"Recording {recorder.output_path} at {args.fps:g} fps for up to "
              f"{args.duration:g} seconds. Ctrl+C stops early.")
    try:
        deadline = time.monotonic() + args.duration if args.duration is not None else None
        while recorder.state.value in ("recording", "paused"):
            if deadline is None:
                time.sleep(0.2)
                continue
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            time.sleep(min(0.2, remaining))
    except KeyboardInterrupt:
        pass
    try:
        path = recorder.stop()
    except Exception as exc:
        print(f"screen-recorder: {exc}", file=sys.stderr)
        return 1
    print(f"Saved {path} ({recorder.frame_count} frames, {recorder.duration:.2f}s)")
    return 0


def main(argv: list[str] | None = None) -> int | None:
    arguments = list(sys.argv[1:] if argv is None else argv)
    if not arguments or arguments == ["--ui"]:
        from .ui import main as ui_main

        ui_main()
        return None
    return cli_main(arguments)


if __name__ == "__main__":
    raise SystemExit(main())
