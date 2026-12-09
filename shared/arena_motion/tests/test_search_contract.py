#!/usr/bin/env python3
"""Compare C search against an independent Python implementation of the C metric.

This checks a reproducible finite input set, not general floating-point
reproducibility or the distinct TypeScript motion-database policy.
"""
import ctypes as C
import json
import math
from pathlib import Path
import random
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'bindings/python'))
from arena_motion import Engine, build_library, DIMENSIONS

V = json.loads((ROOT / 'contracts/parity_vectors.json').read_text())
CONTRACT = V['c_search_contract']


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


def reference_search(rows, categories, query, scales, weights, category=-1):
    costs = []
    for i, row in enumerate(rows):
        if category != -1 and categories[i] != category:
            continue
        cost = sum(weights[j] * ((query[j] - row[j]) / scales[j]) ** 2
                   for j in range(DIMENSIONS))
        costs.append((cost, i))
    return min(costs)[1] if costs else -1


class SearchContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.engine = Engine(build_library(Path(cls.tmp.name) / 'core.so'))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_seeded_metric_and_hard_filter(self):
        # Mix dimensions below and above the documented scale floor, and vary
        # category independently. Avoid changing Python's ambient RNG state.
        rng = random.Random(777)
        rows = [[f32(rng.uniform(-1, 1) * (0.005 if j % 3 == 0 else (j + 1)))
                 for j in range(DIMENSIONS)] for _ in range(16)]
        categories = [i % 3 for i in range(len(rows))]
        db = self.engine.database()
        for i, row in enumerate(rows):
            db.add(row, clip=i, category=categories[i])
        db.finalize()
        scales = reference_scales(rows)
        weights = [f32(x) for x in V['feature_layout']['weights']]
        for j in range(DIMENSIONS):
            self.assertAlmostEqual(db._db.scale[j], scales[j], delta=1e-6, msg=f'scale {j}')
            self.assertAlmostEqual(db._db.weight[j], weights[j], delta=1e-6, msg=f'weight {j}')
        for _ in range(64):
            query = [f32(rng.uniform(-1, 1) * (0.005 if j % 3 == 0 else (j + 1)))
                     for j in range(DIMENSIONS)]
            for category in (-1, 0, 1, 2, 3):
                expected = reference_search(rows, categories, query, scales, weights, category)
                self.assertEqual(db.search(query, category=category), expected)

    def test_floors_ties_and_wildcard(self):
        db = self.engine.database()
        zero = [0.0] * DIMENSIONS
        db.add(zero, clip=3, category=0)
        db.add(zero, clip=4, category=0)
        db.finalize()
        self.assertAlmostEqual(db._db.scale[0], CONTRACT['floor_dimensions_0_to_3'], delta=1e-7)
        self.assertAlmostEqual(db._db.scale[4], CONTRACT['floor_dimensions_4_to_23'], delta=1e-7)
        self.assertEqual(db.search(zero), 0)  # identical costs: insertion order
        self.assertEqual(db.search(zero, clip=4), 1)
        self.assertEqual(db.search(zero, category=2), -1)


if __name__ == '__main__':
    unittest.main()
