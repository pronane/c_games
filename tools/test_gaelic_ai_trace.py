#!/usr/bin/env python3
"""Build and run the native Gaelic tracer kernel regression."""
from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class GaelicTracerKernelTests(unittest.TestCase):
    def test_observer_uses_production_kernel_and_preserves_mismatches(self) -> None:
        source = ROOT / "Gaelic_Football_3d"
        # Do not inherit objects from a probe/candidate variant or an earlier
        # diagnostic flag override. This is the ordinary Makefile build.
        subprocess.run(["make", "-B", "-C", str(source), "sim-lib"],
                       cwd=ROOT, check=True, timeout=300)
        compiler = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory(prefix="gaelic-tracer-kernel-test-") as temporary:
            binary = Path(temporary) / "gaelic-ai-trace-kernel-test"
            command = [
                *compiler, "-std=c99", "-O0", "-Wall", "-Wextra", "-Werror",
                "-DGA_AI_CHASER_PROBE",
                f"-I{source / 'src'}", f"-I{ROOT / 'shared/gaa'}",
                f"-I{ROOT / 'shared/sports_core'}",
                f"-I{ROOT / 'shared/arena_motion'}",
                f"-I{ROOT / 'shared/netplay/c'}",
                str(ROOT / "tools/gaelic_ai_trace_kernel_test.c"),
                str(source / "build/libgaelic_sim.a"), "-lm",
                "-Wl,--wrap=gaa_clearance_push", "-o", str(binary),
            ]
            subprocess.run(command, cwd=ROOT, check=True, timeout=120)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
