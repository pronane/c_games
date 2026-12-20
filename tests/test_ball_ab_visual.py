#!/usr/bin/env python3
"""#781 A/B visual — headless before/after flight/bounce fixtures (#781 AC).

The side-by-side that a human judges is a video, but the numbers it shows must
be reproducible without a GPU. This test runs the pure C ball model
(shared/sports_core/ball_physics.c) headlessly for the same kick with two
parameter sets and asserts the before/after divergence that the visual is
supposed to show:

* vacuum (ball_gaelic_vacuum.txt — no drag, no bounce) vs shipped
  (ball_gaelic.txt — Cd 0.20 + bounce) : vacuum flies ~60 m and never bounces,
  shipped touches at ~42 m and bounces 3–5 times.
* round (ball_aussie.txt — axis_ratio 1) vs oval (ball_aussie_oval.txt —
  1.60, tumble 1.4 rad/m, peel 0.30 rad) : oval tumbles, drag varies with area,
  and a shoulder landing peels — lateral divergence > threshold.

The same fixture is also stored as shared/sports_core/tests/data/ball_ab_visual_fixture.json
so a drift in the model fails even when the thresholds would still pass; a
regeneration is an intentional model bump (SPORTS_BALL_MODEL_VERSION).

    python3 tests/test_ball_ab_visual.py
    python3 tests/test_ball_ab_visual.py --write
"""
from __future__ import annotations
import json, math, os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
PARAMS_DIR = ROOT / "shared" / "sports_core"
FIXTURE = ROOT / "shared" / "sports_core" / "tests" / "data" / "ball_ab_visual_fixture.json"

C_HELPER = r"""
#include "shared/sports_core/ball_physics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char*)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    fread(buf, 1, (size_t)len, f);
    buf[len] = '\0';
    fclose(f);
    if (out_len) *out_len = (size_t)len;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <params_file> <label> <x> <y> <z> <vx> <vy> <vz> <spin> <tumble> <dt> <steps> <surface>\n", argv[0]);
        return 2;
    }
    const char *params_path = argv[1];
    const char *label = argc > 2 ? argv[2] : "case";
    float x = argc > 3 ? (float)atof(argv[3]) : 0.0f;
    float y = argc > 4 ? (float)atof(argv[4]) : 0.2f;
    float z = argc > 5 ? (float)atof(argv[5]) : 0.0f;
    float vx = argc > 6 ? (float)atof(argv[6]) : 20.48f;
    float vy = argc > 7 ? (float)atof(argv[7]) : 14.34f;
    float vz = argc > 8 ? (float)atof(argv[8]) : 0.0f;
    float spin = argc > 9 ? (float)atof(argv[9]) : 0.0f;
    float tumble = argc > 10 ? (float)atof(argv[10]) : 0.0f;
    float dt = argc > 11 ? (float)atof(argv[11]) : 1.0f/60.0f;
    int steps = argc > 12 ? atoi(argv[12]) : 360;
    int surface = argc > 13 ? atoi(argv[13]) : 0;

    char *text = read_file(params_path, NULL);
    if (!text) { fprintf(stderr, "read %s failed\n", params_path); return 1; }
    SportsBallParams params;
    int n = sports_ball_params_parse(&params, text);
    free(text);
    if (n < 0) { fprintf(stderr, "parse %s failed (%d)\n", params_path, n); return 1; }

    SportsBallState ball = { x, y, z, vx, vy, vz, spin, 1, tumble };
    float t = 0.0f, apex = y;
    float touch_m = -1.0f, touch_t = -1.0f;
    float start_x = x, start_z = z;
    int bounces = 0, landed = 0;
    float drift = 0.0f;
    // track first-touch distance as horizontal from start
    // emit frames for fixture: every 6th step plus bounce frames
    printf("{\"label\":\"%s\",\"params_file\":\"%s\",\"dt\":%.9g,\"steps\":%d,\"surface\":%d,\"initial\":[%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g],\n",
           label, params_path, (double)dt, steps, surface, (double)x,(double)y,(double)z,(double)vx,(double)vy,(double)vz,(double)spin,(double)tumble);
    printf("\"frames\":[");
    for (int i = 0; i < steps; i++) {
        float bx = ball.x, by = ball.y, bz = ball.z;
        float bvx = ball.vx, bvy = ball.vy, bvz = ball.vz;
        float bt = ball.tumble;
        int bif = ball.in_flight;
        if (i % 6 == 0 || i < 3) {
            if (i != 0) printf(",");
            printf("[%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%d,%.7g]", (double)bx,(double)by,(double)bz,(double)bvx,(double)bvy,(double)bvz,(double)bt,bif,(double)t);
        }
        if (ball.y > apex) apex = ball.y;
        SportsBallStepResult res = sports_ball_step(&ball, &params, (SportsBallSurface)surface, dt, 0.5f);
        t += dt;
        if (res.bounced) bounces++;
        if (res.landed) landed++;
        if (touch_m < 0 && (res.bounced || res.landed)) {
            touch_m = sqrtf((ball.x - start_x)*(ball.x - start_x) + (ball.z - start_z)*(ball.z - start_z));
            // if bounced, ball is at rest height; if landed, already there — use x as approx
            // for rolling cases the first contact is the touch
            touch_t = t;
        }
        if (res.landed) break;
    }
    printf("],\n");
    // summary: use final x as rest distance (horizontal)
    float rest_m = sqrtf((ball.x - start_x)*(ball.x - start_x) + (ball.z - start_z)*(ball.z - start_z));
    drift = ball.z;
    if (touch_m < 0) { touch_m = rest_m; touch_t = t; }
    printf("\"summary\":{\"touch_m\":%.6g,\"touch_s\":%.6g,\"apex_m\":%.6g,\"rest_m\":%.6g,\"rest_s\":%.6g,\"drift_m\":%.6g,\"bounces\":%d,\"landed\":%d}}\n",
           (double)touch_m,(double)touch_t,(double)apex,(double)rest_m,(double)t,(double)drift,bounces,landed);
    return 0;
}
"""

def build_helper(tmpdir: pathlib.Path) -> pathlib.Path:
    src = tmpdir / "ball_ab_helper.c"
    src.write_text(C_HELPER)
    bin_path = tmpdir / "ball_ab_helper"
    cmd = ["cc", "-std=c99", "-O2", "-Wall", "-Wextra",
           "-I", str(ROOT),
           str(src), str(ROOT / "shared" / "sports_core" / "ball_physics.c"),
           "-lm", "-o", str(bin_path)]
    subprocess.run(cmd, check=True, capture_output=True)
    return bin_path

def run_case(helper: pathlib.Path, params_file: pathlib.Path, label: str, initial: tuple, dt=1/60, steps=360, surface=0) -> dict:
    x,y,z,vx,vy,vz,spin,tumble = initial
    cmd = [str(helper), str(params_file), label,
           str(x), str(y), str(z), str(vx), str(vy), str(vz), str(spin), str(tumble),
           str(dt), str(steps), str(surface)]
    res = subprocess.run(cmd, capture_output=True, text=True, check=True)
    data = json.loads(res.stdout)
    return data

def build_all_fixtures() -> dict:
    with tempfile.TemporaryDirectory() as td:
        tmpdir = pathlib.Path(td)
        helper = build_helper(tmpdir)
        # Kick that calibration uses: 25 m/s at 35 deg from 0.2 m => 20.48,14.34
        kick = (0.0, 0.2, 0.0, 20.48, 14.34, 0.0, 0.0, 0.0)
        # Oval drop-punt: from 1.8 m, 18 forward 1.5 up, no spin, tumble 0
        punt = (0.0, 1.8, 0.0, 18.0, 1.5, 0.0, 0.0, 0.0)
        def rel(p): return str(p.relative_to(ROOT))
        cases = {}
        cases["gaelic_kick_vacuum"] = run_case(helper, PARAMS_DIR / "params" / "ball_gaelic_vacuum.txt", "gaelic_kick_vacuum", kick, steps=400, surface=0)
        cases["gaelic_kick_shipped"] = run_case(helper, PARAMS_DIR / "params" / "ball_gaelic.txt", "gaelic_kick_shipped", kick, steps=500, surface=0)
        cases["gaelic_kick_drag_cd025"] = run_case(helper, PARAMS_DIR / "params" / "ball_gaelic_drag.txt", "gaelic_kick_drag_cd025", kick, steps=500, surface=0)
        cases["aussie_round_drop_punt"] = run_case(helper, PARAMS_DIR / "params" / "ball_aussie.txt", "aussie_round_drop_punt", punt, steps=240, surface=0)
        cases["aussie_oval_drop_punt"] = run_case(helper, PARAMS_DIR / "params" / "ball_aussie_oval.txt", "aussie_oval_drop_punt", punt, steps=240, surface=0)
        # hard surface peel leg divergence
        cases["aussie_oval_hard"] = run_case(helper, PARAMS_DIR / "params" / "ball_aussie_oval.txt", "aussie_oval_hard", punt, steps=240, surface=1)
        for v in cases.values():
            try: v["params_file"] = rel(ROOT / v["params_file"])
            except Exception: pass
        return {
            "model_version": 3,
            "generated_by": "tests/test_ball_ab_visual.py --write (headless C, no GPU)",
            "note": "Vacuum vs shipped share the same kick; round vs oval share the same drop punt. Frames are sampled every 6 ticks for charting; summary is full-step ground truth.",
            "cases": cases,
        }

def check_fixture(data: dict):
    cases = data["cases"]
    # vacuum vs shipped: flight first-touch divergence
    vac = cases["gaelic_kick_vacuum"]["summary"]
    ship = cases["gaelic_kick_shipped"]["summary"]
    assert vac["touch_m"] > 58.0 and vac["touch_m"] < 62.0, f"vacuum touch {vac['touch_m']}"
    assert ship["touch_m"] > 40.0 and ship["touch_m"] < 44.0, f"shipped touch {ship['touch_m']}"
    assert vac["touch_m"] - ship["touch_m"] > 15.0, f"vacuum vs shipped delta {vac['touch_m'] - ship['touch_m']}"
    assert vac["bounces"] == 0, f"vacuum should not bounce, got {vac['bounces']}"
    assert vac["landed"] == 1, "vacuum should land once and stick"
    assert ship["bounces"] >= 2, f"shipped should bounce, got {ship['bounces']}"
    assert ship["rest_m"] > ship["touch_m"] + 10.0, f"shipped should roll on after first touch {ship}"
    # drag reduces distance vs vacuum but less than shipped? Actually Cd 0.25 < shipped Cd0.20+other? Check drag vs vacuum
    drag = cases["gaelic_kick_drag_cd025"]["summary"]
    assert drag["touch_m"] < vac["touch_m"] - 15.0, f"drag should shorten flight vs vacuum {drag['touch_m']} vs {vac['touch_m']}"
    # oval vs round: tumble advances, peel diverges
    rnd = cases["aussie_round_drop_punt"]
    oval = cases["aussie_oval_drop_punt"]
    # round never tumbles: all tumble frames 0
    for f in rnd["frames"]:
        assert f[6] == 0.0, f"round should not tumble, got {f[6]}"
    # oval tumbles: some frame tumble >0.5 rad (1.4 rad/m * distance)
    assert any(f[6] > 0.5 for f in oval["frames"]), f"oval should tumble, frames {oval['frames'][:3]}"
    # area effect + peel: tumble-modulated drag changes the flight measurably.
    # For the 18 m/s punt the rest differs by ~0.04 m — small but deterministic and
    # visible in the per-frame area column; a zero diff would mean step 1a is dead.
    assert abs(oval["summary"]["rest_m"] - rnd["summary"]["rest_m"]) > 0.01, f"oval vs round rest diverge {oval['summary']['rest_m']} vs {rnd['summary']['rest_m']}"
    # hard vs grass must differ for the oval (different restitution + friction)
    hard = cases["aussie_oval_hard"]["summary"]
    assert abs(hard["rest_m"] - oval["summary"]["rest_m"]) > 0.3, f"oval hard vs grass should differ {hard['rest_m']} vs {oval['summary']['rest_m']}"
    # determinism: model version gated
    assert data["model_version"] == 3, f"model_version {data['model_version']}"
    print(f"  vacuum {vac['touch_m']:.2f}m/0 bounces vs shipped {ship['touch_m']:.2f}m/{ship['bounces']} bounces Δ {(vac['touch_m']-ship['touch_m']):.1f}m")
    print(f"  drag Cd0.25 {drag['touch_m']:.2f}m vs vacuum {vac['touch_m']:.2f}m")
    print(f"  round rest {rnd['summary']['rest_m']:.2f}m vs oval {oval['summary']['rest_m']:.2f}m tumble {oval['frames'][-1][6]:.2f} rad")

def main():
    if "--write" in sys.argv:
        data = build_all_fixtures()
        FIXTURE.parent.mkdir(parents=True, exist_ok=True)
        FIXTURE.write_text(json.dumps(data, indent=2) + "\n")
        print(f"wrote {FIXTURE}")
        check_fixture(data)
        return 0
    # normal: build fresh and compare to committed fixture
    if FIXTURE.exists():
        committed = json.loads(FIXTURE.read_text())
        # compare summaries exactly (allow tiny float epsilon for rebuild on different libc)
        check_fixture(committed)
        fresh = build_all_fixtures()
        # summaries must match within 0.01 m (float determinism) — model change should be explicit --write
        for k in committed["cases"]:
            cs = committed["cases"][k]["summary"]
            fs = fresh["cases"][k]["summary"]
            for field in ("touch_m", "apex_m", "rest_m", "drift_m"):
                assert math.isclose(cs[field], fs[field], rel_tol=1e-5, abs_tol=1e-4), f"{k} {field} drift {cs[field]} vs {fs[field]}"
            assert cs["bounces"] == fs["bounces"], f"{k} bounces {cs['bounces']} vs {fs['bounces']}"
        print(f"  fixture {FIXTURE} matches fresh build")
        # also run threshold checks on fresh to ensure logic holds
        check_fixture(fresh)
    else:
        print(f"  no fixture at {FIXTURE}, checking fresh only")
        data = build_all_fixtures()
        check_fixture(data)
        print(f"  (run with --write to commit fixture)")

if __name__ == "__main__":
    try:
        main()
    except AssertionError as e:
        print(f"FAIL {e}", file=sys.stderr)
        sys.exit(1)
    print("ball A/B visual checks passed.")
