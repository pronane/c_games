/**
 * Seeded AI-vs-AI match statistics (#1051, #1053).
 *
 *   node --import tsx --import ./tools/scenario_register.mjs tools/match_stats.ts [--seeds 10] [--first-seed 1] [--seconds 300] [--json out.json --commit SHA]
 *
 * Plays the shipped 'afl' settings with both sides on AI and counts what the
 * rules engine reports. It measures; it does not judge - no thresholds here.
 */
import { writeFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
import { attackGoalX } from '../src/rules/field';
import { AFL_SETTINGS } from '../src/rules/types';
import type { TeamId } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

const DT = 1 / 60;
/** The engine holds a throw-in for 1.1 s before release (startBallUp). */
const THROW_IN_HOLD_S = 1.1;
/** A throw-in this soon after the previous release is a repeat, not play. */
export const INSTANT_REPEAT_S = 0.5;

export interface MatchStats {
  seed: number;
  seconds: number;
  goals: number;
  behinds: number;
  /** Kicks taken from inside the attacking 50 by the AI's shot rule. */
  shots: number;
  shotsUnderPressure: number;
  shotDistanceMean: number | null;
  goalsByTeam: [number, number];
  kicks: number;
  handballs: number;
  disposals: number;
  marks: number;
  tackles: number;
  freeKicks: number;
  ballUps: number;
  throwIns: number;
  instantRepeats: number;
  longestRepeatRun: number;
  /** Seconds with the ball in a player's hands while the phase is live. */
  heldLiveSeconds: number;
  /** Seconds with the ball in a player's hands in any phase (marks, frees, kick-ins). */
  heldAnySeconds: number;
  liveSeconds: number;
}

export function measureMatch(seed: number, seconds: number): MatchStats {
  const sim = new MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed }, 'afl', 0);
  sim.attract = true;
  sim.start();
  const out: MatchStats = {
    seed, seconds, goals: 0, behinds: 0, shots: 0, shotsUnderPressure: 0, shotDistanceMean: null,
    goalsByTeam: [0, 0], kicks: 0, handballs: 0, disposals: 0, marks: 0, tackles: 0, freeKicks: 0,
    ballUps: 0, throwIns: 0, instantRepeats: 0, longestRepeatRun: 0,
    heldLiveSeconds: 0, heldAnySeconds: 0, liveSeconds: 0,
  };
  const shooting = new Set<number>();
  sim.decisionObserver = (id, _intent, seen) => {
    if (seen.intent === 'shot') shooting.add(id);
    else if (seen.intent !== 'disposal_windup') shooting.delete(id);
  };
  // Timed from one award to the next: a repeat can be released and re-awarded inside
  // a single update, so the phase never reads anything but 'throwIn' from out here.
  let lastThrowInAt = -Infinity;
  let run = 0;
  let shotDistance = 0;
  for (let tick = 0; tick < Math.round(seconds / DT); tick++) {
    const now = tick * DT;
    const events = sim.update(DT, emptyHumanIntent());
    const s = sim.state;
    if (s.phase === 'live') out.liveSeconds += DT;
    if (s.ball.mode === 'held') {
      out.heldAnySeconds += DT;
      if (s.phase === 'live') out.heldLiveSeconds += DT;
    }
    // One mark or free kick can be announced twice by the engine; count it once a tick.
    const seen = new Set<string>();
    for (const e of events) {
      if (e.type === 'stat' && (e.text === 'kick' || e.text === 'handball')) {
        if (e.text === 'handball') out.handballs++;
        else {
          out.kicks++;
          const p = s.players.find(q => q.id === e.playerId);
          if (p && shooting.has(p.id)) {
            out.shots++;
            shotDistance += Math.hypot(attackGoalX(p.team as TeamId, sim.state.ends) - p.x, p.z);
            if (s.players.some(q => q.team !== p.team && !q.onBench && Math.hypot(q.x - p.x, q.z - p.z) < 3.2)) {
              out.shotsUnderPressure++;
            }
          }
        }
        continue;
      }
      if (seen.has(e.type)) continue;
      seen.add(e.type);
      if (e.type === 'goal') { out.goals++; if (e.team !== undefined) out.goalsByTeam[e.team]++; }
      else if (e.type === 'behind') out.behinds++;
      else if (e.type === 'mark') out.marks++;
      else if (e.type === 'tackle') out.tackles++;
      else if (e.type === 'freeKick') { if (e.text !== 'mark') out.freeKicks++; }
      else if (e.type === 'ballUp') out.ballUps++;
      else if (e.type === 'throwIn') {
        out.throwIns++;
        if (now - lastThrowInAt <= THROW_IN_HOLD_S + INSTANT_REPEAT_S) { out.instantRepeats++; run++; } else run = 0;
        lastThrowInAt = now;
        out.longestRepeatRun = Math.max(out.longestRepeatRun, run);
      }
    }
  }
  out.disposals = out.kicks + out.handballs;
  out.shotDistanceMean = out.shots ? shotDistance / out.shots : null;
  return out;
}

export function scorecardInput(rows: MatchStats[], commit: string, configuration: {
  seconds_per_match: number; seed_start: number; seed_stride: number; match_count: number;
}) {
  return {
    schema: 'arena-sport-match-stats-v1',
    sport: 'aussie',
    source_commit: commit,
    ruleset: 'AFL_2026',
    configuration: { mode: 'ai-vs-ai', ...configuration },
    tool: { name: 'aussies_rules_3d/tools/match_stats.ts', version: '0.1.0', node: process.version },
    matches: rows.map((row) => ({
      seed: row.seed,
      seconds: row.seconds,
      values: {
        goals: row.goals,
        behinds: row.behinds,
        goals_by_team: row.goalsByTeam,
        shots: row.shots,
        shots_under_pressure: row.shotsUnderPressure,
        mean_shot_distance_m: row.shotDistanceMean,
        kicks: row.kicks,
        handballs: row.handballs,
        disposals: row.disposals,
        marks: row.marks,
        tackles: row.tackles,
        free_kicks: row.freeKicks,
        ball_ups: row.ballUps,
        throw_ins: row.throwIns,
        instant_repeats: row.instantRepeats,
        longest_repeat_run: row.longestRepeatRun,
        held_live_seconds: row.heldLiveSeconds,
        held_any_seconds: row.heldAnySeconds,
        live_seconds: row.liveSeconds,
        kick_handball_ratio: row.handballs ? row.kicks / row.handballs : null,
        marks_per_kick: row.kicks ? row.marks / row.kicks : null,
        tackles_per_disposal: row.disposals ? row.tackles / row.disposals : null,
        free_kicks_per_disposal: row.disposals ? row.freeKicks / row.disposals : null,
        goals_per_disposal: row.disposals ? row.goals / row.disposals : null,
        goal_share_of_scores: (row.goals + row.behinds) ? row.goals / (row.goals + row.behinds) : null,
        ball_live_share: row.seconds ? row.liveSeconds / row.seconds : null,
      },
    })),
    unmeasured_metrics: [
      'possession_chain_length',
      'disposal_completion',
      'contested_uncontested_mark_split',
      'intercepts',
      'clearances',
      'stoppage_and_ruck_contests',
      'inside_50_entries',
      'score_source_and_restart_outcomes',
      'player_movement_distribution',
      'role_occupancy',
      'team_shape',
    ],
  };
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const arg = (name: string, fallback: string) => {
    const i = process.argv.indexOf(`--${name}`);
    return i >= 0 ? process.argv[i + 1] : fallback;
  };
  const seeds = Number(arg('seeds', '10'));
  const first = Number(arg('first-seed', '1'));
  const seconds = Number(arg('seconds', '300'));
  const json = arg('json', '');
  const commit = arg('commit', '');
  if (json && !/^[0-9a-f]{40}$/.test(commit)) {
    throw new Error('--json requires --commit with an exact lowercase 40-character SHA');
  }
  if (!Number.isSafeInteger(seeds) || seeds < 1 || !Number.isSafeInteger(first) || first < 0 ||
      !Number.isFinite(seconds) || seconds <= 0) {
    throw new Error('--seeds must be a positive integer; --first-seed must be non-negative; --seconds must be positive');
  }
  const rows = Array.from({ length: seeds }, (_, i) => measureMatch(first + i, seconds));
  const keys = Object.keys(rows[0]).filter(k =>
    k !== 'seed' && k !== 'seconds' &&
    rows.some((row) => typeof row[k as keyof MatchStats] === 'number'));
  console.log(`${seeds} seeds x ${seconds}s, AI vs AI, 'afl' difficulty`);
  for (const k of keys) {
    const v = rows.map(r => r[k as keyof MatchStats]).filter((value): value is number => typeof value === 'number');
    const total = v.reduce((a, b) => a + b, 0);
    console.log(`${k.padEnd(20)} n ${String(v.length).padStart(3)}/${String(rows.length).padStart(3)}  total ${total.toFixed(1).padStart(8)}  mean ${(total / v.length).toFixed(2).padStart(7)}  min ${Math.min(...v).toFixed(1)}  max ${Math.max(...v).toFixed(1)}`);
  }
  if (json) {
    const report = scorecardInput(rows, commit, {
      seconds_per_match: seconds, seed_start: first, seed_stride: 1, match_count: seeds,
    });
    writeFileSync(json, JSON.stringify(report, null, 2));
  }
}
