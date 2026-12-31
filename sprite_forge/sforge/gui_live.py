"""Sprite Forge Studio - Live capture tab (#1348).

Webcam (or a fake-camera video) -> live skeleton preview -> candidate clip.
Promote is a separate button. Frames are never saved.
"""
from __future__ import annotations

import os
import queue
import threading

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def live_argv(camera="0", width="1280", height="720", fps="30", rig="mannequin", clip="live_take",
              source="", mirror=False, tracker="auto", candidates=""):
    """CLI the tab would run for a headless fake-camera take (checked without a window)."""
    a = ["mocap", "live", "--camera", str(camera), "--width", str(width), "--height", str(height),
         "--fps", str(fps), "--rig", rig or "mannequin", "--clip", clip or "live_take"]
    if source:
        a += ["--source", source, "--tracker", tracker or "auto", "--headless", "--record-all"]
    else:
        a += ["--tracker", tracker or "auto"]
    if mirror:
        a.append("--mirror")
    if candidates:
        a += ["--candidates", candidates]
    return a


def promote_argv(clip, pack="", move="", candidates=""):
    a = ["mocap", "promote", clip]
    if pack:
        a += ["--pack", pack]
    if move:
        a += ["--move", move]
    if candidates:
        a += ["--candidates", candidates]
    return a


class LiveCaptureTab:
    def __init__(self, app, frame):
        import tkinter as tk
        from tkinter import ttk
        self.app, self.root, self.frame = app, app.root, frame
        self.camera = tk.StringVar(value="0")
        self.width = tk.StringVar(value="1280")
        self.height = tk.StringVar(value="720")
        self.fps = tk.StringVar(value="30")
        self.rig = tk.StringVar(value="mannequin")
        self.clip = tk.StringVar(value="live_take")
        self.source = tk.StringVar(value="")
        self.pack = tk.StringVar(value="soccer")
        self.move = tk.StringVar(value="idle")
        self.mirror = tk.BooleanVar(value=False)
        self.status = tk.StringVar(value="Idle. Skeleton only — webcam frames are not saved.")
        self.session = None
        self.src = None
        self.tracker = None
        self._job = None
        self._q = queue.Queue()
        self._ui()
        self.root.after(40, self._tick)

    def _ui(self):
        import tkinter as tk
        from tkinter import ttk
        outer = ttk.Frame(self.frame)
        outer.pack(fill=tk.BOTH, expand=True, padx=8, pady=6)
        left = ttk.Frame(outer, width=420)
        left.pack(side=tk.LEFT, fill=tk.Y)
        right = ttk.Frame(outer)
        right.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=(12, 0))
        ttk.Label(left, text="Live capture", font=("Segoe UI", 12, "bold")).pack(anchor="w")
        ttk.Label(left, text="A performance in front of the webcam becomes a candidate clip on the shared skeleton. "
                  "Promote is a separate step. Frames stay in memory.", wraplength=400).pack(anchor="w", pady=(0, 8))

        def row(label, var, width=12):
            f = ttk.Frame(left)
            f.pack(fill=tk.X, pady=2)
            ttk.Label(f, text=label, width=16).pack(side=tk.LEFT)
            ttk.Entry(f, textvariable=var, width=width).pack(side=tk.LEFT, fill=tk.X, expand=True)

        camrow = ttk.Frame(left)
        camrow.pack(fill=tk.X, pady=2)
        ttk.Label(camrow, text="Camera", width=16).pack(side=tk.LEFT)
        self.cam_combo = ttk.Combobox(camrow, textvariable=self.camera, width=10, values=["0", "1", "2", "3"])
        self.cam_combo.pack(side=tk.LEFT)
        ttk.Button(camrow, text="Refresh cameras", command=self.refresh_cameras).pack(side=tk.LEFT, padx=6)
        row("Width", self.width)
        row("Height", self.height)
        row("FPS", self.fps)
        row("Rig", self.rig)
        row("Clip name", self.clip)
        src = ttk.Frame(left)
        src.pack(fill=tk.X, pady=2)
        ttk.Label(src, text="Fake camera", width=16).pack(side=tk.LEFT)
        ttk.Entry(src, textvariable=self.source).pack(side=tk.LEFT, fill=tk.X, expand=True)
        ttk.Button(src, text="...", width=3, command=self._pick_source).pack(side=tk.LEFT, padx=4)
        ttk.Checkbutton(left, text="Mirror", variable=self.mirror).pack(anchor="w", pady=4)

        btns = ttk.Frame(left)
        btns.pack(fill=tk.X, pady=8)
        ttk.Button(btns, text="Start preview", command=self.start_preview).pack(side=tk.LEFT, padx=2)
        ttk.Button(btns, text="Calibrate", command=self.calibrate).pack(side=tk.LEFT, padx=2)
        ttk.Button(btns, text="Record", command=self.record).pack(side=tk.LEFT, padx=2)
        ttk.Button(btns, text="Stop", command=self.stop).pack(side=tk.LEFT, padx=2)

        ttk.Label(left, text="Promote to pack (explicit)").pack(anchor="w", pady=(10, 2))
        row("Pack", self.pack)
        row("Move", self.move)
        ttk.Button(left, text="Promote to pack", command=self.promote).pack(anchor="w", pady=4)
        ttk.Label(left, textvariable=self.status, wraplength=400).pack(anchor="w", pady=8)

        self.canvas = tk.Canvas(right, background="#1c2028", highlightthickness=0)
        self.canvas.pack(fill=tk.BOTH, expand=True)
        ttk.Label(right, text="Live 3D preview of the driven rig (shared skeleton). Issue #456.").pack(anchor="w")

    def _pick_source(self):
        from tkinter import filedialog
        p = filedialog.askopenfilename(title="Fake-camera video", filetypes=[("Video", "*.mp4 *.mov *.webm *.avi"), ("All", "*.*")])
        if p:
            self.source.set(p)

    def refresh_cameras(self):
        try:
            from .live_mocap import list_cameras
            cams = list_cameras()
            self.cam_combo["values"] = [str(i) for i, _ in cams] or ["0"]
            self.status.set("Cameras: " + (", ".join(lab for _, lab in cams) or "none found"))
        except Exception as e:
            self.status.set("Camera list failed: %s" % e)

    def start_preview(self):
        self.stop_preview_only()
        try:
            from .live_mocap import FrameSource, LiveSession, make_tracker
            source = self.source.get().strip() or None
            cam = int(self.camera.get() or 0)
            self.src = FrameSource(camera=cam, source=source, width=int(self.width.get() or 1280),
                                   height=int(self.height.get() or 720), fps=float(self.fps.get() or 30))
            tracker = "markers" if source and "marker" in os.path.basename(source).lower() else "auto"
            self.tracker = make_tracker(tracker, hands=True, face=False)
            self.session = LiveSession(self.tracker, fps=self.src.fps, mirror=self.mirror.get(),
                                       rig_name=self.rig.get() or "mannequin")
            self.status.set("Preview running. Calibrate with a T-pose, then Record.")
            self._pump()
        except Exception as e:
            self.status.set("Could not start: %s" % e)
            from tkinter import messagebox
            messagebox.showerror("Live capture", str(e))

    def _pump(self):
        if self.src is None or self.session is None:
            return
        frame, frame2 = self.src.read()
        if frame is None:
            if self.session.recording:
                self.stop()
            else:
                self.status.set("Source ended.")
            return
        self.session.mirror = self.mirror.get()
        self.session.process(frame, frame2)
        self._draw()
        self._job = self.root.after(15, self._pump)

    def _draw(self):
        c = self.canvas
        c.delete("all")
        w, h = max(c.winfo_width(), 40), max(c.winfo_height(), 40)
        pts = (self.session.last_preview if self.session else None) or {}
        bones = [("hips", "chest"), ("chest", "head"), ("chest", "hand_L"), ("chest", "hand_R"),
                 ("hips", "foot_L"), ("hips", "foot_R"), ("thigh_L", "shin_L"), ("shin_L", "foot_L"),
                 ("thigh_R", "shin_R"), ("shin_R", "foot_R")]
        scale = h * 0.38

        def proj(p):
            return w * 0.5 + scale * p[0], h * 0.88 - scale * p[1]

        for a, b in bones:
            if a in pts and b in pts:
                c.create_line(*proj(pts[a]), *proj(pts[b]), fill="#7ad0ff", width=3)
        for p in pts.values():
            x, y = proj(p)
            c.create_oval(x - 4, y - 4, x + 4, y + 4, fill="#ffe08a", outline="")
        info = self.session.last_info if self.session else {}
        rec = "REC  " if self.session and self.session.recording else ""
        c.create_text(10, 12, anchor="w", fill="#eeeeee",
                      text="%s%s" % (rec, "tracking" if info.get("ok") else "no person"))

    def calibrate(self):
        if self.session is None:
            self.start_preview()
        if self.session:
            self.session.start_calibrate(20)
            self.status.set("Calibrating: hold a T-pose or A-pose, full body in frame.")

    def record(self):
        if self.session is None:
            self.start_preview()
        if self.session:
            self.session.start_record()
            self.status.set("Recording skeleton only…")

    def stop(self):
        if self.session and self.session.recording:
            self.session.stop_record()
            try:
                from .live_mocap import finish_recording
                dest, rec, meta = finish_recording(self.session, self.clip.get() or "live_take")
                self.status.set("Candidate %s  gate %s  → %s. Promote is a separate button."
                                % (rec["name"], meta["quality_gate"], dest))
            except Exception as e:
                self.status.set("Stop failed: %s" % e)
        self.stop_preview_only()

    def stop_preview_only(self):
        if self._job:
            try:
                self.root.after_cancel(self._job)
            except Exception:
                pass
            self._job = None
        if self.src is not None:
            try:
                self.src.close()
            except Exception:
                pass
            self.src = None
        if self.tracker is not None and hasattr(self.tracker, "close"):
            try:
                self.tracker.close()
            except Exception:
                pass
            self.tracker = None

    def promote(self):
        clip = self.clip.get().strip()
        if not clip:
            from tkinter import messagebox
            messagebox.showerror("Promote", "Set the clip name first.")
            return
        try:
            from .live_mocap import promote
            out, pack = promote(clip, pack=self.pack.get().strip() or None, move=self.move.get().strip() or None)
            self.status.set("Promoted %s → %s%s" % (clip, out, ("  pack " + pack) if pack else ""))
        except Exception as e:
            from tkinter import messagebox
            messagebox.showerror("Promote", str(e))
            self.status.set("Promote failed: %s" % e)

    def _tick(self):
        self.root.after(200, self._tick)
