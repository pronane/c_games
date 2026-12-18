#!/usr/bin/env python3
"""Run the language-neutral fixtures through the actual C library via ctypes."""
import ctypes as C
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'bindings/python'))
import arena_motion as am  # noqa: E402

V = json.loads((ROOT / 'contracts/parity_vectors.json').read_text())
EPS = 2e-6


class PythonParity(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        p = Path(cls.temp.name)
        cls.engine = am.Engine(am.build_library(p / 'libarena_motion.so'))
        subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT),
                        str(ROOT / 'tests/contract_probe.c'), str(ROOT / 'arena_motion.c'),
                        '-lm', '-o', str(p / 'probe')], check=True)
        cls.probe = json.loads(subprocess.check_output([str(p / 'probe')], text=True))

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def assert_close_list(self, a, b):
        self.assertEqual(len(a), len(b))
        for x, y in zip(a, b):
            self.assertAlmostEqual(x, y, delta=EPS)

    def test_versions_and_weights(self):
        db = self.engine.database()
        st = db.stats()
        self.assertEqual((st.api_version, st.schema_version),
                         (V['versions']['c_api_version'], V['versions']['c_feature_schema_version']))
        self.assertEqual((st.count, st.ready), (0, 0))
        self.assert_close_list(db._db.weight, V['feature_layout']['weights'])
        self.assertEqual(st.memory_bytes, C.sizeof(am._Database))

    def test_features_against_fixtures_and_native_probe(self):
        probe_keys = ['features', 'clamped_features', 'zero_ttc_features']
        for case, key in zip(V['query_cases'], probe_keys):
            with self.subTest(case=case['id']):
                result = self.engine.build_features(*(case[k] for k in
                    ('foot', 'vx', 'vz', 'yaw_rate', 'desired_vx', 'desired_vz',
                     'desired_yaw_rate', 'time_to_contact')))
                self.assert_close_list(result, case['expected'])
                self.assert_close_list(result, self.probe[key])
        with self.assertRaises(ValueError):
            self.engine.build_features([0]*8, 0, 0, 0, 0, 0, 0,
                                       V['negative_ttc_divergence']['time_to_contact'])

    def test_database_search_and_errors(self):
        v = V['search_case']
        db = self.engine.database()
        zero = [0.0] * am.DIMENSIONS
        self.assertEqual(db.search(zero), -1)
        db.add(zero, time=v['row0_time_s'])
        row = zero.copy(); row[9] = v['row1_dim9']; db.add(row, clip=1, time=v['row1_time_s'])
        db.finalize()
        q = zero.copy(); q[9] = v['query_dim9']
        found = db.search(q, category=0)
        self.assertEqual(found, v['expected_match_index'])
        self.assertEqual(found, self.probe['match'])
        selected = db._db.rows[found]
        self.assertEqual(selected.clip, v['expected_clip_id'])
        self.assertEqual(selected.clip, self.probe['selected_clip'])
        self.assertAlmostEqual(selected.time, v['expected_entry_time_s'], delta=EPS)
        self.assertAlmostEqual(selected.time, self.probe['selected_entry'], delta=EPS)
        clip_time = self.engine.action_time(v['playback_elapsed_s'], v['playback_deadline_s'],
                                           selected.time, v['playback_contact_s'],
                                           v['playback_rate_after'], v['playback_clip_end_s'])
        self.assertAlmostEqual(clip_time, v['expected_clip_time_s'], delta=EPS)
        self.assertAlmostEqual(clip_time, self.probe['selected_clip_time'], delta=EPS)
        self.assertEqual(db.search(q, category=1), v['c_miss_sentinel'])
        self.assertEqual((db.stats().count, db.stats().ready), (2, 1))
        with self.assertRaises(ValueError): db.add([0.0])
        with self.assertRaises(ValueError): db.add([float('nan')] * am.DIMENSIONS)
        db.add(zero, clip=2)
        self.assertEqual(db.search(q), -1)  # add invalidates finalization

    def test_contact_deadline_selection(self):
        v = V['contact_deadline_case']
        db = self.engine.database()
        zero = [0.0] * am.DIMENSIONS
        row0 = zero.copy(); row0[23] = v['row0_ttc_s']
        db.add(row0, time=v['row0_time_s'])
        row1 = zero.copy(); row1[9] = v['row1_dim9']; row1[23] = v['row1_ttc_s']
        db.add(row1, clip=1, time=v['row1_time_s'])
        db.finalize()
        q = zero.copy(); q[9] = v['query_dim9']; q[23] = v['query_ttc_s']
        best = db.select_contact(q, v['both_viable_deadline_s'], v['rate_min'], v['rate_max'])
        self.assertEqual(best[0], v['both_viable_expected_row'])
        self.assertEqual(best[0], self.probe['contact_deadline']['best'])
        self.assertAlmostEqual(best[1], v['both_viable_expected_entry_s'], delta=EPS)
        self.assertAlmostEqual(best[2], v['both_viable_expected_contact_s'], delta=EPS)
        self.assertAlmostEqual(best[3], v['both_viable_expected_rate'], delta=EPS)
        for key, got in (('best_entry', best[1]), ('best_contact', best[2]),
                         ('best_rate', best[3])):
            self.assertAlmostEqual(got, self.probe['contact_deadline'][key], delta=EPS)
        filtered = db.select_contact(q, v['filtered_deadline_s'], v['rate_min'], v['rate_max'])
        self.assertEqual(filtered[0], v['filtered_expected_row'])
        self.assertEqual(filtered[0], self.probe['contact_deadline']['filtered'])
        self.assertAlmostEqual(filtered[1], v['filtered_expected_entry_s'], delta=EPS)
        self.assertAlmostEqual(filtered[2], v['filtered_expected_contact_s'], delta=EPS)
        self.assertAlmostEqual(filtered[3], v['filtered_expected_rate'], delta=EPS)
        for key, got in (('filtered_entry', filtered[1]), ('filtered_contact', filtered[2]),
                         ('filtered_rate', filtered[3])):
            self.assertAlmostEqual(got, self.probe['contact_deadline'][key], delta=EPS)
        miss = db.select_contact(q, v['no_viable_deadline_s'], v['rate_min'], v['rate_max'])
        self.assertEqual(miss[0], v['no_viable_expected_row'])
        self.assertEqual(miss[0], self.probe['contact_deadline']['miss'])
        self.assertEqual((miss[1], miss[2], miss[3]), (0.0, 0.0, 0.0))
        with self.assertRaises(ValueError):
            db.select_contact(q, 0.0, v['rate_min'], v['rate_max'])
        with self.assertRaises(ValueError):
            db.select_contact(q, v['both_viable_deadline_s'], v['rate_max'], v['rate_min'])
        with self.assertRaises(ValueError):
            db.select_contact([0.0], 0.5, 0.5, 1.8)

    def test_timing_and_smoothing(self):
        for name, case in V['action_time_cases'].items():
            args = [case[k] for k in ('elapsed','deadline','entry','contact','rate_after','clip_end')]
            if name == 'valid':
                result = self.engine.action_time(*args)
                self.assertAlmostEqual(result, case['expected_clip_time'], delta=EPS)
                self.assertAlmostEqual(result, self.probe['contact'], delta=EPS)
            else:
                with self.assertRaises(ValueError): self.engine.action_time(*args)
        for case in V['smooth_cases'].values():
            result = self.engine.lib.am_smooth(*(case[k] for k in ('current','target','dt','response')))
            self.assertAlmostEqual(result, case['expected'], delta=EPS)


if __name__ == '__main__':
    unittest.main()
