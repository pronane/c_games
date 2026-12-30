"""Tools tab (v11.71, #830): the script-only utilities exposed as Studio controls.

Autoskin, Meshy, Package and Summary were reachable only through `forge.py`.
Every control here runs `forge.py <cmd>` itself, so the UI and the script
produce identical output (the strongest form of parity). The pure `*_argv`
builders are checked headlessly by tools/test_ui_parity.py; the parity
matrix lives in UI_PARITY.md and is enforced by tools/check_ui_parity.py.
"""
from __future__ import annotations

import os
import queue
import subprocess
import sys
import threading

try:
    import tkinter as tk
    from tkinter import filedialog, ttk
except ImportError:                                  # headless: builders still import
    tk = None

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


# ---- pure argv builders (tested headlessly; the UI passes the same values) ----

def autoskin_argv(mesh, skeleton="", name="", smooth="", glb=""):
    """forge.py autoskin MESH [--skeleton RIG] [--name N] [--smooth K] [--glb OUT]"""
    a = ["autoskin"]
    if (mesh or "").strip():
        a.append(mesh.strip())
    if (skeleton or "").strip():
        a += ["--skeleton", skeleton.strip()]
    if (name or "").strip():
        a += ["--name", name.strip()]
    if (smooth or "").strip():
        a += ["--smooth", str(int(smooth))]
    if (glb or "").strip():
        a += ["--glb", glb.strip()]
    return a


def meshy_argv(sub, pack="", prompts="", moves="", mode="", max_credits="", dry_run=False, force=False, search="",
               sport="", identity="", plan="", hero_dir=""):
    """forge.py meshy {balance|library|pack|motion|import|hero} [options]"""
    a = ["meshy", (sub or "balance").strip()]
    if a[1] == "kit-clean":                     # paint marks out of a generated hero's kit (no credits, #830)
        a.append((hero_dir or "").strip())
        for xy in (search or "").split(";"):        # the Search field carries reviewer approvals: "X,Y;COLOUR:X,Y,W,H"
            if xy.strip():
                a += ["--box" if ":" in xy else "--approve", xy.strip()]
        if dry_run:
            a.append("--dry-run")
        return a
    if a[1] == "hero":                          # a rigged fictional athlete per identity (#830)
        for flag, v in (("--sport", sport), ("--identity", identity), ("--plan", plan)):
            if (v or "").strip():
                a += [flag, v.strip()]
        pack = prompts = moves = mode = search = ""
    if (pack or "").strip():
        a += ["--pack", pack.strip()]
    if (prompts or "").strip():
        a += ["--prompts", prompts.strip()]
    if (moves or "").strip():
        a += ["--moves", moves.strip()]
    if (mode or "").strip():
        a += ["--mode", mode.strip()]
    if (max_credits or "").strip():
        a += ["--max-credits", str(int(max_credits))]
    if (search or "").strip():
        a += ["--search", search.strip()]
    if dry_run:
        a.append("--dry-run")
    if force:
        a.append("--force")
    return a


def package_argv(char, out, images="", verify=False, max_mb=""):
    """forge.py package --char C --out O [images...] [--verify] [--max-mb N]"""
    a = ["package", "--char", (char or "").strip(), "--out", (out or "").strip()]
    imgs = [p for p in (images or "").split(";") if p.strip()]
    a += [p.strip() for p in imgs]
    if verify:
        a.append("--verify")
    if (max_mb or "").strip():
        a += ["--max-mb", str(float(max_mb))]
    return a


def summary_argv(images, out, height="", max_w="", title=""):
    """forge.py summary images... --out O [--height H] [--max-w W] [--title T]"""
    imgs = [p.strip() for p in (images or "").split(";") if p.strip()]
    a = ["summary"] + imgs + ["--out", (out or "").strip()]
    if (height or "").strip():
        a += ["--height", str(int(height))]
    if (max_w or "").strip():
        a += ["--max-w", str(int(max_w))]
    if (title or "").strip():
        a += ["--title", title.strip()]
    return a


class ToolsTab:
    """Four script-parity tools on one tab: autoskin, meshy, package, summary."""

    def __init__(self, app, tab):
        if tk is None:
            raise RuntimeError("ToolsTab needs tkinter (python3-tk)")
        self.app = app
        self._proc = None
        self._q: "queue.Queue" = queue.Queue()
        self.v = {k: tk.StringVar() for k in
                  ("mesh", "skeleton", "aname", "smooth", "aglb",
                   "msub", "mpack", "mprompts", "mmoves", "mmode", "mcredits", "msearch", "msport", "midentity", "mplan", "mherodir",
                   "pchar", "pout", "pimages", "pmaxmb",
                   "simages", "sout", "sheight", "smaxw", "stitle")}
        self.b = {"mdry": tk.BooleanVar(), "mforce": tk.BooleanVar(), "pverify": tk.BooleanVar()}
        self.status = tk.StringVar(value="Tools run forge.py itself - the UI and the script produce the same output.")
        self._build(tab)

    # ---- form ----

    def _build(self, tab):
        pad = {"padx": 4, "pady": 2}
        row = 0

        def field(parent, label, key, browse=None, width=34):
            nonlocal row
            ttk.Label(parent, text=label).grid(row=row, column=0, sticky="w", **pad)
            ttk.Entry(parent, textvariable=self.v[key], width=width).grid(row=row, column=1, sticky="we", **pad)
            if browse:
                ttk.Button(parent, text="...", width=3,
                           command=lambda k=key, b=browse: self._browse(k, b)).grid(row=row, column=2, **pad)
            else:
                ttk.Frame(parent, width=3).grid(row=row, column=2)
            row += 1

        def head(parent, text):
            nonlocal row
            ttk.Label(parent, text=text, style="H.TLabel").grid(row=row, column=0, columnspan=3, sticky="w", **pad)
            row += 1

        def check(parent, label, key):
            nonlocal row
            ttk.Checkbutton(parent, text=label, variable=self.b[key]).grid(row=row, column=0, columnspan=2, sticky="w", **pad)
            row += 1

        wrap = ttk.Frame(tab)
        wrap.pack(fill=tk.BOTH, expand=True, padx=8, pady=6)
        wrap.columnconfigure(1, weight=1)

        head(wrap, "Autoskin - skin a static mesh onto a library skeleton (forge.py autoskin)")
        field(wrap, "Mesh (OBJ/GLB/FBX) *", "mesh", browse="mesh")
        field(wrap, "Library skeleton", "skeleton")
        field(wrap, "Result name", "aname")
        field(wrap, "Smooth passes", "smooth", width=8)
        field(wrap, "Also write GLB", "aglb", browse="mesh")
        ttk.Button(wrap, text="Run autoskin", command=self.run_autoskin).grid(row=row, column=1, sticky="w", **pad)
        row += 1

        head(wrap, "Meshy AI - clips and models with prompts + provenance (forge.py meshy; needs MESHY_API_KEY)")
        field(wrap, "Subcommand", "msub", width=16)
        self.v["msub"].set("balance")
        ttk.Combobox(wrap, textvariable=self.v["msub"], values=["balance", "library", "pack", "motion", "import", "hero", "kit-clean"],
                     state="readonly", width=14).grid(row=row - 1, column=1, sticky="w", **pad)
        field(wrap, "Pack", "mpack", width=16)
        field(wrap, "Prompts folder", "mprompts", browse="dir")
        field(wrap, "Moves (comma list)", "mmoves")
        field(wrap, "Mode", "mmode", width=8)
        self.v["mmode"].set("swift")
        ttk.Combobox(wrap, textvariable=self.v["mmode"], values=["swift", "prime"], state="readonly", width=8)\
            .grid(row=row - 1, column=1, sticky="w", **pad)
        field(wrap, "Max credits", "mcredits", width=8)
        field(wrap, "Search", "msearch", width=16)
        field(wrap, "Hero sport", "msport", width=16)
        self.v["msport"].set("hurling")
        field(wrap, "Hero identities (comma list)", "midentity")
        field(wrap, "Meshy plan (licence record)", "mplan", width=16)
        field(wrap, "Hero folder (kit-clean; approve marks in Search: X,Y or COLOUR:X,Y,W,H, ;-separated)", "mherodir", browse="dir")
        check(wrap, "Dry run (show what would run)", "mdry")
        check(wrap, "Force regenerate", "mforce")
        ttk.Button(wrap, text="Run meshy", command=self.run_meshy).grid(row=row, column=1, sticky="w", **pad)
        row += 1

        head(wrap, "Package - drop-in zip for a game's assets/ folder (forge.py package)")
        field(wrap, "Character folder *", "pchar", browse="dir")
        field(wrap, "Out zip *", "pout", browse="file")
        field(wrap, "Images (; separated)", "pimages")
        field(wrap, "Max MB", "pmaxmb", width=8)
        check(wrap, "Verify after packing", "pverify")
        ttk.Button(wrap, text="Run package", command=self.run_package).grid(row=row, column=1, sticky="w", **pad)
        row += 1

        head(wrap, "Solved-pose baker (#829): carry->high-catch candidate (not for games)")
        ttk.Button(wrap, text="Run bake", command=self.run_bake).grid(row=row, column=1, sticky="w", **pad)
        row += 1

        head(wrap, "Summary - one-page pipeline summary image (forge.py summary)")
        field(wrap, "Images (; separated) *", "simages")
        field(wrap, "Out image *", "sout", browse="file")
        field(wrap, "Height px", "sheight", width=8)
        field(wrap, "Max width px", "smaxw", width=8)
        field(wrap, "Title", "stitle")
        ttk.Button(wrap, text="Run summary", command=self.run_summary).grid(row=row, column=1, sticky="w", **pad)
        row += 1

        ttk.Label(wrap, textvariable=self.status, wraplength=560).grid(row=row, column=0, columnspan=3, sticky="w", **pad)
        row += 1
        self.log = tk.Text(wrap, height=8, width=72, state=tk.NORMAL)
        self.log.grid(row=row, column=0, columnspan=3, sticky="nsew", **pad)
        wrap.rowconfigure(row, weight=1)

    def _browse(self, key, kind):
        if kind == "dir":
            p = filedialog.askdirectory() or ""
        elif kind == "mesh":
            p = filedialog.askopenfilename(filetypes=[("Mesh", "*.obj *.glb *.gltf *.fbx"), ("All", "*.*")]) or ""
        elif kind == "file":
            p = filedialog.asksaveasfilename() or ""
        else:
            p = ""
        if p:
            self.v[key].set(p)

    # ---- actions (each runs forge.py itself -> UI output == script output) ----

    def run_autoskin(self):
        mesh = self.v["mesh"].get().strip()
        if not mesh:
            self.status.set("Pick a mesh first."); return
        self._run(autoskin_argv(mesh, self.v["skeleton"].get(), self.v["aname"].get(),
                                self.v["smooth"].get(), self.v["aglb"].get()),
                  "Autoskin %s..." % os.path.basename(mesh))

    def run_meshy(self):
        self._run(meshy_argv(self.v["msub"].get(), self.v["mpack"].get(), self.v["mprompts"].get(),
                             self.v["mmoves"].get(), self.v["mmode"].get(), self.v["mcredits"].get(),
                             self.b["mdry"].get(), self.b["mforce"].get(), self.v["msearch"].get(),
                             self.v["msport"].get(), self.v["midentity"].get(), self.v["mplan"].get(),
                             self.v["mherodir"].get()),
                  "Running forge.py meshy %s..." % self.v["msub"].get())

    def run_package(self):
        char = self.v["pchar"].get().strip()
        out = self.v["pout"].get().strip()
        if not char or not out:
            self.status.set("Package needs a character folder and an out zip."); return
        self._run(package_argv(char, out, self.v["pimages"].get(), self.b["pverify"].get(), self.v["pmaxmb"].get()),
                  "Packing %s -> %s..." % (os.path.basename(char), os.path.basename(out)))

    def run_summary(self):
        imgs = [p for p in self.v["simages"].get().split(";") if p.strip()]
        out = self.v["sout"].get().strip()
        if not imgs or not out:
            self.status.set("Summary needs at least one image and an out path."); return
        self._run(summary_argv(self.v["simages"].get(), out, self.v["sheight"].get(),
                               self.v["smaxw"].get(), self.v["stitle"].get()),
                  "Building summary -> %s..." % os.path.basename(out))

    def run_bake(self):
        self._run(["forge.py", "bake-pose",
                   "--out", "motion_candidates/carry_to_high_catch",
                   "--report", "motion_candidates/carry_to_high_catch/bake_report.json"],
                  "Baking carry->high-catch candidate (two-bone reach)...")

    # ---- subprocess pump (same shape as the Motion tab) ----

    def _run(self, argv, msg):
        if self._proc is not None:
            self.status.set("Busy - wait for the last action to finish."); return
        if not argv or not argv[1:]:
            self.status.set("Nothing to run."); return
        self.status.set(msg)
        self.log.delete("1.0", tk.END)
        full = [sys.executable, "-u", os.path.join(HERE, "forge.py")] + list(argv)
        try:
            self._proc = subprocess.Popen(full, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                          text=True, bufsize=1, cwd=HERE)
        except OSError as e:
            self.status.set(str(e)); return
        proc = self._proc

        def pump():
            for line in proc.stdout:
                self._q.put(("line", line))
            self._q.put(("done", proc.wait()))
        threading.Thread(target=pump, daemon=True).start()
        self._drain()

    def _drain(self):
        try:
            while True:
                kind, val = self._q.get_nowait()
                if kind == "line":
                    self.log.insert(tk.END, val)
                    self.log.see(tk.END)
                else:
                    self._proc = None
                    self.status.set("Done (exit %s)." % val)
        except queue.Empty:
            pass
        self.app.root.after(120, self._drain)
