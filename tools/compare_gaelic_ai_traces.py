#!/usr/bin/env python3
"""Compare #989 cross-runner traces; hash mismatch is diagnostic, not a gate."""
import csv
import sys
from pathlib import Path

FIELDS = ('mode', 'seed', 'tick', 'hash', 'ball_team', 'ball_player',
          'ball_x', 'ball_z', 'ball_height', 'rng', 'event', 'players')


def load(path):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != list(FIELDS):
            raise ValueError(f'{path}: incorrect trace columns')
        rows = list(reader)
    expected = [(mode, str(3822 + match * 7919), str(tick))
                for mode in ('rule', 'learned', 'hybrid')
                for match in range(4) for tick in range(1, 3601)]
    keys = [(r['mode'], r['seed'], r['tick']) for r in rows]
    if keys != expected:
        raise ValueError(f'{path}: incomplete, reordered, or duplicate trace rows')
    if any(len(r['players']) != 240 or any(c not in '0123456789abcdef' for c in r['players']) for r in rows):
        raise ValueError(f'{path}: invalid player fingerprints')
    return rows


def compare(reference, candidate):
    if len(reference) != len(candidate):
        raise ValueError('trace lengths differ')
    first = {}
    for left, right in zip(reference, candidate):
        key = (left['mode'], left['seed'])
        if (left['mode'], left['seed'], left['tick']) != (right['mode'], right['seed'], right['tick']):
            raise ValueError('trace keys differ')
        if left['hash'] != right['hash'] and key not in first:
            first[key] = (left, right)
    return first


def main():
    if len(sys.argv) != 3:
        raise SystemExit('usage: compare_gaelic_ai_traces.py baseline.csv candidate.csv')
    try:
        first = compare(load(sys.argv[1]), load(sys.argv[2]))
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    for mode in ('rule', 'learned', 'hybrid'):
        results = []
        for match in range(4):
            seed = str(3822 + match * 7919)
            pair = first.get((mode, seed))
            if pair is None:
                results.append(f'seed {seed}: no hash mismatch in 3600 ticks')
            else:
                a, b = pair
                fields = ', '.join(f'{k}={a[k]}/{b[k]}' for k in FIELDS[3:-1])
                players = [f'{i // 15}:{i % 15}' for i in range(30)
                           if a['players'][8*i:8*i+8] != b['players'][8*i:8*i+8]]
                results.append(f'seed {seed}: tick {a["tick"]}, differing player fingerprints {players}; baseline/candidate {fields}')
        print(f'::notice title=AI trace {mode}::' + ' | '.join(results))
    print('Diagnostic comparison only: a hash omits state and can collide; no quality or approval claim.')


if __name__ == '__main__':
    main()
