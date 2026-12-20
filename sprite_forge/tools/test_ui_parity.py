#!/usr/bin/env python3
"""#830 parity tests: every scriptable capability has a Studio UI control and the
Tools tab's forms build exactly the forge.py command lines they claim to.

    python tools/test_ui_parity.py

1 the Tools tab's argv builders produce the documented forge.py commands
2 a missing / empty required field never runs a bare command
3 the parity matrix covers every forge.py capability (no script-only features)
4 every matrix probe exists in the Studio UI sources
5 the checker exits 0 (and would exit 1 on a gap)
"""
from __future__ import annotations

import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-70s %s" % ("PASS" if ok else "FAIL", name, detail))


from sforge.gui_tools import autoskin_argv, meshy_argv, package_argv, summary_argv  # noqa: E402
import check_ui_parity  # noqa: E402


def argv_checks():
    a = autoskin_argv("/tmp/body.obj", "sforge_mannequin", "body_skin", "2", "/tmp/body.glb")
    rec("1a autoskin form -> forge.py autoskin MESH --skeleton --name --smooth --glb",
        a == ["autoskin", "/tmp/body.obj", "--skeleton", "sforge_mannequin", "--name", "body_skin",
              "--smooth", "2", "--glb", "/tmp/body.glb"], str(a))
    a = autoskin_argv("/tmp/body.obj")
    rec("1b autoskin defaults add no flags", a == ["autoskin", "/tmp/body.obj"], str(a))
    a = meshy_argv("motion", pack="gaelic", moves="solo,strike", mode="prime", max_credits="40", dry_run=True)
    rec("1c meshy form -> forge.py motion --pack --moves --mode --max-credits --dry-run",
        a == ["meshy", "motion", "--pack", "gaelic", "--moves", "solo,strike", "--mode", "prime",
              "--max-credits", "40", "--dry-run"], str(a))
    a = meshy_argv("hero", pack="gaelic", sport="hurling", identity="v0,v1", plan="Pro", max_credits="300", dry_run=True)
    rec("1e meshy hero form -> forge.py meshy hero --sport --identity --plan --max-credits --dry-run (no pack args)",
        a == ["meshy", "hero", "--sport", "hurling", "--identity", "v0,v1", "--plan", "Pro", "--max-credits", "300", "--dry-run"], str(a))
    a = meshy_argv("kit-clean", pack="gaelic", hero_dir="library_owned/src/meshy/hero/hurling/v0", dry_run=True, search="10,20; cream:1,2,3,4")
    rec("1f meshy kit-clean form -> forge.py meshy kit-clean HERO_DIR --approve X,Y ... --dry-run",
        a == ["meshy", "kit-clean", "library_owned/src/meshy/hero/hurling/v0", "--approve", "10,20", "--box", "cream:1,2,3,4", "--dry-run"], str(a))
    a = meshy_argv("balance")
    rec("1d meshy balance runs bare", a == ["meshy", "balance"], str(a))
    a = package_argv("/out/mike", "/out/mike.zip", "a.png;b.png", verify=True, max_mb="20")
    rec("1e package form -> --char --out images --verify --max-mb",
        a == ["package", "--char", "/out/mike", "--out", "/out/mike.zip", "a.png", "b.png",
              "--verify", "--max-mb", "20.0"], str(a))
    a = summary_argv("a.png;b.png", "/out/sum.png", "520", "900", "Mike")
    rec("1f summary form -> images --out --height --max-w --title",
        a == ["summary", "a.png", "b.png", "--out", "/out/sum.png", "--height", "520",
              "--max-w", "900", "--title", "Mike"], str(a))
    rec("2a empty mesh keeps only the verb (UI blocks the run)",
        autoskin_argv("") == ["autoskin"], str(autoskin_argv("")))
    rec("2b empty images keeps only the verb",
        summary_argv("", "/o.png") == ["summary", "--out", "/o.png"], str(summary_argv("", "/o.png")))


def parity_checks():
    surface = check_ui_parity.cli_surface()
    rows = {r[0] for r in check_ui_parity.MATRIX}
    missing = sorted(surface - rows)
    stale = sorted(rows - surface)
    rec("3 every forge.py capability has a matrix row (no script-only features)",
        not missing and not stale, "missing=%s stale=%s" % (missing, stale))
    sources = check_ui_parity.gui_probes()
    allsrc = "\n".join(sources.values())
    bad = [c for c, _u, p, _h in check_ui_parity.MATRIX if p not in allsrc]
    rec("4 every matrix probe exists in the Studio UI sources", not bad, str(bad))
    gaps = check_ui_parity.run(verbose=False)
    rec("5 the parity checker is clean (would exit 1 on a gap)", not gaps, "; ".join(gaps))


def main():
    argv_checks()
    parity_checks()
    n_ok = sum(1 for _n, ok, _d in R if ok)
    print("\n%d/%d checks passed." % (n_ok, len(R)))
    return 0 if n_ok == len(R) else 1


if __name__ == "__main__":
    sys.exit(main())
