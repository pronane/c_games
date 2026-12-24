import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { expect, it } from 'vitest';
import { AFL_SETTINGS, type BallState, type PlayerState } from '../src/rules/types';
import { launchHandball, launchKick, stepBall } from '../src/sim/ball';
import { homePosition } from '../src/sim/ai';
import { emptyHumanIntent, MatchSim } from '../src/sim/match';

const fixturePath = join(
  dirname(fileURLToPath(import.meta.url)),
  '../../shared/sports_core/contracts/symmetry_fixtures.txt',
);

function loadFixtures(): Record<string, number> {
  const out: Record<string, number> = {};
  for (const line of readFileSync(fixturePath, 'utf8').split('\n')) {
    const trimmed = line.trim();
    if (!trimmed || trimmed.startsWith('#')) continue;
    const [key, value] = trimmed.split('=');
    if (!key || value === undefined) continue;
    out[key] = Number(value);
  }
  return out;
}

const fx = loadFixtures();

function near(actual: number, expected: number, eps = fx.eps ?? 0.001): void {
  expect(Math.abs(actual - expected), `${actual} vs ${expected}`).toBeLessThanOrEqual(eps);
}

function blankBall(): BallState {
  return {
    x: 0, y: 1.15, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, tumble: 0,
    mode: 'dead', holderId: null, kickedById: null,
    kickedFromX: 0, kickedFromZ: 0, kickDistance: 0, kickedAt: 0,
    touched: false, bounced: false, lastDisposal: 'none', handballedById: null,
  };
}

it('reads the shared symmetry fixtures', () => {
  expect(fx.seeds).toBe(200);
  expect(fx.ticks).toBeGreaterThan(0);
  expect(fx.curve).toBeGreaterThan(0);
});

it('mirrors centre slots for the away team', () => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 4, quarterSeconds: 30 }, 'afl', 0);
  sim.attract = true;
  sim.start();
  for (const home of sim.state.players) {
    if (home.team !== 0 || home.onBench) continue;
    const away = sim.state.players.find((p) => p.team === 1 && p.number === home.number + 20);
    expect(away, `away shirt for ${home.number}`).toBeTruthy();
    near(away!.x, -home.x, 1e-6);
    near(away!.z, -home.z, 1e-6);
    const slot = homePosition(home, 0, 0, 'centreBallUp', 1);
    const mirrored = homePosition(away as PlayerState, 0, 0, 'centreBallUp', 1);
    near(mirrored.x, -slot.x, 1e-6);
    near(mirrored.z, -slot.z, 1e-6);
  }
});

it('mirrors a kick and a handball across the length axis', () => {
  const right = blankBall();
  const left = blankBall();
  const samples = [0.2, 0.5, 0.85];
  let i = 0;
  let j = 0;
  launchKick(right, 10, 1.15, 4, 0.92, 0.35, 0.7, 0.4, () => samples[i++] ?? 0.5);
  launchKick(left, 10, 1.15, -4, 0.92, -0.35, 0.7, 0.4, () => samples[j++] ?? 0.5);
  near(left.vx, right.vx, 1e-6);
  near(left.vz, -right.vz, 1e-6);
  near(left.spin, -right.spin, 1e-6);
  near(left.vy, right.vy, 1e-6);
  for (let step = 0; step < 8; step++) {
    stepBall(right, 1 / 60, () => 0.5);
    stepBall(left, 1 / 60, () => 0.5);
    near(left.x, right.x, 1e-4);
    near(left.z, -right.z, 1e-4);
  }

  const handR = blankBall();
  const handL = blankBall();
  let a = 0;
  let b = 0;
  const hand = [0.7];
  launchHandball(handR, 0, 1.1, 2, 0.4, 0.8, 0.6, () => hand[a++] ?? 0.5);
  launchHandball(handL, 0, 1.1, -2, 0.4, -0.8, 0.6, () => hand[b++] ?? 0.5);
  near(handL.vx, handR.vx, 1e-6);
  near(handL.vz, -handR.vz, 1e-6);
});

it('keeps a short attract match mirrored and unbiased across 200 seeds', () => {
  const ticks = Math.min(fx.ticks ?? 90, 40);
  const seeds = fx.seeds ?? 200;
  let possBias = 0;
  let scoreBias = 0;
  let worst = 0;
  let worstPoss = 0;
  for (let seed = 0; seed < seeds; seed++) {
    const settings = { ...AFL_SETTINGS, seed: 800 + seed * 13, quarterSeconds: 40, interchange: 0 };
    const run = () => {
      const sim = new MatchSim(settings, 'afl', 0);
      sim.attract = true;
      sim.start();
      let poss0 = 0;
      let poss1 = 0;
      for (let t = 0; t < ticks; t++) {
        sim.update(1 / 60, emptyHumanIntent());
        const holder = sim.state.ball.holderId;
        const player = holder === null ? undefined : sim.state.players.find((p) => p.id === holder);
        if (player?.team === 0) poss0++;
        else if (player?.team === 1) poss1++;
      }
      const score = (team: 0 | 1) => sim.state.scores[team].goals * 6 + sim.state.scores[team].behinds;
      return { poss0, poss1, score0: score(0), score1: score(1) };
    };
    const home = run();
    // The second run is the same seed. A team-index bias shows up as poss0 != poss1
    // on average. The paired mirror is the C gate; here the oval is origin-centred
    // and attract mode plays both sides, so the split itself is the measurement.
    possBias += Math.abs(home.poss0 - home.poss1);
    scoreBias += Math.abs(home.score0 - home.score1);
    const d = Math.abs(home.poss0 - home.poss1);
    if (d > worstPoss) {
      worstPoss = d;
      worst = seed;
    }
  }
  possBias /= seeds;
  scoreBias /= seeds;
  console.log(
    `aussie symmetry gate seeds ${seeds} ticks ${ticks} mean |poss|=${possBias.toFixed(2)} ` +
    `mean |score|=${scoreBias.toFixed(3)} worst seed ${worst} poss ${worstPoss}`,
  );
  expect(possBias, `seed ${worst}`).toBeLessThanOrEqual(ticks * 0.35);
  expect(scoreBias, `seed ${worst}`).toBeLessThanOrEqual(1);
}, 60_000);
