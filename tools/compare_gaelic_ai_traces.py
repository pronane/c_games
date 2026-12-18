#!/usr/bin/env python3
"""Compare #989 cross-runner traces; hash mismatch is diagnostic, not a gate."""
import csv
import math
import sys
from pathlib import Path

FIELDS = ('mode', 'seed', 'tick', 'hash', 'ball_team', 'ball_player',
          'ball_x', 'ball_z', 'ball_height', 'rng', 'event', 'players')
SNAPSHOT_FIELDS = ('mode', 'seed', 'tick', 'team', 'player', 'hash', 'x', 'z',
                   'facing_x', 'facing_z', 'stamina', 'action', 'action_time', 'off',
                   'movement', 'stumble_time', 'ai_intent', 'carrier_x', 'carrier_z', 'carrier_dist2')
CHASER_FIELDS = ('player', 'x', 'z', 'target_x', 'target_z', 'distance2',
                 'previous_player', 'previous_distance2', 'selected')
CLEARANCE_FIELDS = ('tick', 'restart_type', 'event', 'restart_pending', 'team', 'player',
                    'cx', 'cz', 'px', 'pz', 'radius', 'pushed', 'dx', 'dz', 'distance',
                    'angle', 'cos_angle', 'sin_angle', 'raw_x', 'raw_z', 'unit_x', 'unit_z',
                    'vector_raw_x', 'vector_raw_z', 'out_x', 'out_z', 'replay_matches_actual')
HISTORY_FIELDS = (
    'tick', 'team', 'player', 'x', 'z', 'facing_x', 'facing_z', 'movement', 'jump_time',
    'action', 'action_time', 'action_released', 'release_dx', 'release_dz',
    'release_speed', 'release_lift', 'release_curve', 'release_event',
    'tackle_cooldown', 'yellow', 'black', 'off', 'sin_bin', 'fouls_committed',
    'stamina', 'stumble_time', 'shielding', 'give_and_go_time', 'ai_intent',
    'ball_team', 'ball_player', 'ball_x', 'ball_z', 'ball_height', 'rng', 'event',
    'target_x', 'target_z',
)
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


def compare_logged_fields(reference, candidate):
    if len(reference) != len(candidate):
        raise ValueError('trace lengths differ')
    first = {}
    for left, right in zip(reference, candidate):
        key = (left['mode'], left['seed'])
        if (left['mode'], left['seed'], left['tick']) != (right['mode'], right['seed'], right['tick']):
            raise ValueError('trace keys differ')
        if any(left[field] != right[field] for field in FIELDS[3:]) and key not in first:
            first[key] = (left, right)
    return first


def report_trace_differences(title, first, difference='hash mismatch'):
    mode_summaries = []
    for mode in ('rule', 'learned', 'hybrid'):
        results = []
        for match in range(4):
            seed = str(3822 + match * 7919)
            pair = first.get((mode, seed))
            if pair is None:
                results.append(f'seed {seed}: no {difference} in 3600 ticks')
            else:
                a, b = pair
                fields = ', '.join(f'{k}={a[k]}/{b[k]}' for k in FIELDS[3:-1])
                players = [f'{i // 15}:{i % 15}' for i in range(30)
                           if a['players'][8*i:8*i+8] != b['players'][8*i:8*i+8]]
                results.append(f'seed {seed}: tick {a["tick"]}, {difference}; '
                               f'differing player fingerprints {players}; baseline/candidate {fields}')
        mode_summaries.append(f'{mode}: ' + ' | '.join(results))
    print(f'::notice title={title}::' + ' || '.join(mode_summaries))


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


def load_chasers(path):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != list(CHASER_FIELDS):
            raise ValueError(f'{path}: incorrect chaser columns')
        rows = list(reader)
    if not rows:
        raise ValueError(f'{path}: no eligible candidates at targeted tick')
    previous, distance = -1, 1000000.0
    seen = set()
    for row in rows:
        player = int(row['player'])
        if player in seen or player < 0 or player >= 15 or (seen and player <= max(seen)):
            raise ValueError(f'{path}: invalid candidate ordering')
        seen.add(player)
        candidate = float.fromhex(row['distance2'])
        prior = float.fromhex(row['previous_distance2'])
        selected = candidate < distance
        if int(row['previous_player']) != previous or prior != distance or row['selected'] != str(int(selected)):
            raise ValueError(f'{path}: inconsistent in-loop selection')
        if selected:
            previous, distance = player, candidate
    return rows, previous


def load_clearance(path):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != list(CLEARANCE_FIELDS):
            raise ValueError(f'{path}: incorrect clearance columns')
        rows = list(reader)
    p9 = [row for row in rows if (row['tick'], row['team'], row['player']) == ('1483', '0', '9')]
    if len(p9) != 1 or (p9[0]['pushed'], p9[0]['replay_matches_actual']) != ('1', '1'):
        raise ValueError(f'{path}: missing, duplicate, or unreproduced tick-1483 clearance for player 0:9')
    allowed = {('900', '0', '2'), ('1483', '0', '9')}
    keys = [(row['tick'], row['team'], row['player']) for row in rows]
    if any(key not in allowed for key in keys):
        raise ValueError(f'{path}: unexpected targeted clearance call')
    if len(keys) != len(set(keys)):
        raise ValueError(f'{path}: duplicate targeted clearance call')
    if any(row['pushed'] not in ('0', '1') or row['replay_matches_actual'] not in ('0', '1')
           for row in rows):
        raise ValueError(f'{path}: invalid clearance flags')
    for row in rows:
        for field in ('cx', 'cz', 'px', 'pz', 'radius', 'dx', 'dz', 'distance', 'angle',
                      'cos_angle', 'sin_angle', 'raw_x', 'raw_z', 'unit_x', 'unit_z',
                      'vector_raw_x', 'vector_raw_z', 'out_x', 'out_z'):
            try:
                value = float.fromhex(row[field])
            except ValueError as error:
                raise ValueError(f'{path}: invalid hexadecimal clearance value in {field}') from error
            if not math.isfinite(value):
                raise ValueError(f'{path}: non-finite clearance value in {field}')
    return rows


def load_history(path):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != list(HISTORY_FIELDS):
            raise ValueError(f'{path}: incorrect history columns')
        rows = list(reader)
    expected = [(str(tick), str(team), str(player))
                for tick in range(1, 1527) for team in range(2) for player in range(15)]
    if [(row['tick'], row['team'], row['player']) for row in rows] != expected:
        raise ValueError(f'{path}: incomplete, reordered, or duplicate all-player history rows')
    return rows


def compare_history(reference, candidate):
    if len(reference) != len(candidate):
        raise ValueError('history lengths differ')
    first_by_player = {}
    earliest = None
    for left, right in zip(reference, candidate):
        key = (left['tick'], left['team'], left['player'])
        if key != (right['tick'], right['team'], right['player']):
            raise ValueError('history keys differ')
        player = (left['team'], left['player'])
        differing = [field for field in HISTORY_FIELDS[3:] if left[field] != right[field]]
        if differing:
            if earliest is None:
                earliest = (left, right, differing)
            if player not in first_by_player:
                first_by_player[player] = (left, right, differing)
    return first_by_player, earliest


def main():
    if len(sys.argv) not in (3, 5, 7, 9, 11, 13):
        raise SystemExit('usage: compare_gaelic_ai_traces.py baseline.csv candidate.csv [baseline-snapshots.csv candidate-snapshots.csv [baseline-chasers.csv candidate-chasers.csv [baseline-history.csv candidate-history.csv [baseline-clearance.csv candidate-clearance.csv [baseline-vector-trace.csv candidate-vector-trace.csv]]]]]')
    try:
        baseline, candidate = load(sys.argv[1]), load(sys.argv[2])
        first = compare(baseline, candidate)
        snapshot_pairs = (zip(load_snapshots(sys.argv[3], baseline), load_snapshots(sys.argv[4], candidate))
                          if len(sys.argv) >= 5 else ())
        chasers = (load_chasers(sys.argv[5]), load_chasers(sys.argv[6])) if len(sys.argv) >= 7 else None
        history = (load_history(sys.argv[7]), load_history(sys.argv[8])) if len(sys.argv) >= 9 else None
        clearance = (load_clearance(sys.argv[9]), load_clearance(sys.argv[10])) if len(sys.argv) >= 11 else None
        vector_traces = (load(sys.argv[11]), load(sys.argv[12])) if len(sys.argv) == 13 else None
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    report_trace_differences('AI trace', first)
    if vector_traces:
        baseline_vector, latest_vector = vector_traces
        report_trace_differences('Vector candidate cross-runner',
                                 compare_logged_fields(baseline_vector, latest_vector),
                                 'logged-field difference')
        report_trace_differences('Vector candidate vs 24.04 original',
                                 compare_logged_fields(baseline, baseline_vector),
                                 'logged-field difference')
        report_trace_differences('Vector candidate vs ubuntu-latest original',
                                 compare_logged_fields(candidate, latest_vector),
                                 'logged-field difference')
    by_mode = {mode: [] for mode in ('rule', 'learned', 'hybrid')}
    for a, b in snapshot_pairs:
        differing = [f'{field}={a[field]}/{b[field]}' for field in SNAPSHOT_FIELDS[6:] if a[field] != b[field]]
        label = f"seed {a['seed']} tick {a['tick']} player {a['team']}:{a['player']}"
        distances = f"carrier_dist2={a['carrier_dist2']}/{b['carrier_dist2']}"
        by_mode[a['mode']].append(label + ': ' + (', '.join(differing) if differing else 'no raw field differences') + '; ' + distances)
    snapshot_summaries = [f'{mode}: ' + ' | '.join(results)
                          for mode, results in by_mode.items() if results]
    if snapshot_summaries:
        print('::notice title=AI snapshots::' + ' || '.join(snapshot_summaries))
    if chasers:
        baseline, latest = chasers
        details = []
        base_by_player = {row['player']: row for row in baseline[0]}
        latest_by_player = {row['player']: row for row in latest[0]}
        for player in ('4', '9'):
            left, right = base_by_player.get(player), latest_by_player.get(player)
            if left is None or right is None:
                details.append(f'player {player} eligible 24.04={left is not None}, latest={right is not None}')
                continue
            fields = ('x', 'z', 'target_x', 'target_z', 'distance2',
                      'previous_player', 'previous_distance2', 'selected')
            values = ', '.join(f'{field}={left[field]}/{right[field]}' for field in fields)
            details.append(f'player {player} 24.04/latest {values}')
        print('::notice title=In-loop chaser diagnostic::hybrid seed 27579 tick 1526 team 0; '
              f'winners 24.04={baseline[1]} latest={latest[1]}; ' + ' | '.join(details))
    if history:
        first_by_player, earliest = compare_history(*history)
        if earliest is None:
            earliest_detail = 'no logged player or shared ball/RNG/event field difference through tick 1526'
        else:
            left, right, differing = earliest
            fields = ', '.join(f'{field}={left[field]}/{right[field]}' for field in differing)
            earliest_detail = (f"tick {left['tick']} team {left['team']} player {left['player']}: {fields}")
        details = []
        for team, player in (('0', '4'), ('0', '9')):
            pair = first_by_player.get((team, player))
            if pair is None:
                details.append(f'team {team} player {player}: no raw field difference through tick 1526')
                continue
            left, right, differing = pair
            fields = ', '.join(f'{field}={left[field]}/{right[field]}' for field in differing)
            details.append(f"team {team} player {player} first at tick {left['tick']}: {fields}")
        print('::notice title=Earliest recorded player-history difference::hybrid seed 27579; '
              f'first across all 30 player records: {earliest_detail}; ' + ' | '.join(details))
    if clearance:
        baseline, latest = clearance
        summaries = []
        targets = ((('900', '0', '2'), 'tick 900 team 0 player 2'),
                   (('1483', '0', '9'), 'tick 1483 team 0 player 9'))
        fields = ('restart_type', 'event', 'restart_pending', 'cx', 'cz', 'px', 'pz',
                  'radius', 'pushed', 'dx', 'dz', 'distance', 'angle', 'cos_angle',
                  'sin_angle', 'raw_x', 'raw_z', 'unit_x', 'unit_z', 'vector_raw_x',
                  'vector_raw_z', 'out_x', 'out_z', 'replay_matches_actual')
        for key, label in targets:
            left_rows = [row for row in baseline if (row['tick'], row['team'], row['player']) == key]
            right_rows = [row for row in latest if (row['tick'], row['team'], row['player']) == key]
            if not left_rows and not right_rows:
                summaries.append(f'{label}: no clearance call on either runner')
                continue
            for index in range(max(len(left_rows), len(right_rows))):
                left = left_rows[index] if index < len(left_rows) else None
                right = right_rows[index] if index < len(right_rows) else None
                if left is None or right is None:
                    summaries.append(f'{label} call {index}: 24.04 present={left is not None}, latest present={right is not None}')
                    continue
                values = ', '.join(f'{field}={left[field]}/{right[field]}' for field in fields)
                summaries.append(f'{label} call {index}: {values}')
        print('::notice title=Restart clearance arithmetic probes::hybrid seed 27579; '
              + ' | '.join(summaries))
    print('Diagnostic only: post-tick history covers all 30 player records plus shared ball/RNG/event fields, not every GameState field; hashes omit state and can collide; no quality or approval claim.')


if __name__ == '__main__':
    main()
