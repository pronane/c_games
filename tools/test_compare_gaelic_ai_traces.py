#!/usr/bin/env python3
import csv
import tempfile
import unittest
from pathlib import Path
from compare_gaelic_ai_traces import FIELDS, SNAPSHOT_FIELDS, SNAPSHOT_KEYS, compare, load, load_snapshots


class TraceTests(unittest.TestCase):
    def test_first_difference_per_seed(self):
        left = [{'mode': 'hybrid', 'seed': '1', 'tick': str(i), 'hash': 'a'} for i in range(1, 4)]
        right = [dict(row) for row in left]
        right[1]['hash'] = 'b'
        right[2]['hash'] = 'c'
        self.assertEqual(compare(left, right)[('hybrid', '1')][0]['tick'], '2')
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

    def test_rejects_incomplete_file(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'partial.csv'
            with path.open('w', newline='', encoding='utf-8') as out:
                csv.writer(out).writerow(FIELDS)
            with self.assertRaisesRegex(ValueError, 'incomplete'):
                load(path)


if __name__ == '__main__':
    unittest.main()
