/**
 * Seeded AI-vs-AI match statistics (#1051, #1053).
 *
 *   node --import tsx --import ./tools/scenario_register.mjs tools/match_stats.ts [--seeds 10] [--first-seed 1] [--seconds 300] [--json out.json]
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
  shotDistanceMean: number;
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
    seed, seconds, goals: 0, behinds: 0, shots: 0, shotsUnderPressure: 0, shotDistanceMean: 0,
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
  out.shotDistanceMean = out.shots ? shotDistance / out.shots : 0;
  return out;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const arg = (name: string, fallback: string) => {
    const i = process.argv.indexOf(`--${name}`);
    return i >= 0 ? process.argv[i + 1] : fallback;
  };
  const seeds = Number(arg('seeds', '10'));
  const first = Number(arg('first-seed', '1'));
  const seconds = Number(arg('seconds', '300'));
  const rows = Array.from({ length: seeds }, (_, i) => measureMatch(first + i, seconds));
  const keys = Object.keys(rows[0]).filter(k => typeof rows[0][k as keyof MatchStats] === 'number' && k !== 'seed' && k !== 'seconds');
  console.log(`${seeds} seeds x ${seconds}s, AI vs AI, 'afl' difficulty`);
  for (const k of keys) {
    const v = rows.map(r => r[k as keyof MatchStats] as number);
    const total = v.reduce((a, b) => a + b, 0);
    console.log(`${k.padEnd(20)} total ${total.toFixed(1).padStart(8)}  mean ${(total / v.length).toFixed(2).padStart(7)}  min ${Math.min(...v).toFixed(1)}  max ${Math.max(...v).toFixed(1)}`);
  }
  const json = arg('json', '');
  if (json) writeFileSync(json, JSON.stringify(rows, null, 2));
}
