"""Interactive monitor-region selection for screen recordings."""
from __future__ import annotations


def select_region(monitor: int = 1) -> tuple[int, int, int, int]:
    """Return a desktop-coordinate rectangle selected by dragging on a monitor."""
    try:
        import mss
        import tkinter as tk
    except ImportError as exc:
        raise RuntimeError("Interactive region selection requires mss and Tkinter.") from exc

    with mss.mss() as capture:
        if monitor < 1 or monitor >= len(capture.monitors):
            raise ValueError(f"Monitor {monitor} is unavailable; choose 1..{len(capture.monitors) - 1}.")
        bounds = dict(capture.monitors[monitor])

    root = tk.Tk()
    root.title("Select recording region")
    root.overrideredirect(True)
    root.attributes("-topmost", True)
    root.attributes("-alpha", 0.28)
    root.geometry(
        f"{bounds['width']}x{bounds['height']}{bounds['left']:+d}{bounds['top']:+d}"
    )

    canvas = tk.Canvas(root, bg="#111111", cursor="crosshair", highlightthickness=0)
    canvas.pack(fill="both", expand=True)
    canvas.create_text(
        18, 18, anchor="nw",
        text="Drag to select the area to record. Press Esc to cancel.",
        fill="white", font=("Segoe UI", 16, "bold"),
    )

    start: tuple[int, int] | None = None
    rectangle_id: int | None = None
    selection: tuple[int, int, int, int] | None = None

    def begin(event) -> None:
        nonlocal start, rectangle_id
        start = (event.x, event.y)
        if rectangle_id is not None:
            canvas.delete(rectangle_id)
        rectangle_id = None

    def update(event) -> None:
        nonlocal rectangle_id
        if start is None:
            return
        x1, y1 = start
        if rectangle_id is not None:
            canvas.delete(rectangle_id)
        rectangle_id = canvas.create_rectangle(
            x1, y1, event.x, event.y, outline="#00ff80", width=3
        )

    def finish(event) -> None:
        nonlocal selection, start
        if start is None:
            return
        x1, y1 = start
        left, top = min(x1, event.x), min(y1, event.y)
        width, height = abs(event.x - x1), abs(event.y - y1)
        if width < 2 or height < 2:
            start = None
            return
        selection = (
            bounds["left"] + left, bounds["top"] + top, width, height
        )
        root.quit()

    def cancel(_event=None) -> None:
        root.quit()

    canvas.bind("<ButtonPress-1>", begin)
    canvas.bind("<B1-Motion>", update)
    canvas.bind("<ButtonRelease-1>", finish)
    root.bind("<Escape>", cancel)
    root.protocol("WM_DELETE_WINDOW", cancel)
    root.focus_force()
    try:
        root.mainloop()
    finally:
        root.destroy()

    if selection is None:
        raise RuntimeError("Region selection was cancelled.")
    return selection
