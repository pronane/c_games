#!/usr/bin/env python3
"""Compare complete C contract-probe JSON on two platforms, with float tolerance.

This compares the probe's selected cases only; it does not prove general
cross-platform determinism, trace parity or animation-pose parity.
"""
import argparse
import json
import math
from pathlib import Path

EPSILON = 1e-5


def compare(a, b, path='$', epsilon=EPSILON):
    if type(a) is not type(b):
        # JSON may encode the same numeric value as an integer on one platform
        # and a float on another. Booleans are not numbers for this purpose.
        numeric = lambda x: type(x) in (int, float)
        if not (numeric(a) and numeric(b)):
            raise ValueError(f'{path}: types differ ({type(a).__name__} vs {type(b).__name__})')
    if isinstance(a, dict):
        if a.keys() != b.keys():
            raise ValueError(f'{path}: object keys differ')
        for key in sorted(a):
            compare(a[key], b[key], f'{path}.{key}', epsilon)
    elif isinstance(a, list):
        if len(a) != len(b):
            raise ValueError(f'{path}: array lengths differ')
        for i, (left, right) in enumerate(zip(a, b)):
            compare(left, right, f'{path}[{i}]', epsilon)
    elif type(a) in (int, float) and type(b) in (int, float):
        if not math.isfinite(a) or not math.isfinite(b) or abs(a - b) > epsilon:
            raise ValueError(f'{path}: {a!r} vs {b!r} (epsilon {epsilon:g})')
    elif a != b:
        raise ValueError(f'{path}: {a!r} vs {b!r}')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('linux', type=Path)
    p.add_argument('windows', type=Path)
    args = p.parse_args()
    a = json.loads(args.linux.read_text(encoding='utf-8'))
    b = json.loads(args.windows.read_text(encoding='utf-8'))
    if not isinstance(a, dict) or not isinstance(b, dict):
        raise ValueError('probe output must be a JSON object')
    compare(a, b)
    print(f'C probe outputs agree within {EPSILON:g} for all recorded fields')


if __name__ == '__main__':
    main()
