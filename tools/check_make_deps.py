#!/usr/bin/env python3
"""#969 regression check: shared AI header changes must schedule rebuilds.

The incident: `build/sim/ai_adapter.o` was not rebuilt after
`shared/sports_core/ai_intent.h` changed the size of `AiIntentConfig`,
producing a different ai_match_ab report from a stale object. Per-object
rules were patched, but `game.o` and the one-shot `main.c` binary rule
tracked only `$(SIM_HDRS)`, which lacked the shared AI headers.

This check touches each shared AI header (mtime only, restored after) and
asserts via `make -n` dry runs that every dependent artefact is scheduled
for rebuild in both sports.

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
        "sim-lib": ["build/sim/game.o", "build/sim/ai_adapter.o", "build/sim/ai_intent.o"],
        "binary": "gaelic_football",
        "binary_must_cite": ["src/main.c"],
    },
    "Hurling_3d": {
        "sim-lib": ["build/sim/game.o", "build/sim/ai_bridge.o", "build/sim/ai_intent.o"],
        "binary": "hurling_3d",
        "binary_must_cite": ["src/main.c"],
    },
}


def dry_run(cwd, target):
    r = subprocess.run(["make", "-n", target], cwd=cwd, capture_output=True, text=True)
    return (r.stdout or "") + (r.stderr or "")


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    failures = []
    checks = 0
    for sport, spec in SPORTS.items():
        sd = os.path.join(root, sport)
        if not os.path.isdir(sd):
            failures.append("%s: missing" % sport)
            continue
        for hdr in AI_HDRS:
            hp = os.path.join(sd, hdr)
            if not os.path.exists(hp):
                failures.append("%s: missing header %s" % (sport, hdr))
                continue
            st = os.stat(hp)
            try:
                # make the header newer than any object, without changing content
                import time
                now = time.time_ns()
                os.utime(hp, ns=(now, now))
                out_sim = dry_run(sd, "sim-lib")
                out_bin = dry_run(sd, spec["binary"])
                for obj in spec["sim-lib"]:
                    checks += 1
                    if obj not in out_sim:
                        failures.append("%s: touch %s does not schedule %s in `make -n sim-lib`"
                                        % (sport, os.path.basename(hdr), obj))
                for cite in spec["binary_must_cite"]:
                    checks += 1
                    if cite not in out_bin:
                        failures.append("%s: touch %s does not schedule %s in `make -n %s`"
                                        % (sport, os.path.basename(hdr), cite, spec["binary"]))
            finally:
                os.utime(hp, ns=(st.st_atime_ns, st.st_mtime_ns))
    for f in failures:
        print("FAIL", f)
    if failures:
        print("check_make_deps: %d failed of %d checks" % (len(failures), checks))
        return 1
    print("check_make_deps: %d checks ALL PASS" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
