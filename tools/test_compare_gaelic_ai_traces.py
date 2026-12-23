#!/usr/bin/env python3
import csv
import tempfile
import unittest
from pathlib import Path
from compare_gaelic_ai_traces import (CHASER_FIELDS, CLEARANCE_FIELDS, FIELDS,
                                      HISTORY_FIELDS, SNAPSHOT_FIELDS, SNAPSHOT_KEYS,
                                      STATE_FIELDS, compare, compare_history, compare_logged_fields,
                                      compare_state, load, load_chasers, load_clearance,
                                      load_history, load_snapshots, load_state,
                                      require_same_moments)


class TraceTests(unittest.TestCase):
    def test_first_difference_per_seed(self):
        left = [dict.fromkeys(FIELDS, '0') for _ in range(3)]
        for i, row in enumerate(left, start=1):
            row.update(mode='hybrid', seed='1', tick=str(i), hash='a', players='0' * 240)
        right = [dict(row) for row in left]
        right[1]['hash'] = 'b'
        right[2]['hash'] = 'c'
        self.assertEqual(compare(left, right)[('hybrid', '1')][0]['tick'], '2')
        raw_only = [dict(row) for row in left]
        raw_only[0]['ball_x'] = '0x1p+0'
        self.assertEqual(compare(left, raw_only), {})
        self.assertEqual(compare_logged_fields(left, raw_only)[('hybrid', '1')][0]['tick'], '1')
        self.assertEqual(compare(left, left), {})
        right.pop()
        with self.assertRaises(ValueError):
            compare(left, right)

    def test_valid_file_and_rejects_duplicate(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'trace.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=FIELDS)
                writer.writeheader()
                for mode in ('rule', 'learned', 'hybrid'):
                    for match in range(4):
                        for tick in range(1, 3601):
                            row = dict.fromkeys(FIELDS, '0')
                            row.update(mode=mode, seed=str(3822 + match * 7919), tick=str(tick), players='0' * 240)
                            writer.writerow(row)
            self.assertEqual(len(load(path)), 43200)
            with path.open('a', newline='', encoding='utf-8') as out:
                csv.writer(out).writerow(['0'] * len(FIELDS))
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                load(path)

    def test_chaser_selection_validation_and_first_wins_exact_tie(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'chasers.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.writer(out)
                writer.writerow(CHASER_FIELDS)
                writer.writerow(['4', '0', '0', '0', '0', '0x1p+1', '-1', '0x1.e848p+19', '1'])
                writer.writerow(['9', '0', '0', '0', '0', '0x1p+1', '4', '0x1p+1', '0'])
            self.assertEqual(load_chasers(path)[1], 4)
            text = path.read_text().replace('0x1p+1,4,0x1p+1,0', '0x1p+1,4,0x1p+1,1')
            path.write_text(text)
            with self.assertRaisesRegex(ValueError, 'inconsistent'):
                load_chasers(path)

    def test_targeted_clearance_validation(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'clearance.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS)
                writer.writeheader()
                row = dict.fromkeys(CLEARANCE_FIELDS, '0')
                row.update(tick='1483', team='0', player='9', pushed='1', replay_matches_actual='1')
                writer.writerow(row)
            self.assertEqual(len(load_clearance(path)), 1)
            with path.open('a', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS)
                row = dict.fromkeys(CLEARANCE_FIELDS, '0')
                row.update(tick='900', team='0', player='2')
                writer.writerow(row)
            self.assertEqual(len(load_clearance(path)), 2)
            with path.open('a', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS)
                row = dict.fromkeys(CLEARANCE_FIELDS, '0')
                row.update(tick='1483', team='0', player='8')
                writer.writerow(row)
            with self.assertRaisesRegex(ValueError, 'unexpected'):
                load_clearance(path)
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS)
                writer.writeheader()
                row = dict.fromkeys(CLEARANCE_FIELDS, '0')
                row.update(tick='1483', team='0', player='9', pushed='1', replay_matches_actual='1')
                writer.writerow(row)
                writer.writerow(row)
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                load_clearance(path)
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS)
                writer.writeheader()
                row['distance'] = 'nan'
                writer.writerow(row)
            with self.assertRaisesRegex(ValueError, 'non-finite'):
                load_clearance(path)

    def test_targeted_moments_may_be_absent_from_both_runners_only(self):
        with tempfile.TemporaryDirectory() as temp:
            chasers, clearance = Path(temp) / 'chasers.csv', Path(temp) / 'clearance.csv'
            for path, fields in ((chasers, CHASER_FIELDS), (clearance, CLEARANCE_FIELDS)):
                with path.open('w', newline='', encoding='utf-8') as out:
                    csv.writer(out).writerow(fields)
            no_chasers, no_calls = load_chasers(chasers), load_clearance(clearance)
            require_same_moments((no_chasers, no_chasers), (no_calls, no_calls))
            row = dict.fromkeys(CLEARANCE_FIELDS, '0')
            row.update(tick='1483', team='0', player='9', pushed='1', replay_matches_actual='1')
            with self.assertRaisesRegex(ValueError, 'only one runner'):
                require_same_moments((no_chasers, no_chasers), (no_calls, [row]))
            with self.assertRaisesRegex(ValueError, 'only one runner'):
                require_same_moments((no_chasers, ([{'player': '4'}], 4)), (no_calls, no_calls))
            with clearance.open('a', newline='', encoding='utf-8') as out:
                row['replay_matches_actual'] = '0'
                csv.DictWriter(out, fieldnames=CLEARANCE_FIELDS).writerow(row)
            with self.assertRaisesRegex(ValueError, 'unreproduced'):
                load_clearance(clearance)

    def test_history_validation_finds_first_raw_state_difference(self):
        with tempfile.TemporaryDirectory() as temp:
            baseline_path = Path(temp) / 'baseline-history.csv'
            candidate_path = Path(temp) / 'candidate-history.csv'
            for path, changed in ((baseline_path, False), (candidate_path, True)):
                with path.open('w', newline='', encoding='utf-8') as out:
                    writer = csv.DictWriter(out, fieldnames=HISTORY_FIELDS)
                    writer.writeheader()
                    for tick in range(1, 1527):
                        for team in range(2):
                            for player in range(15):
                                row = dict.fromkeys(HISTORY_FIELDS, '0')
                                row.update(tick=str(tick), team=str(team), player=str(player))
                                if changed and tick == 4 and team == 1 and player == 14:
                                    row['facing_x'] = '0x1p+0'
                                if changed and tick == 7 and team == 0 and player == 9:
                                    row['x'] = '0x1p+0'
                                writer.writerow(row)
            baseline, candidate = load_history(baseline_path), load_history(candidate_path)
            first_by_player, earliest = compare_history(baseline, candidate)
            self.assertEqual(earliest[0]['tick'], '4')
            self.assertEqual((earliest[0]['team'], earliest[0]['player']), ('1', '14'))
            self.assertEqual(first_by_player[('0', '9')][0]['tick'], '7')
            self.assertEqual(first_by_player[('0', '9')][2], ['x'])
            self.assertNotIn(('0', '4'), first_by_player)
            with candidate_path.open('a', newline='', encoding='utf-8') as out:
                csv.writer(out).writerow(['0'] * len(HISTORY_FIELDS))
            with self.assertRaisesRegex(ValueError, 'incomplete, reordered, or duplicate'):
                load_history(candidate_path)

    def test_snapshot_validation(self):
        trace = [dict(zip(('mode', 'seed', 'tick'), key[:3]), hash='abcd') for key in SNAPSHOT_KEYS]
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'snapshots.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=SNAPSHOT_FIELDS)
                writer.writeheader()
                for key in SNAPSHOT_KEYS:
                    row = dict.fromkeys(SNAPSHOT_FIELDS, '0')
                    row.update(zip(SNAPSHOT_FIELDS[:5], key))
                    row['hash'] = 'abcd'
                    writer.writerow(row)
            self.assertEqual(len(load_snapshots(path, trace)), len(SNAPSHOT_KEYS))
            trace[0]['hash'] = 'wrong'
            with self.assertRaisesRegex(ValueError, 'does not match'):
                load_snapshots(path, trace)

    def test_semantic_state_validation_and_earliest_difference(self):
        self.assertEqual(len(STATE_FIELDS), len({field for field, _kind in STATE_FIELDS}))
        with tempfile.TemporaryDirectory() as temp:
            paths = [Path(temp) / 'baseline-state.csv', Path(temp) / 'candidate-state.csv']
            for path, changed in zip(paths, (False, True)):
                with path.open('w', newline='', encoding='utf-8') as out:
                    writer = csv.DictWriter(out, fieldnames=('tick', 'field', 'kind', 'value'))
                    writer.writeheader()
                    for tick in range(1, 3):
                        for field, kind in STATE_FIELDS:
                            value = {'f': '0x0p+0', 'i': '0', 'u': '0', 's': 'reason, with "quote"'}[kind]
                            if changed and tick == 1 and field == 'ball.velocity_x':
                                value = '0x1p-20'
                            writer.writerow({'tick': tick, 'field': field, 'kind': kind, 'value': value})
            baseline, candidate = (load_state(path, max_tick=2) for path in paths)
            difference = compare_state(baseline, candidate)
            self.assertEqual((difference[0]['tick'], difference[0]['field']), ('1', 'ball.velocity_x'))
            self.assertEqual((difference[0]['value'], difference[1]['value']), ('0x0p+0', '0x1p-20'))

            with paths[1].open(newline='', encoding='utf-8') as source:
                rows = list(csv.DictReader(source))
            rows[0], rows[1] = rows[1], rows[0]
            with paths[1].open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=('tick', 'field', 'kind', 'value'))
                writer.writeheader()
                writer.writerows(rows)
            with self.assertRaisesRegex(ValueError, 'incomplete, reordered, or duplicate'):
                load_state(paths[1], max_tick=2)

            with paths[1].open('w', newline='', encoding='utf-8') as out:
                writer = csv.DictWriter(out, fieldnames=('tick', 'field', 'kind', 'value'))
                writer.writeheader()
                for field, kind in STATE_FIELDS:
                    value = 'nan' if field == 'ball.velocity_x' else {'f': '0x0p+0', 'i': '0', 'u': '0', 's': '<null>'}[kind]
                    writer.writerow({'tick': 1, 'field': field, 'kind': kind, 'value': value})
            with self.assertRaisesRegex(ValueError, 'invalid f state value'):
                load_state(paths[1], max_tick=1)

    def test_rejects_incomplete_file(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'partial.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                csv.writer(out).writerow(FIELDS)
            with self.assertRaisesRegex(ValueError, 'incomplete'):
                load(path)


if __name__ == '__main__':
    unittest.main()
