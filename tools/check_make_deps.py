#!/usr/bin/env python3
"""#969 regression check: shared AI header changes must schedule rebuilds.

The incident: `build/sim/ai_adapter.o` was not rebuilt after
`shared/sports_core/ai_intent.h` changed the size of `AiIntentConfig`,
producing a different ai_match_ab report from a stale object. Per-object
rules were patched, but `game.o` and the one-shot `main.c` binary rule
tracked only `SIM_HDRS`, which lacked the shared AI headers.

This check uses `make -n -W HEADER` (assume HEADER is new — no timestamps
are touched) and asserts that the dependent COMPILE lines (matched by their
`-o <object>` output target, so archive/link listings do not count) are
scheduled in both sports.

Run: python3 tools/check_make_deps.py
"""
from __future__ import annotations

import os
import subprocess
import sys

AI_HDRS = [
    "../shared/sports_core/ai_intent.h",
    "../shared/sports_core/ai_intent_ml.h",
    "../shared/sports_core/ai_acceptance.h",
]

SPORTS = {
    "Gaelic_Football_3d": {
        "adapter": "build/sim/ai_adapter.o",
        "binary": "gaelic_football",
    },
    "Hurling_3d": {
        "adapter": "build/sim/ai_bridge.o",
        "binary": "hurling_3d",
    },
}

# Expected compile-line targets per touched header — the declared dependency
# contract after the #969 fix (SIM_HDRS covers game.o + the binary; per-object
# rules cover the adapter/intent/acceptance objects; ai_intent.c includes only
# ai_intent.h, so ai_intent.o is expected only for that header).
def expected_objects(adapter):
    return {
        "ai_intent.h": ["build/sim/game.o", adapter, "build/sim/ai_intent.o"],
        "ai_intent_ml.h": ["build/sim/game.o", adapter],
        "ai_acceptance.h": ["build/sim/game.o", "build/sim/ai_acceptance.o"],
    }


def dry_run(cwd, target, assume_new):
    r = subprocess.run(["make", "-n", "-W", assume_new, target],
                       cwd=cwd, capture_output=True, text=True)
    return (r.stdout or "") + (r.stderr or "")


def compiles_object(out, obj):
    """a compile line producing obj (recipe lines contain `-o <obj>`);"""
    return ("-o %s" % obj) in out or ("-o ./%s" % obj) in out


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    failures = []
    checks = 0
    for sport, spec in SPORTS.items():
        sd = os.path.join(root, sport)
        if not os.path.isdir(sd):
            failures.append("%s: missing" % sport)
            continue
        expect = expected_objects(spec["adapter"])
        for hdr in AI_HDRS:
            hp = os.path.join(sd, hdr)
            if not os.path.exists(hp):
                failures.append("%s: missing header %s" % (sport, hdr))
                continue
            out_sim = dry_run(sd, "sim-lib", hdr)
            out_bin = dry_run(sd, spec["binary"], hdr)
            for obj in expect[os.path.basename(hdr)]:
                checks += 1
                if not compiles_object(out_sim, obj):
                    failures.append("%s: assume-new %s does not schedule a compile of %s"
                                    % (sport, os.path.basename(hdr), obj))
            checks += 1
            if "src/main.c" not in out_bin:
                failures.append("%s: assume-new %s does not schedule src/main.c in `make -n %s`"
                                % (sport, os.path.basename(hdr), spec["binary"]))
    for f in failures:
        print("FAIL", f)
    if failures:
        print("check_make_deps: %d failed of %d checks" % (len(failures), checks))
        return 1
    print("check_make_deps: %d checks ALL PASS" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
