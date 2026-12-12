#!/usr/bin/env python3
import math
import unittest
from compare_contract_probes import compare


class CompareProbes(unittest.TestCase):
    def test_numeric_tolerance_and_nested_values(self):
        compare({'x': [0, 1.5], 'flag': False}, {'x': [0.0, 1.500001], 'flag': False})

    def test_differences_are_rejected(self):
        for left, right in [({'a': 1}, {'b': 1}), ([1], [1, 2]),
                            (1.0, 1.001), (math.nan, math.nan),
                            (True, 1), ('x', 'y')]:
            with self.subTest(left=left, right=right):
                with self.assertRaises(ValueError):
                    compare(left, right)

    def test_error_names_field(self):
        with self.assertRaisesRegex(ValueError, r'\$\.pose\[1\]'):
            compare({'pose': [0, 2]}, {'pose': [0, 4]})

if __name__ == '__main__':
    unittest.main()
