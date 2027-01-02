from __future__ import annotations

import tkinter as tk
import webbrowser
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from typing import Optional

from .server import CaptureServer


class RecorderWindow:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("c_games Screen Recorder")
        self.root.minsize(440, 270)
        self.root.resizable(False, False)
        self.session: Optional[CaptureServer] = None
        self.output_path: Optional[Path] = None
        self._close_requested = False
        self.status = tk.StringVar(value="Choose a destination, then start a capture.")
        self.destination = tk.StringVar(value=str(Path.home() / "Videos" / "c-games-demo.webm"))
        self._build()
        self.root.protocol("WM_DELETE_WINDOW", self._close)

    def _build(self) -> None:
        frame = ttk.Frame(self.root, padding=18)
        frame.grid(sticky="nsew")
        self.root.columnconfigure(0, weight=1)
        frame.columnconfigure(1, weight=1)

        ttk.Label(frame, text="Record a tab, window, screen, or selected area",
                  font=("TkDefaultFont", 12, "bold")).grid(
                      row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        ttk.Label(frame, text="Save as").grid(row=1, column=0, sticky="w")
        ttk.Entry(frame, textvariable=self.destination, width=42).grid(
            row=1, column=1, sticky="ew", padx=(8, 8))
        ttk.Button(frame, text="Browse...", command=self._browse).grid(row=1, column=2)
        ttk.Label(
            frame,
            text="Start opens the browser's secure share picker. Choose a tab, window, or screen; "
                 "optionally drag over the preview to crop. Enable audio sharing in the picker "
                 "to include supported system/tab audio.",
            wraplength=400,
            justify="left",
        ).grid(row=2, column=0, columnspan=3, sticky="w", pady=(12, 14))
        self.start_button = ttk.Button(frame, text="Start recording", command=self._start)
        self.start_button.grid(row=3, column=0, sticky="w")
        self.stop_button = ttk.Button(frame, text="Stop and save", command=self._stop, state="disabled")
        self.stop_button.grid(row=3, column=1, sticky="w")
        ttk.Label(frame, textvariable=self.status, wraplength=400, justify="left").grid(
            row=4, column=0, columnspan=3, sticky="w", pady=(16, 0))

    def _browse(self) -> None:
        initial = Path(self.destination.get()).expanduser()
        chosen = filedialog.asksaveasfilename(
            title="Save screen recording",
            initialdir=str(initial.parent),
            initialfile=initial.name,
            defaultextension=".webm",
            filetypes=[("WebM video", "*.webm")],
        )
        if chosen:
            self.destination.set(chosen)

    def _start(self) -> None:
        raw_path = self.destination.get().strip()
        if not raw_path:
            messagebox.showerror("Choose a destination", "Select a file name for the recording.")
            return
        output = Path(raw_path).expanduser()
        if output.suffix.lower() != ".webm":
            output = output.with_suffix(".webm")
            self.destination.set(str(output))
        if output.exists() and not messagebox.askyesno(
            "Replace file?", f"{output.name} already exists. Replace it?"
        ):
            return
        try:
            session = CaptureServer(output)
            session.start()
        except OSError as exc:
            messagebox.showerror("Could not start recording", str(exc))
            return
        self.session = session
        self.output_path = output
        try:
            opened = webbrowser.open(session.url, new=1, autoraise=True)
        except webbrowser.Error:
            opened = False
        self.start_button.configure(state="disabled")
        self.stop_button.configure(state="normal")
        self.status.set(
            "In the browser tab: choose a capture source, optionally select an area, then start."
            if opened else
            f"Open this capture page in a supported browser: {session.url}"
        )
        self.root.after(500, self._poll)

    def _stop(self) -> None:
        if self.session is None:
            return
        self.session.request_stop()
        self.status.set("Waiting for the browser to stop and save the WebM...")

    def _poll(self) -> None:
        session = self.session
        if session is None:
            return
        if session.finished.is_set():
            if session.state == "finished":
                self.status.set(f"Saved recording: {session.output_path}")
            elif session.state == "cancelled":
                self.status.set(session.detail)
            else:
                self.status.set(f"Recording error: {session.detail}")
            self.start_button.configure(state="normal")
            self.stop_button.configure(state="disabled")
            session.close()
            self.session = None
            return
        if session.state == "recording":
            self.status.set(
                f"Recording... {session.bytes_written / (1024 * 1024):.1f} MiB received. "
                "Use Stop and save when finished."
            )
        elif session.state == "error":
            self.status.set(f"Recording error: {session.detail}")
        self.root.after(500, self._poll)

    def _close(self) -> None:
        if self.session is not None and not self.session.finished.is_set():
            if not self._close_requested:
                if not messagebox.askyesno(
                    "Recording may be active",
                    "Stop and close the recorder? The browser must finalize the current capture first.",
                ):
                    return
                self._close_requested = True
                self.session.request_stop()
            self.root.after(500, self._close)
            return
        if self.session is not None:
            self.session.close()
        self.root.destroy()


def main() -> None:
    root = tk.Tk()
    RecorderWindow(root)
    root.mainloop()
