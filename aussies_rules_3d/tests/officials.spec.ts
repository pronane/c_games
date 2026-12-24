import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS, FIELD } from '../src/rules/types';
import { metresInside } from '../src/rules/field';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { BALL_UP, OfficialsPlan, THROW_IN } from '../src/render/officials';
import { lineAt } from '../src/rules/field';

const DT = 1 / 60;
const clips = JSON.parse(readFileSync(new URL('../public/assets/afl_moves.json', import.meta.url), 'utf8')).clips as
  { id: string; duration: number; signalFraction?: number; category: string }[];

function match(seed: number, seconds: number, each: (sim: MatchSim, plan: OfficialsPlan, events: { type: string }[]) => void) {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed });
  sim.attract = true;
  sim.start();
  const plan = new OfficialsPlan();
  for (let t = 0; t < seconds * 60; t++) {
    const events = sim.update(DT, emptyHumanIntent());
    plan.step(sim.state, sim.engine.restartIn, events, DT);
    each(sim, plan, events);
    for (const o of plan.all) if (o.signal) o.signal = null; // the drawing side clears a signal once it is played
  }
}

describe('umpires and bench staff', () => {
  it('has the throws timed as the shipped clips are', () => {
    for (const m of [BALL_UP, THROW_IN]) {
      const clip = clips.find((c) => c.id === m.clip)!;
      expect(clip.duration).toBeCloseTo(m.seconds, 1);
      expect(clip.signalFraction).toBe(m.release);
    }
  });

  it('puts an umpire on the ball for the centre ball-ups and most others', () => {
    let restarts = 0;
    let held = 0;
    let was = '';
    let holding = false;
    for (const seed of [11, 12, 13]) match(seed, 240, (sim, plan) => {
      const waiting = ['ballUp', 'centreBallUp', 'throwIn'].includes(sim.state.phase);
      if (waiting) {
        if (plan.holding) {
          holding = true;
          const { x, z } = plan.holding.body;
          // At a throw-in he is on the line, and the ball comes down well inside it.
          const reach = sim.state.phase === 'throwIn' ? 16 : 6;
          expect(Math.hypot(x - sim.state.restartX, z - sim.state.restartZ)).toBeLessThan(reach);
        }
      } else if (['ballUp', 'centreBallUp', 'throwIn'].includes(was)) {
        restarts++;
        if (holding) held++;
        else expect(was).not.toBe('centreBallUp');
        holding = false;
      }
      was = sim.state.phase;
    });
    expect(restarts).toBeGreaterThan(4);
    expect(held / restarts).toBeGreaterThan(0.6);
  });

  it('signals a goal and a behind at the right end', () => {
    let seen = 0;
    match(5, 240, (sim, plan, events) => {
      const score = events.find((e) => e.type === 'goal' || e.type === 'behind');
      if (!score) return;
      seen++;
      const umpire = plan.all.find((o) => o.role === 'goal' && o.signal)!;
      expect(umpire.signal).toBe(score.type === 'goal' ? 'ump_goal' : 'ump_behind');
      expect(Math.sign(umpire.body.x)).toBe(Math.sign(sim.state.ball.x));
    });
    expect(seen).toBeGreaterThan(0);
  });

  it('keeps everyone in his own part of the ground', () => {
    match(3, 90, (_sim, plan) => {
      for (const o of plan.all) {
        const { x, z } = o.body;
        expect(Number.isFinite(x + z + o.body.facing)).toBe(true);
        if (o.role === 'goal') expect(Math.abs(x)).toBeGreaterThan(FIELD.goalLineX + 0.5);
        if (o.role === 'boundary' || o.role === 'staff') expect(metresInside(x, z)).toBeLessThan(2);
        if (o.role === 'staff') expect(Math.abs(z)).toBeLessThan(lineAt(x) + 1.9); // in front of the ad boards
      }
    });
  });

  it('does not touch the match', () => {
    const run = (officials: boolean) => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed: 8 });
      sim.attract = true;
      sim.start();
      const plan = new OfficialsPlan();
      for (let t = 0; t < 1800; t++) {
        const events = sim.update(DT, emptyHumanIntent());
        if (officials) plan.step(sim.state, sim.engine.restartIn, events, DT);
      }
      return JSON.stringify(sim.state.players.map((p) => [p.x, p.z, p.facing])) + JSON.stringify(sim.state.ball);
    };
    expect(run(true)).toBe(run(false));
  });
});
