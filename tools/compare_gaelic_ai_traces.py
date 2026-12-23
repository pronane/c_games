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

# Every non-player GameState field is serialized below; player numeric fields
# are already in HISTORY_FIELDS, and ai_reason is recorded here as text. The trace
# also snapshots AI-handled flags and action timings. Pointer identities and struct
# padding are intentionally excluded from cross-process comparison.
STATE_FIELDS = (
    ('selected_player', 'i'), ('home_team', 'i'), ('away_team', 'i'),
    ('ball_team', 'i'), ('ball_player', 'i'),
) + tuple((f'team_goals[{i}]', 'i') for i in range(2)) + tuple(
    (f'team_points[{i}]', 'i') for i in range(2)
) + (
    ('player_x', 'f'), ('player_z', 'f'), ('facing_x', 'f'), ('facing_z', 'f'),
    ('step_time', 'f'), ('event_time', 'f'), ('pickup_delay', 'f'),
    ('cpu_possession_time', 'f'), ('cpu_tackle_time', 'f'), ('pickup_time', 'f'),
    ('steps_carried', 'i'), ('has_ball', 'i'), ('last_was_bounce', 'i'),
    ('last_touch_team', 'i'), ('restart_pending', 'i'), ('kickout_in_progress', 'i'),
    ('kickout_team', 'i'), ('pickup_team', 'i'), ('pickup_player', 'i'),
    ('last_release_team', 'i'), ('last_release_player', 'i'), ('points', 'i'),
    ('goals', 'i'), ('fouls', 'i'), ('event', 'i'),
    ('ball.x', 'f'), ('ball.z', 'f'), ('ball.height', 'f'),
    ('ball.velocity_x', 'f'), ('ball.velocity_z', 'f'), ('ball.velocity_y', 'f'),
    ('ball.curve', 'f'), ('ball.in_flight', 'i'), ('ball.tumble', 'f'),
) + tuple((f'team_two_pointers[{i}]', 'i') for i in range(2)) + (
    ('restart_type', 'i'), ('restart_time', 'f'), ('kick_clean', 'i'),
    ('kick_origin_x', 'f'), ('kick_origin_z', 'f'), ('kick_no_two', 'i'),
    ('prev_ball_team', 'i'), ('prev_ball_player', 'i'), ('protect_time', 'f'),
    ('penalty_active', 'i'), ('keeper_guess', 'i'), ('half', 'i'), ('event_team', 'i'),
    ('rng', 'u'), ('three_v_three_time', 'f'), ('enforce_three_v_three', 'i'),
    ('referee.x', 'f'), ('referee.z', 'f'), ('referee.facing_x', 'f'),
    ('referee.facing_z', 'f'), ('referee.movement', 'f'), ('referee.signal', 'i'),
    ('referee.signal_time', 'f'), ('referee.signal_dir', 'f'),
    ('card_type', 'i'), ('card_team', 'i'), ('card_player', 'i'),
    ('card_second_yellow', 'i'), ('card_time', 'f'), ('sin_bin_seconds', 'f'),
    ('dissent_chance', 'f'), ('last_foul_type', 'i'), ('from_kickout', 'i'),
    ('mark_play_on', 'i'),
) + tuple((f'cards_given[{team}][{card}]', 'i')
         for team in range(2) for card in range(4)) + (
    ('ai_support', 'i'), ('assist_target', 'i'), ('mark_clock', 'f'),
    ('kickout_plan', 'i'), ('press_height', 'i'), ('contest_grade', 'i'),
    ('contest_time', 'f'), ('solo_rhythm', 'i'), ('cpu_tackle_plan', 'i'),
) + tuple((f'cpu_tuning[{team}].{field}', 'f')
         for team in range(2)
         for field in ('reaction', 'tackle_commit', 'error', 'pressing', 'stamina_drain')) + (
    ('assist_profile', 'i'), ('square_ball_team', 'i'), ('square_ball_set_play', 'i'),
    ('use_shared_contracts', 'i'),
) + tuple((f'team_selected[{team}]', 'i') for team in range(2)) + tuple(
    (f'human_team[{team}]', 'i') for team in range(2)
) + (
    ('pass_assist_mode', 'i'), ('use_role_profiles', 'i'), ('two_v_two_throw_in', 'i'),
    ('keeper_sweeper', 'i'), ('shoulder_barge', 'i'), ('contest_physics', 'i'),
) + tuple((f'contest_params[{kind}].{field}', 'f')
         for kind in range(3)
         for field in ('restitution', 'friction', 'brace_mass_gain', 'min_closing_speed',
                       'max_impulse', 'stumble_speed_ref', 'default_mass_kg')) + (
    ('advantage_enabled', 'i'), ('advantage_team', 'i'), ('advantage_time', 'f'),
    ('advantage_x', 'f'), ('advantage_z', 'f'), ('advantage_foul', 'i'),
    ('penalty_keeper_rush', 'i'),
) + tuple((f'subs_used[{team}]', 'i') for team in range(2)) + tuple(
    (f'blood_subs_used[{team}]', 'i') for team in range(2)
) + tuple((f'blood_sub_active[{team}][{player}]', 'i')
         for team in range(2) for player in range(15)) + tuple(
    (f'sub_generation[{team}][{player}]', 'i')
    for team in range(2) for player in range(15)
) + (
    ('auto_subs_enabled', 'i'), ('throw_in_enforce', 'i'), ('throw_in_active', 'i'),
    ('extra_time_enabled', 'i'), ('shootout_active', 'i'), ('shootout_round', 'i'),
    ('shootout_turn', 'i'),
) + tuple((f'shootout_score[{team}]', 'i') for team in range(2)) + tuple(
    (f'shootout_kicks[{team}]', 'i') for team in range(2)
) + (
    ('shootout_winner', 'i'), ('tactical_ai', 'i'),
) + tuple((f'tactical_shape[{team}]', 'i') for team in range(2)) + tuple(
    (f'team_possession_time[{team}]', 'f') for team in range(2)
) + tuple((f'team_tackle_time[{team}]', 'f') for team in range(2)) + tuple(
    (f'team_tackle_plan[{team}]', 'i') for team in range(2)
) + tuple((f'cpu_wides[{team}]', 'i') for team in range(2)) + (
    ('wind_enabled', 'i'), ('wind_x', 'f'), ('wind_z', 'f'),
) + tuple((f'player_goals[{team}][{player}]', 'i')
         for team in range(2) for player in range(15)) + tuple(
    (f'player_points[{team}][{player}]', 'i')
    for team in range(2) for player in range(15)
) + tuple((f'player_two_pointers[{team}][{player}]', 'i')
         for team in range(2) for player in range(15)) + (
    ('on_release_present', 'i'), ('user_present', 'i'), ('sim_paused', 'i'),
    ('sim_dropped_steps', 'i'), ('sim_last_dropped_steps', 'i'),
    ('sim_dropped_seconds', 'f'),
) + tuple((f'players[{team}][{player}].ai_reason', 's')
         for team in range(2) for player in range(15)) + tuple(
    (f'ai_handled[{team}][{player}]', 'i')
    for team in range(2) for player in range(15)
) + tuple((f'action_contact[{action}]', 'f') for action in range(16)) + tuple(
    (f'action_duration[{action}]', 'f') for action in range(16)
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
    # No rows: nobody was chasing at the targeted tick in this version of the match.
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
    # The targeted call may not happen in this version of the match. If it does, it must be sound.
    if len(p9) > 1 or (p9 and p9[0]['replay_matches_actual'] != '1'):
        raise ValueError(f'{path}: duplicate or unreproduced tick-1483 clearance for player 0:9')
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


def require_same_moments(chasers, clearance):
    """A targeted moment may be absent from both runners, never from just one of them."""
    if chasers and bool(chasers[0][0]) != bool(chasers[1][0]):
        raise ValueError('targeted chaser tick has candidates on only one runner')
    if clearance:
        calls = [{(row['tick'], row['team'], row['player']) for row in rows} for rows in clearance]
        if calls[0] != calls[1]:
            raise ValueError('targeted clearance calls happen on only one runner')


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


def load_state(path, max_tick=1526):
    with Path(path).open(newline='', encoding='utf-8') as source:
        reader = csv.DictReader(source)
        if reader.fieldnames != ['tick', 'field', 'kind', 'value']:
            raise ValueError(f'{path}: incorrect all-field state columns')
        rows = list(reader)
    expected = [(str(tick), field, kind)
                for tick in range(1, max_tick + 1) for field, kind in STATE_FIELDS]
    keys = [(row['tick'], row['field'], row['kind']) for row in rows]
    if keys != expected:
        raise ValueError(f'{path}: incomplete, reordered, or duplicate semantic state fields')
    for row in rows:
        try:
            if row['kind'] == 'f':
                value = float.fromhex(row['value'])
                if not math.isfinite(value):
                    raise ValueError('non-finite')
            elif row['kind'] in ('i', 'u'):
                int(row['value'])
            elif row['kind'] != 's':
                raise ValueError('unknown kind')
        except ValueError as error:
            raise ValueError(f"{path}: invalid {row['kind']} state value for {row['field']}") from error
    return rows


def compare_state(reference, candidate):
    if len(reference) != len(candidate):
        raise ValueError('semantic state lengths differ')
    for left, right in zip(reference, candidate):
        left_key = (left['tick'], left['field'], left['kind'])
        right_key = (right['tick'], right['field'], right['kind'])
        if left_key != right_key:
            raise ValueError('semantic state keys differ')
        if left['value'] != right['value']:
            return left, right
    return None


def main():
    if len(sys.argv) not in (3, 5, 7, 9, 11, 13, 15):
        raise SystemExit('usage: compare_gaelic_ai_traces.py baseline.csv candidate.csv [baseline-snapshots.csv candidate-snapshots.csv [baseline-chasers.csv candidate-chasers.csv [baseline-history.csv candidate-history.csv [baseline-clearance.csv candidate-clearance.csv [baseline-vector-trace.csv candidate-vector-trace.csv [baseline-state.csv candidate-state.csv]]]]]]')
    try:
        baseline, candidate = load(sys.argv[1]), load(sys.argv[2])
        first = compare(baseline, candidate)
        snapshot_pairs = (zip(load_snapshots(sys.argv[3], baseline), load_snapshots(sys.argv[4], candidate))
                          if len(sys.argv) >= 5 else ())
        chasers = (load_chasers(sys.argv[5]), load_chasers(sys.argv[6])) if len(sys.argv) >= 7 else None
        history = (load_history(sys.argv[7]), load_history(sys.argv[8])) if len(sys.argv) >= 9 else None
        clearance = (load_clearance(sys.argv[9]), load_clearance(sys.argv[10])) if len(sys.argv) >= 11 else None
        require_same_moments(chasers, clearance)
        vector_traces = (load(sys.argv[11]), load(sys.argv[12])) if len(sys.argv) >= 13 else None
        states = (load_state(sys.argv[13]), load_state(sys.argv[14])) if len(sys.argv) == 15 else None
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
        details = [] if baseline[0] else ['nobody was chasing at this tick on either runner']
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
    if states:
        state_difference = compare_state(*states)
        if state_difference is None:
            state_detail = 'no recorded non-player GameState field difference through tick 1526'
            state_tick = None
        else:
            left, right = state_difference
            state_tick = int(left['tick'])
            state_detail = (f"tick {left['tick']} field {left['field']}: "
                            f"{left['value']}/{right['value']}")
        print('::notice title=Earliest recorded non-player GameState difference::hybrid seed 27579; '
              + state_detail)
        history_tick = int(earliest[0]['tick']) if history and earliest is not None else None
        observed_ticks = [tick for tick in (history_tick, state_tick) if tick is not None]
        if not observed_ticks:
            overall_detail = 'no player or non-player semantic field difference through tick 1526'
        else:
            first_tick = min(observed_ticks)
            pieces = []
            if history_tick == first_tick:
                left, right, fields = earliest
                values = ', '.join(f'{field}={left[field]}/{right[field]}' for field in fields)
                pieces.append(f"player {left['team']}:{left['player']} {values}")
            if state_tick == first_tick:
                left, right = state_difference
                pieces.append(f"GameState {left['field']}={left['value']}/{right['value']}")
            overall_detail = f'tick {first_tick}: ' + ' | '.join(pieces)
        print('::notice title=Earliest recorded semantic state difference::hybrid seed 27579; '
              + overall_detail)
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
    if states:
        print('Diagnostic only: history covers all player numeric fields; state.csv covers every declared non-player GameState field, player ai_reason text, ai_handled flags, and action timings; pointer identities, struct padding, and other static process globals are excluded; hashes omit state and can collide; no quality or approval claim.')
    else:
        print('Diagnostic only: post-tick history covers all 30 player records plus shared ball/RNG/event fields, not every GameState field; hashes omit state and can collide; no quality or approval claim.')


if __name__ == '__main__':
    main()
