#!/usr/bin/env python3
"""Compare Arena FC benchmark runs (Tests/Benchmarks) for a change against its base.

    python3 Tools/compare_benchmarks.py --base-perf b1.json [b2.json ...] --head-perf h1.json [h2.json ...] \
        --base-gameplay base_gameplay.json --head-gameplay head_gameplay.json \
        [--base-gameplay-real base_real.json --head-gameplay-real head_real.json] \
        [--targets Tools/benchmark_targets.json] [--summary FILE] [--out result.json]

Performance: the fastest over all runs given (CI alternates base and head on one runner so drift
hits both).  Fails if the head is more than max_slowdown slower than the base, or goes over the
measure's budget_us when the base was within it.  Fastest, not median: about one process in five runs
the same code 20-25% slower from start to finish, so the median of three flipped by itself (a false
failure in about 1 comparison in 10); the fastest of each side agreed within 2% on nine real CI runs.

Gameplay: the matches are deterministic, so a difference is a real change in how the game plays.
Each pace profile has its own yardstick: --*-gameplay (FC 25 pace) against the 'gameplay' section,
--*-gameplay-real (real-football pace) against 'gameplay_real'.  The change fails if it moves a stat
further outside its band than the base was (by more than the stat's tolerance).
Stats inside the band may move freely.  'must' rules always apply.

Without base files (e.g. the base predates the benchmarks) it reports the head numbers only.
Exits 1 when a rule fails.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import gate_annotate  # noqa: E402
except ImportError:  # a checkout without it (a base side): plain-text failures, never a crash
    class gate_annotate:  # noqa: N801
        @staticmethod
        def error(gate, measure, *a, **k):
            print("GATE FAIL %s: %s %s" % (gate, measure, a))
HERE = os.path.dirname(os.path.abspath(__file__))


def load_all(paths):
    out = []
    for p in paths or []:
        if p and os.path.exists(p) and os.path.getsize(p) > 0:
            out.append(json.load(open(p)))
    return out


def get(d, dotted):
    for k in dotted.split("."):
        if not isinstance(d, dict) or k not in d:
            return None
        d = d[k]
    return d


def outside(v, band):
    lo, hi = band
    return lo - v if v < lo else v - hi if v > hi else 0.0


def profile_of(run):
    """The pace profile a gameplay run used.  Runs from before profiles existed were FC 25 at
    TimeSpeed 7.5, or the real-time yardstick at TimeSpeed 1 with FC 25 movement."""
    if run is None:
        return None
    if "profile" in run:
        return run["profile"]
    return "fc25" if abs(run.get("time_speed", 1.0) - 7.5) < 1e-3 else "legacy"


def gameplay_table(lines, rows, fails, rules, hg, bg, profile, title):
    hm = hg["per_match_mean"]
    bm = bg["per_match_mean"] if bg else None
    # A base run with another profile or clock (the first run after a yardstick change) is
    # not comparable: report it, don't gate on it.
    ts_h, ts_b = hg.get("time_speed", 1.0), (bg.get("time_speed", 1.0) if bg else None)
    mismatch = bg is not None and (abs((ts_b or 1.0) - ts_h) > 1e-3 or profile_of(bg) != profile_of(hg))
    if mismatch:
        msg = "%s: base ran %s at TimeSpeed %g, this change %s at %g: reported, not gated" % (
            title, profile_of(bg), ts_b or 1.0, profile_of(hg), ts_h)
        print("::warning title=benchmarks::" + msg)
        lines += ["", "> ⚠ " + msg + "."]
    lines += ["", "### Gameplay, %s (per match at TimeSpeed %g, both teams, mean of %d AI-vs-AI matches)" % (
        title, ts_h, hg.get("matches", 0)), "",
              "| | stat | target | base | this change | gap to target |", "|---|---|---|---|---|---|"]
    for key, rule in rules.items():
        h = hm.get(key)
        if h is None:
            continue
        band = rule.get(profile, rule.get("fc25", rule.get("real")))
        gh = outside(h, band)
        b = bm.get(key) if bm else None
        ok = True
        if b is not None and not mismatch:
            gb = outside(b, band)
            ok = gh <= gb + rule["tolerance"]
        label = "gameplay %s: %s" % (profile, key)
        if not ok:
            fails.append(label)
            gate_annotate.error("benchmarks", label, h, b, "gap to target %g-%g may grow by %g" % (
                band[0], band[1], rule["tolerance"]), "gap %.2f vs base gap %.2f" % (gh, outside(b, band)))
        status = "✅" if ok and gh == 0 else ("❌" if not ok else "🟡")
        gap = "in range" if gh == 0 else ("%.1f %s" % (gh, "below" if h < band[0] else "above"))
        lines.append("| %s | %s | %g–%g | %s | %.1f | %s |" % (
            status, key.replace("_", " "), band[0], band[1], "%.1f" % b if b is not None else "n/a", h, gap))
        rows.append(dict(kind="gameplay", profile=profile, key=key, base=b, head=h, band=band, gap=gh, ok=ok))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--base-perf", nargs="*", default=[])
    ap.add_argument("--head-perf", nargs="*", default=[])
    ap.add_argument("--base-gameplay")
    ap.add_argument("--head-gameplay", required=True)
    ap.add_argument("--base-gameplay-real", help="base run of Bench gameplay --profile real")
    ap.add_argument("--head-gameplay-real", help="this change's run of Bench gameplay --profile real")
    ap.add_argument("--targets", default=os.path.join(HERE, "benchmark_targets.json"))
    ap.add_argument("--references", default=os.path.join(HERE, "reference_targets_efootball27.json"),
                    help="#747 shape/flow reference bands (information only)")
    ap.add_argument("--head-carrier", help="Bench carrier --out (the scripted human-carrier scenarios)")
    ap.add_argument("--base-carrier", help="base run of Bench carrier")
    ap.add_argument("--summary")
    ap.add_argument("--out")
    a = ap.parse_args(argv)
    T = json.load(open(a.targets))
    bp, hp = load_all(a.base_perf), load_all(a.head_perf)
    bg = load_all([a.base_gameplay])
    hg = load_all([a.head_gameplay])[0]
    bg = bg[0] if bg else None
    # carrier runs (scripted scenarios, #745/#746) - may also feed must rules
    hc = (load_all([a.head_carrier]) or [{}])[0]
    bc = (load_all([a.base_carrier]) or [None])[0]
    rows, fails = [], []

    lines = ["## Benchmarks: %s", ""]
    # ---- performance
    lines += ["### Performance (same runner, fastest of %d base / %d head runs)" % (len(bp), len(hp)), "",
              "| | measure | base | this change | change | limit |", "|---|---|---|---|---|---|"]
    for key, rule in T["performance"].items():
        h = min([get(x, key) for x in hp if get(x, key) is not None] or [0])
        b = min([get(x, key) for x in bp if get(x, key) is not None] or [0]) if bp else None
        if b:
            ch = h / b - 1
            ok = ch <= rule["max_slowdown"]
            if not ok:
                fails.append(rule["label"])
                gate_annotate.error("benchmarks", rule["label"], h, b, "+%.0f%% slowdown" % (rule["max_slowdown"] * 100),
                                    "%+.1f%%" % (ch * 100))
            lines.append("| %s | %s | %.1f | %.1f | %+.1f%% | <= +%.0f%% |" % (
                "✅" if ok else "❌", rule["label"], b, h, ch * 100, rule["max_slowdown"] * 100))
            rows.append(dict(kind="perf", key=key, base=b, head=h, change=ch, ok=ok))
        else:
            lines.append("| ➖ | %s | n/a | %.1f | | no base |" % (rule["label"], h))
            rows.append(dict(kind="perf", key=key, base=None, head=h, ok=True))

        most = rule.get("budget_us")
        if most:
            ok = h <= most or (b is not None and b > most)      # already over on this runner: shown, not blamed on this change
            if not ok:
                label = rule["label"] + " budget"
                fails.append(label)
                gate_annotate.error("benchmarks", label, h, b, "<= %g us" % most, "%.1f us" % h)
            lines.append("| %s | %s: 60 fps budget | %s | %.1f | %.0f%% of it | <= %g us |" % (
                "❌" if not ok else "✅" if h <= most else "🟡", rule["label"], "%.1f" % b if b else "n/a", h, 100 * h / most, most))
            rows.append(dict(kind="perf_budget", key=key, base=b, head=h, budget=most, ok=ok))

    # ---- gameplay, one table per pace profile, each against its own yardstick
    hm = hg["per_match_mean"]
    bm = bg["per_match_mean"] if bg else None
    gameplay_table(lines, rows, fails, T["gameplay"], hg, bg, "fc25", "FC 25 pace")
    if a.head_gameplay_real and "gameplay_real" in T:
        hr = load_all([a.head_gameplay_real])[0]
        br = load_all([a.base_gameplay_real])
        gameplay_table(lines, rows, fails, T["gameplay_real"], hr, br[0] if br else None, "real", "real-football pace")

    # ---- #747 shape/flow reference bands (information only: never gates
    # without the owner's OK - #760 A).  Our numbers printed next to the bands.
    if os.path.isfile(a.references):
        refs = json.load(open(a.references))
        lines += ["", "### Shape and flow vs reference bands (#747, information only)", "",
                  "| field | ours | reference band | status | basis |", "|---|---|---|---|---|"]
        for section in ("shape", "flow", "scenario", "duel"):
            for key, rec in (refs.get(section) or {}).items():
                if key.startswith("_"):
                    continue
                ours = get(hm, key)
                if ours is None and hc:
                    # Bench carrier nests its sections under "carrier."
                    ours = get(hc, key)
                    if ours is None:
                        ours = get(hc, "carrier." + key)
                band = rec.get("band")
                lines.append("| %s | %s | %s | %s | %s |" % (
                    key, "n/a" if ours is None else "%.2f" % ours,
                    "%g-%g" % (band[0], band[1]) if band else "pending",
                    rec.get("status", "?"), rec.get("basis", "")))
        lines.append("")
        lines.append("_Bands marked pending wait for measurements from the owner's "
                     "eFootball 27 / FC 25 clips (#760 D). Rows with status 'target' are the "
                     "owning issue's own done-when thresholds (#745, #746) and the same numbers "
                     "are enforced as must rules above; the clip-derived shape/flow bands stay "
                     "information only._")

    # ---- must rules (judged on the FC 25 run)
    lines += ["", "### Must rules", "", "| | rule | | base | this change | |", "|---|---|---|---|---|---|"]
    for key, rule in T.get("must", {}).items():
        h = get(hm, key) if "." not in key else get(hg, key)
        if h is None and hc:
            h = get(hc, key)     # carrier scenario rows (e.g. carrier.loose_ball.players_chasing, #745)
        b = (get(bm, key) if "." not in key else get(bg, key)) if bg else None
        if b is None and bc:
            b = get(bc, key)
        ok = True
        if h is None:
            continue
        if "min" in rule and h < rule["min"]:
            ok = False
        if "max" in rule and h > rule["max"]:
            ok = False
        if "max_increase" in rule and b is not None and h > b + rule["max_increase"]:
            ok = False
        if not ok:
            fails.append(rule["label"])
            gate_annotate.error("benchmarks", rule["label"], h, b, ", ".join(
                "%s %s" % (k, rule[k]) for k in ("min", "max", "max_increase") if k in rule))
        lines.append("| %s | %s | | %s | %s | must |" % ("✅" if ok else "❌", rule["label"],
                                                         "n/a" if b is None else round(b, 3), round(h, 3)))
        rows.append(dict(kind="must", key=key, base=b, head=h, ok=ok))

    lines[0] = lines[0] % ("no regressions" if not fails else "%d regression(s): %s" % (len(fails), ", ".join(fails)))
    lines += ["", "🟡 = not yet at its target, but no worse than the base. ❌ = worse than the base."]
    text = "\n".join(lines) + "\n"
    print(text)
    if a.summary:
        with open(a.summary, "a") as f:
            f.write(text)
    if a.out:
        json.dump(dict(passed=not fails, fails=fails, rows=rows), open(a.out, "w"), indent=1)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
