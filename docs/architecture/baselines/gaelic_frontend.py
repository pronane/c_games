"""Extract versioned state and per-frame timings from GF_BENCH_EVIDENCE.

Pass --no-draw for a run recorded with --bench-nodraw: the clock/state trace is still
validated, but the timing columns are clear-screen and swap only, so the summary records
"draw": false instead of letting zeros read as a rendering result.
"""
import argparse
import json
import math
import statistics
from pathlib import Path


def extract(log, output, expected, full_match, draw=True):
    state, samples, match = [], [], []
    for line in log.splitlines():
        if line.startswith('BENCH_STATE '):
            state.append(line.split(' ', 1)[1].split(','))
        elif line.startswith('BENCH_SAMPLE '):
            samples.append(line.split(' ', 1)[1].split(','))
        elif line.startswith('BENCH_MATCH '):
            match.append(line.split(' ', 1)[1].split(','))
    if (len(state) != expected + 60 or any(len(row) != 14 for row in state)
            or [int(row[0]) for row in state] != list(range(1, expected + 61))):
        raise ValueError('missing or malformed frame state')
    if (len(samples) != expected or any(len(row) != 6 for row in samples)
            or [int(row[0]) for row in samples] != list(range(61, expected + 61))):
        raise ValueError('missing or malformed timing samples')
    # BENCH_MATCH is newer than BENCH_SAMPLE: absent logs stay valid, partial ones do not.
    if match and (len(match) != expected or any(len(row) != 2 for row in match)
                  or [int(row[0]) for row in match] != [int(row[0]) for row in samples]):
        raise ValueError('missing or malformed matcher samples')
    transitions = [(int(row[0]), int(row[1]), int(row[2])) for i, row in enumerate(state)
                   if i == 0 or row[1:3] != state[i - 1][1:3]]
    if full_match and [entry[1:] for entry in transitions] != [(1, 0), (2, 0), (2, 1)]:
        raise ValueError(f'expected halftime and full time in order: {transitions}')
    summary = {'schema': 'gaelic-frontend-v1', 'samples': expected, 'draw': draw,
               'transitions': transitions, 'ms': {}}
    for index, name in enumerate(('update', 'skin', 'world_excluding_skin', 'swap', 'frame'), 1):
        values = sorted(float(row[index]) for row in samples)
        if any(not math.isfinite(value) or value < 0 for value in values):
            raise ValueError(f'invalid timing sample in {name}')
        summary['ms'][name] = {'median': statistics.median(values), 'p95': values[math.ceil(.95 * expected) - 1]}
    if match:
        values = sorted(float(row[1]) for row in match)
        if any(not math.isfinite(value) or value < 0 for value in values):
            raise ValueError('invalid timing sample in match')
        summary['ms']['match'] = {'median': statistics.median(values), 'p95': values[math.ceil(.95 * expected) - 1]}
    output.mkdir(parents=True, exist_ok=True)
    for filename, header, rows in (
        ('state.csv', 'frame,half,full_time,half_clock,home_goals,home_points,away_goals,away_points,event,ball_team,ball_player,ball_x,ball_z,ball_height', state),
        ('timing.csv', 'frame,update_ms,skin_ms,world_excluding_skin_ms,swap_ms,frame_ms', samples),
        ('match.csv', 'frame,match_ms', match),
    ):
        if not rows:
            continue
        (output / filename).write_text(header + '\n' + '\n'.join(','.join(row) for row in rows) + '\n')
    (output / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--frames', required=True, type=int)
    parser.add_argument('--full-match', action='store_true')
    parser.add_argument('--no-draw', action='store_true',
                        help='log came from --bench-nodraw: state is validated, timings are not a render baseline')
    args = parser.parse_args()
    if args.frames < 1:
        parser.error('--frames must be positive')
    print(json.dumps(extract(args.log.read_text(), args.output, args.frames, args.full_match,
                              draw=not args.no_draw), indent=2))
