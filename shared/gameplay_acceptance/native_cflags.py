"""Preserve native Makefile arithmetic flags in strict diagnostic builds."""
from __future__ import annotations

import shlex
import subprocess
from pathlib import Path


PRINT_TARGET = "arena-print-sim-cflags"
STRICT_ADDITIONS = ("-Werror", "-pedantic")


def flag_command(source_dir: Path) -> list[str]:
    """Return a read-only Make query for the effective simulation flags."""
    return [
        "make", "-s", "--no-print-directory", "-C", str(source_dir),
        f"--eval={PRINT_TARGET}: ; @echo $(SIM_CFLAGS)", PRINT_TARGET,
    ]


def strict_sim_cflags(source_dir: Path) -> list[str]:
    """Append strict warnings without replacing the Makefile's FP policy.

    A command-line ``SIM_CFLAGS=...`` normally replaces the file default. Query
    the expanded default first, then return it with only diagnostic additions.
    Unexpected query output fails closed rather than guessing a build recipe.
    """
    command = flag_command(source_dir)
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                timeout=60, check=False)
    except (OSError, subprocess.SubprocessError) as exc:
        raise RuntimeError(f"cannot query SIM_CFLAGS with {command}: {exc}") from exc
    if result.returncode != 0:
        raise RuntimeError(
            f"SIM_CFLAGS query exited {result.returncode}: {command}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    lines = result.stdout.splitlines()
    if len(lines) != 1 or not lines[0].strip():
        raise RuntimeError(
            f"SIM_CFLAGS query must print exactly one nonempty line: {command}; "
            f"got {result.stdout!r}; stderr: {result.stderr!r}"
        )
    try:
        flags = shlex.split(lines[0])
    except ValueError as exc:
        raise RuntimeError(f"cannot parse SIM_CFLAGS output {lines[0]!r}: {exc}") from exc
    if not flags:
        raise RuntimeError(f"SIM_CFLAGS query returned no flags: {command}")
    return [*flags, *STRICT_ADDITIONS]


def sim_cflags_assignment(flags: list[str]) -> str:
    """Serialize a complete, already-expanded flag list for a Make argument."""
    return "SIM_CFLAGS=" + shlex.join(flags)
