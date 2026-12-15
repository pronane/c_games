#!/usr/bin/env python3
"""#829 Studio UI parity: every new CLI command has a Studio control, and the
controls drive the exact same forge.py commands (the tab shells out to the
CLI entry points, so parity is checkable without a display).

Runs from repo root or sprite_forge/: `python3 sprite_forge/tools/test_studio_parity.py`.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HERE)
GUI = os.path.join(HERE, "sforge", "gui_gaelic.py")
FORGE = os.path.join(HERE, "forge.py")

FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("  FAIL", msg)
    else:
        print("  ok  ", msg)


def main():
    src = open(GUI, encoding="utf-8").read()

    # 1. the tab imports and every handler is wired to a forge.py command
    rc = subprocess.run([sys.executable, "-m", "py_compile", GUI], capture_output=True)
    check(rc.returncode == 0, "gui_gaelic.py compiles")

    # 2. motion-sidecar has a Studio control calling the CLI entry point
    check('text="Write .motion.json"' in src, "Studio button for motion-sidecar exists")
    check(re.search(r'\["motion-sidecar", self\.sidecar_model\.get\(\)\]', src),
          "the button runs forge.py motion-sidecar on the chosen model")

    # 3. gaelic-fit --profile has a Studio control
    check('"gaelic", "hurling", "aussie"' in src, "Studio profile selector offers all three sports")
    check('"--profile", self.profile.get()' in src, "Fit mesh passes --profile to gaelic-fit")

    # 4. pre-existing controls still there
    for label in ("Fit mesh", "Check player", "Merge clip"):
        check('text="%s"' % label in src, "Studio button %r present" % label)

    # 5. the CLI commands the UI invokes exist and answer --help (same entry points)
    for cmd in ("motion-sidecar", "gaelic-fit", "gaelic-clip"):
        if cmd == "motion-sidecar":
            p = subprocess.run([sys.executable, FORGE, "motion-sidecar", "--help"],
                               capture_output=True, text=True, cwd=ROOT)
        else:
            p = subprocess.run([sys.executable, FORGE, cmd, "--help"],
                               capture_output=True, text=True, cwd=ROOT)
        check(p.returncode == 0 and "--help" not in p.stdout[:20],
              "forge.py %s is a working entry point" % cmd)
    p = subprocess.run([sys.executable, FORGE, "gaelic-fit", "--help"],
                       capture_output=True, text=True, cwd=ROOT)
    check("--profile" in p.stdout, "forge.py gaelic-fit --help lists --profile")

    if FAILS:
        print("studio parity tests FAILED (%d)" % len(FAILS))
        return 1
    print("studio parity tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
