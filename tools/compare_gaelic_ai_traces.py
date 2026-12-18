#!/usr/bin/env python3
"""Compare #989 cross-runner traces; hash mismatch is diagnostic, not a gate."""
import csv
import sys
from pathlib import Path

FIELDS = ('mode', 'seed', 'tick', 'hash', 'ball_team', 'ball_player',
          'ball_x', 'ball_z', 'ball_height', 'rng', 'event', 'players')
SNAPSHOT_FIELDS = ('mode', 'seed', 'tick', 'team', 'player', 'hash', 'x', 'z',
                   'facing_x', 'facing_z', 'stamina', 'action', 'action_time', 'off',
                   'movement', 'stumble_time', 'ai_intent', 'carrier_x', 'carrier_z', 'carrier_dist2')
SNAPSHOT_KEYS = (
    ('rule', '11741', '979', '1', '10'),
    ('learned', '3822', '2431', '1', '13'), ('learned', '19660', '807', '0', '2'),
    ('learned', '27579', '2596', '0', '7'), ('hybrid', '3822', '3248', '0', '0'),
    ('hybrid', '27579', '1525', '0', '4'), ('hybrid', '27579', '1525', '0', '9'),
    ('hybrid', '27579', '1526', '0', '4'), ('hybrid', '27579', '1526', '0', '9'),
)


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


def load_snapshots(path, trace):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != list(SNAPSHOT_FIELDS):
            raise ValueError(f'{path}: incorrect snapshot columns')
        rows = list(reader)
    keys = [tuple(r[k] for k in SNAPSHOT_FIELDS[:5]) for r in rows]
    if keys != list(SNAPSHOT_KEYS):
        raise ValueError(f'{path}: incomplete or reordered targeted snapshots')
    hashes = {(r['mode'], r['seed'], r['tick']): r['hash'] for r in trace}
    if any(r['hash'] != hashes[(r['mode'], r['seed'], r['tick'])] for r in rows):
        raise ValueError(f'{path}: snapshot does not match its trace')
    return rows


def main():
    if len(sys.argv) not in (3, 5):
        raise SystemExit('usage: compare_gaelic_ai_traces.py baseline.csv candidate.csv [baseline-snapshots.csv candidate-snapshots.csv]')
    try:
        baseline, candidate = load(sys.argv[1]), load(sys.argv[2])
        first = compare(baseline, candidate)
        snapshot_pairs = (zip(load_snapshots(sys.argv[3], baseline), load_snapshots(sys.argv[4], candidate))
                          if len(sys.argv) == 5 else ())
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
    by_mode = {mode: [] for mode in ('rule', 'learned', 'hybrid')}
    for a, b in snapshot_pairs:
        differing = [f'{field}={a[field]}/{b[field]}' for field in SNAPSHOT_FIELDS[6:] if a[field] != b[field]]
        label = f"seed {a['seed']} tick {a['tick']} player {a['team']}:{a['player']}"
        distances = f"carrier_dist2={a['carrier_dist2']}/{b['carrier_dist2']}"
        by_mode[a['mode']].append(label + ': ' + (', '.join(differing) if differing else 'no raw field differences') + '; ' + distances)
    for mode, results in by_mode.items():
        if results:
            print(f'::notice title=AI snapshots {mode}::' + ' | '.join(results))
    print('Diagnostic comparison only: snapshots target previously observed ticks, hashes omit state and can collide; no quality or approval claim.')


if __name__ == '__main__':
    main()
