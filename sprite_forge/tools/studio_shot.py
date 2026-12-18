#!/usr/bin/env python3
"""#829 AC5: a live Studio screenshot for PR evidence.

Opens the Studio window, selects the Gaelic / Meshy tab, sets the sport
profile so the profile selector and the bake-pose row are on screen, and
captures the window to a PNG. Needs Tk and a display:

    xvfb-run -a python tools/studio_shot.py out.png [--profile hurling]

Exit codes: 0 = shot written (or this Python has no tkinter - printed as
SKIPPED, matching tools/test_studio_tabs.py); 2 = a display is up but the
capture failed; 1 = the window failed to build.
"""
from __future__ import annotations

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)


def main():
    args = [a for a in sys.argv[1:] if a]
    out = "studio_shot.png"
    profile = "hurling"
    i = 0
    while i < len(args):
        if args[i] == "--profile" and i + 1 < len(args):
            profile = args[i + 1]; i += 2
        elif not args[i].startswith("--"):
            out = args[i]; i += 1
        else:
            print("usage: studio_shot.py [out.png] [--profile gaelic|hurling|aussie]")
            return 2
    try:
        import tkinter  # noqa: F401
    except ImportError:
        print("SKIPPED: this Python has no tkinter (the Studio needs it)")
        return 0

    import tkinter as tk
    from sforge import gui

    root = tk.Tk()
    root.geometry("1400x900")
    try:
        app = gui.Studio(root)
        root.update()
        app.nb.select(app.gaelictab)
        app.gaelic.profile.set(profile)
        root.update_idletasks()
        root.update()
        x, y = root.winfo_rootx(), root.winfo_rooty()
        w, h = root.winfo_width(), root.winfo_height()
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        saved = False
        try:
            from PIL import ImageGrab
            ImageGrab.grab(bbox=(x, y, x + w, y + h)).save(out)
            saved = True
        except Exception:                                          # noqa: BLE001
            pass
        if not saved:
            try:
                subprocess.run(["import", "-window", "root", out], check=True,
                               capture_output=True, timeout=60)
                saved = True
            except Exception:                                      # noqa: BLE001
                saved = False
        root.destroy()
        if not saved:
            print("FAILED: no capture method worked (PIL ImageGrab / import)")
            return 2
        print("shot -> %s (Gaelic tab, profile=%s)" % (out, profile))
        return 0
    except Exception as e:                                          # noqa: BLE001
        try:
            root.destroy()
        except Exception:                                          # noqa: BLE001
            pass
        print("FAILED: %s" % e)
        return 1


if __name__ == "__main__":
    sys.exit(main())
