/**
 * #831 outcome-training data collector (Aussie Rules leg).
 *
 * Runs seeded rule-mode attract (CPU-vs-CPU) matches and dumps JSONL records
 *   {"f": [12 Q15 ints], "k": executed-intent 0..6, "v": realised value 0..1}
 * matching the C collectors (Gaelic/Hurling tests/ai_outcome_collect.c).
 * Deterministic: same seeds -> same bytes.
 *
 * Executed-intent mapping (documented proxy):
 *   'mark'          -> MARK
 *   'tackle'        -> CONTEST (the carrier at the event — the winner)
 *   'lastDisposal'  -> kick flying forward >8 -> LEAD else OUTLET;
 *                      handball -> SHORT
 *   holder change   -> CONTEST if ball was loose within 2 ticks else SHAPE
 *   every 30 ticks  -> SHAPE (carrier)
 *   every 12 ticks  -> COVER (defender nearest the ball)
 * Realised value over a 15 s (900-tick) horizon for the labelled team:
 *   v = 0.6 * clip(score_delta / 2, 0, 1) + 0.4 * possession_fraction
 * with score = goals*6 + behinds.
 *
 * Full dataset (development only):
 *   AI_OUTCOME_WRITE=1 npx vitest run tests/aiOutcomeCollect.spec.ts
 * writes tests/data/ai_outcome_aussie.jsonl (8 matches).
 */
import { writeFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { aiMlFeatures, configureAiMl } from '../src/sim/ai_intent_ml';
import { MatchSettings, PlayerState } from '../src/rules/types';

const TICKS = 3600;
const HORIZON = 900;
const SEED_BASE = 3822;
const MATCHES = 8;
const K = { SHAPE: 0, CONTEST: 1, SHORT: 2, OUTLET: 3, LEAD: 4, COVER: 5, MARK: 6 } as const;

const ROLE_MAP: Record<string, number> = {
  fullForward: 0, keyForward: 0, halfForward: 0,
  midfielder: 1,
  fullback: 2, keyDefender: 2, halfBack: 2,
  ruck: 3,
};

interface Row { f: number[]; k: number; team: number; tick: number; }

function featuresFor(p: PlayerState, sim: MatchSim): number[] {
  const s = sim.state;
  const b = s.ball;
  const distBall = Math.hypot(p.x - b.x, p.z - b.z);
  let nearestTeam = 1e9;
  for (const o of s.players) {
    if (o.id === p.id || o.onBench) continue;
    const d = Math.hypot(o.x - p.x, o.z - p.z);
    if (d < nearestTeam) nearestTeam = d;
  }
  if (!Number.isFinite(nearestTeam) || nearestTeam > 1e8) nearestTeam = 8;
  return Array.from(aiMlFeatures({
    stamina01: p.stamina,
    distBall,
    nearestTeam,
    role: ROLE_MAP[p.role] ?? 1,
    teamInPossession: b.holderId === null ? -1 : (s.players.find((q) => q.id === b.holderId)?.team ?? -1),
    relX: b.x - p.x,
    relZ: b.z - p.z,
  }));
}

function collect(matches: number): string {
  configureAiMl(null, 'rule');
  const lines: string[] = [];
  for (let m = 0; m < matches; m++) {
    const settings: MatchSettings = {
      quarterSeconds: 60, quarters: 1, interchange: 5, rotationCap: 75,
      seed: SEED_BASE + m * 7919, difficulty: 'afl',
    };
    const sim = new MatchSim(settings);
    sim.attract = true;
    sim.start();
    const rows: Row[] = [];
    const scores: [number, number][] = [[0, 0]]; // per tick+1
    const bts: number[] = [-1];
    let looseT = -10;
    let lastHolderTeam: number | null = null;
    for (let t = 0; t < TICKS; t++) {
      const s = sim.state;
      const evs = sim.update(1 / 60, emptyHumanIntent());
      const b = s.ball;
      const holderId = b.holderId;
      const holder = holderId === null ? undefined : s.players.find((p) => p.id === holderId);
      const team = holder ? holder.team : -1;
      scores.push([s.scores[0].goals * 6 + s.scores[0].behinds, s.scores[1].goals * 6 + s.scores[1].behinds]);
      bts.push(team === 0 || team === 1 ? team : -1);
      if (!(team === 0 || team === 1)) looseT = t;
      const row = (p: PlayerState, k: number) => rows.push({ f: featuresFor(p, sim), k, team: p.team, tick: t });
      for (const e of evs) {
        if (!holder) continue;
        if (e.type === 'mark') row(holder, K.MARK);
        else if (e.type === 'tackle') row(holder, K.CONTEST);
        else if (e.type === 'lastDisposal') {
          const dir = holder.team === 0 ? 1 : -1;
          const fwd = b.vx * dir;
          row(holder, fwd > 8 ? K.LEAD : K.OUTLET);
        } else if (e.type === 'smother' || e.type === 'touch') row(holder, K.SHORT);
      }
      if (holder && lastHolderTeam !== null && lastHolderTeam !== holder.team) {
        row(holder, t - looseT <= 2 ? K.CONTEST : K.SHAPE);
      }
      if (holder && t % 30 === 0) row(holder, K.SHAPE);
      if ((team === 0 || team === 1) && t % 12 === 0) {
        let best: PlayerState | null = null;
        let bestD = 1e9;
        for (const q of s.players) {
          if (q.team === team || q.onBench) continue;
          const d = Math.hypot(q.x - b.x, q.z - b.z);
          if (d < bestD) { bestD = d; best = q; }
        }
        if (best) row(best, K.COVER);
      }
      lastHolderTeam = team === 0 || team === 1 ? team : null;
    }
    for (const r of rows) {
      const t0 = r.tick;
      const t1 = t0 + HORIZON;
      if (t1 > TICKS) continue;
      const s0 = scores[t0][r.team];
      const s1 = scores[t1][r.team];
      let poss = 0;
      for (let p = t0; p < t1; p++) if (bts[p + 1] === r.team) poss++;
      const delta = Math.min(2, Math.max(0, s1 - s0));
      const v = 0.6 * (delta / 2) + 0.4 * (poss / HORIZON);
      lines.push(`{"f": [${r.f.join(', ')}], "k": ${r.k}, "v": ${v.toFixed(4)}}`);
    }
  }
  return lines.join('\n') + '\n';
}

describe('ai_outcome_collect (Aussie leg)', () => {
  it('produces deterministic outcome records and writes the full dataset on demand', () => {
    const smoke = collect(2);
    expect(smoke.split('\n').filter(Boolean).length).toBeGreaterThan(50);
    expect(collect(2)).toBe(smoke); // determinism
    for (const line of smoke.split('\n').filter(Boolean)) {
      const r = JSON.parse(line);
      expect(r.f).toHaveLength(12);
      expect(r.k).toBeGreaterThanOrEqual(0);
      expect(r.k).toBeLessThanOrEqual(6);
      expect(r.v).toBeGreaterThanOrEqual(0);
      expect(r.v).toBeLessThanOrEqual(1);
    }
    if (process.env.AI_OUTCOME_WRITE === '1') {
      const out = join(__dirname, 'data', 'ai_outcome_aussie.jsonl');
      writeFileSync(out, collect(MATCHES));
      expect(existsSync(out)).toBe(true);
    }
  }, 120_000);
});
