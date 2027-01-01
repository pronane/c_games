#!/usr/bin/env python3
"""Compare C contact-deadline selection against an independent Python
implementation of the #692 contract.

This checks a reproducible finite input set (seeded), not general
floating-point reproducibility. The reference re-implements the documented
semantics: the am_search metric (weights * ((q - row) / scale)^2 accumulated
in double, left to right), viability = 0 <= time-to-contact < AM_NO_CONTACT
with rate_min <= ttc / deadline_s <= rate_max, hard filters, and ties
resolved in insertion order.
"""
import ctypes as C
import json
import math
import random
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'bindings/python'))
from arena_motion import Engine, build_library, DIMENSIONS  # noqa: E402

V = json.loads((ROOT / 'contracts/parity_vectors.json').read_text())
CONTRACT = V['c_search_contract']
NO_CONTACT = 1.5  # pinned by probe key "no_contact" and AM_NO_CONTACT


def f32(x):
    return C.c_float(x).value


def reference_scales(rows):
    result = []
    for j in range(DIMENSIONS):
        values = [row[j] for row in rows]
        mean = sum(values) / len(values)
        variance = sum((x - mean) ** 2 for x in values) / len(values)
        floor = (CONTRACT['floor_dimensions_0_to_3'] if j < 4 else
                 CONTRACT['floor_dimensions_4_to_23'])
        result.append(f32(max(math.sqrt(variance), floor)))
    return result


def reference_select(rows, times, categories, query, scales, weights,
                     deadline, rate_min, rate_max, category=-1):
    best, best_cost = -1, None
    for i, row in enumerate(rows):
        if category != -1 and categories[i] != category:
            continue
        ttc = row[23]
        if not (ttc >= 0.0) or ttc >= NO_CONTACT:
            continue
        rate = ttc / deadline
        if rate < rate_min or rate > rate_max:
            continue
        cost = 0.0
        for j in range(DIMENSIONS):
            d = (query[j] - row[j]) / scales[j]
            cost += weights[j] * d * d
        if best_cost is None or cost < best_cost:
            best, best_cost = i, cost
    return best


class ContactDeadlineContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.engine = Engine(build_library(Path(cls.tmp.name) / 'core.so'))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def _build(self, rows, times, categories):
        db = self.engine.database()
        for row, time, category in zip(rows, times, categories):
            db.add(row, time=time, category=category)
        db.finalize()
        return db

    def test_seeded_selection_matches_reference(self):
        rng = random.Random(692)
        n = 24
        rows, times, categories = [], [], []
        for i in range(n):
            rows.append([f32(rng.uniform(-1, 1) * (0.005 if j % 3 == 0 else (j + 1)))
                         for j in range(DIMENSIONS)])
            # exercise declared contacts, missing-contact sentinels and odd rows
            rows[-1][23] = f32(rng.choice([0.0, 0.1, 0.3, 0.45, 0.8, 1.2, 1.5, -0.2]))
            times.append(f32(rng.uniform(0.0, 2.0)))
            categories.append(i % 3)
        db = self._build(rows, times, categories)
        scales = reference_scales(rows)
        weights = [f32(x) for x in V['feature_layout']['weights']]
        for j in range(DIMENSIONS):
            self.assertAlmostEqual(db._db.scale[j], scales[j], delta=1e-6, msg=f'scale {j}')
        for _ in range(64):
            query = [f32(rng.uniform(-1, 1) * (0.005 if j % 3 == 0 else (j + 1)))
                     for j in range(DIMENSIONS)]
            deadline = f32(rng.uniform(0.05, 2.0))
            rate_min, rate_max = 0.5, 1.8
            for category in (-1, 0, 1, 2):
                expected = reference_select(rows, times, categories, query, scales, weights,
                                            deadline, rate_min, rate_max, category)
                got = db.select_contact(query, deadline, rate_min, rate_max, category=category)
                self.assertEqual(got[0], expected, msg=f'deadline {deadline} cat {category}')
                if expected >= 0:
                    self.assertAlmostEqual(got[1], times[expected], delta=1e-6)
                    self.assertAlmostEqual(got[2], f32(times[expected] + rows[expected][23]),
                                           delta=1e-5)
                    self.assertAlmostEqual(got[3], f32(rows[expected][23] / deadline),
                                           delta=1e-5)
                else:
                    self.assertEqual(got[1:], (0.0, 0.0, 0.0))

    def test_sentinel_rows_are_never_viable(self):
        rows = [[0.0] * DIMENSIONS, [0.0] * DIMENSIONS]
        rows[0][9], rows[0][23] = 3.0, 0.45
        rows[1][9], rows[1][23] = 3.0, NO_CONTACT
        db = self._build(rows, [0.5, 0.5], [0, 0])
        query = [0.0] * DIMENSIONS
        query[9], query[23] = 3.0, NO_CONTACT
        # the sentinel row would win on cost and its would-be rate (1.5 / 0.875)
        # is inside the bounds; the contract still excludes it
        got = db.select_contact(query, 0.875, 0.5, 1.8)
        self.assertEqual(got[0], 0)
        # with the viable row out of rate bounds, the result is a clean miss
        got = db.select_contact(query, 3.0, 0.5, 1.8)
        self.assertEqual(got[0], -1)
        self.assertEqual(got[1:], (0.0, 0.0, 0.0))

    def test_invalid_inputs_raise(self):
        db = self._build([[0.0] * DIMENSIONS], [0.0], [0])
        query = [0.0] * DIMENSIONS
        with self.assertRaises(ValueError):
            db.select_contact(query, 0.0, 0.5, 1.8)
        with self.assertRaises(ValueError):
            db.select_contact(query, -1.0, 0.5, 1.8)
        with self.assertRaises(ValueError):
            db.select_contact(query, float('nan'), 0.5, 1.8)
        with self.assertRaises(ValueError):
            db.select_contact(query, 0.5, 0.0, 1.8)
        with self.assertRaises(ValueError):
            db.select_contact(query, 0.5, 1.8, 0.5)
        with self.assertRaises(ValueError):
            db.select_contact([0.0], 0.5, 0.5, 1.8)

    def test_zero_trajectory_query_still_selects(self):
        # robust fallback: a missing/zero future trajectory must not break selection
        rows = [[0.0] * DIMENSIONS]
        rows[0][23] = 0.3
        db = self._build(rows, [0.125], [0])
        query = [0.0] * DIMENSIONS
        got = db.select_contact(query, 0.5, 0.5, 1.8)
        self.assertEqual(got[0], 0)
        self.assertAlmostEqual(got[3], 0.6, delta=1e-6)


if __name__ == '__main__':
    unittest.main()
