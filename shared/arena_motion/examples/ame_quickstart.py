#!/usr/bin/env python3
"""#779 minimal AME example: drive the pure C99 engine from Python.

Covers the four reference steps every binding must show:

  1. load a database     - build the C core, populate rows, finalize
  2. build a query       - feature vector from a simulated player state
  3. select a pose entry - am_search over the finished database
  4. read contact timing - am_search_contact_deadline + am_action_time

Run from anywhere (needs a C99 `cc`):

    python3 shared/arena_motion/examples/ame_quickstart.py

Exits 0 and prints each step; exits 1 if any step misbehaves. The binding
lives in shared/arena_motion/bindings/python/arena_motion.py - see
shared/arena_motion/BINDING.md for the ownership and lifetime rules.
"""
from __future__ import annotations

import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve()
sys.path.insert(0, str(HERE.parents[1] / "bindings" / "python"))

from arena_motion import Engine, build_library  # noqa: E402


def main() -> int:
    with tempfile.TemporaryDirectory() as d:
        # 1. load a database (rows here stand in for an application corpus)
        engine = Engine(build_library(Path(d) / "libarena_motion.so"))
        db = engine.database()
        feet = [0.0] * 8
        for i in range(16):
            speed = 2.0 + 0.1 * i
            # half the corpus carries a real time-to-contact, half is
            # sentinel (1.5 = declared-missing, never deadline-viable)
            ttc = 0.5 + 0.05 * i if i % 2 == 0 else 1.5
            feature = engine.build_features(feet, 0.0, speed, 0.0,
                                            0.0, speed, 0.0, ttc)
            db.add(feature, clip=i % 4, category=1, time=0.05 * i)
        db.finalize()
        stats = db.stats()
        print("1. database: %d rows, schema v%d, ABI v%d"
              % (stats.count, stats.schema_version, stats.api_version))

        # 2. build a feature query from a simulated state
        query = engine.build_features(feet, 0.0, 2.8, 0.0, 0.0, 3.0, 0.1, 0.8)
        print("2. query: 24-dim feature built (vx=2.8, desired_vx=3.0)")

        # 3. select a pose entry
        entry = db.search(query)
        if entry < 0:
            print("FAIL search returned no entry")
            return 1
        print("3. search: entry %d selected" % entry)

        # 4. read contact timing (event-synced release selection)
        row, entry_s, contact_s, rate = db.select_contact(
            query, deadline_s=1.5, rate_min=0.5, rate_max=1.5)
        if row < 0:
            print("FAIL select_contact returned no match")
            return 1
        t = engine.action_time(0.1, 1.5, entry_s, contact_s, rate, 2.0)
        print("4. contact: row %d, entry %.3f s, contact %.3f s, rate %.3f, "
              "action_time %.3f s" % (row, entry_s, contact_s, rate, t))
    print("ame_quickstart: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
