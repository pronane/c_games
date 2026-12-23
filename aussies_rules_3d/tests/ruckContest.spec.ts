import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { LEAP_S, TAP_Y, secondsToTap } from '../src/sim/ruckContest';
import { RUCK_CLIP } from '../src/motion/ownedClips';

const DT = 1 / 60;
const start = (seed: number, attract = true) => {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed });
  sim.attract = attract;
  sim.start();
  return sim;
};

describe('ruck contests', () => {
  it('has two men leap for nearly every ball-up, and one of them gets a hand to it', () => {
    let contests = 0, both = 0, taps = 0;
    const won = [0, 0];
    for (let seed = 1; seed <= 5; seed++) {
      const sim = start(seed);
      let on = false;
      let before = 0;
      const leaps = () => sim.state.players.reduce((n, p) => n + (p.leaps ?? 0), 0);
      for (let t = 0; t < 300 * 60; t++) {
        const events = sim.update(DT, emptyHumanIntent());
        if (sim.ruck.on && !on) { contests++; before = leaps(); }
        if (!sim.ruck.on && on) {
          if (leaps() - before === 2) both++;
          const tap = events.find((e) => e.type === 'stat' && e.text === 'hitout');
          if (tap) { taps++; won[sim.state.players.find((p) => p.id === tap.playerId)!.team]++; }
          expect(sim.state.nominatedRucks).toEqual([null, null]);
        }
        on = sim.ruck.on;
      }
    }
    expect(contests).toBeGreaterThan(25);
    expect(both / contests).toBeGreaterThan(0.85);
    expect(taps / contests).toBeGreaterThan(0.85);
    expect(Math.min(...won) / taps).toBeGreaterThan(0.25);
  }, 60_000);

  it('is over in a few seconds, with nobody taking the ball out of the throw', () => {
    const sim = start(2);
    let held = 0;
    for (let t = 0; t < 240 * 60; t++) {
      sim.update(DT, emptyHumanIntent());
      held = sim.ruck.on ? held + 1 : 0;
      expect(held / 60).toBeLessThan(4);
      if (sim.ruck.ballInTheAir) expect(sim.state.ball.mode).toBe('loose');
    }
  });

  it('gives the player his ruckman, and timing the leap wins more taps than getting it wrong', () => {
    const wins = (error: number) => {
      let n = 0;
      for (let seed = 1; seed <= 60; seed++) {
        const sim = start(seed, false);
        for (let t = 0; t < 400; t++) {
          const h = emptyHumanIntent();
          if (sim.ruck.on) expect(sim.controlled()?.role).toBe('ruck');
          h.tackle = sim.ruck.ballInTheAir && sim.state.ball.vy < 6 && secondsToTap(sim.state.ball) <= LEAP_S + error;
          const tap = sim.update(DT, h).find((e) => e.text === 'hitout');
          if (!tap) continue;
          if (sim.state.players.find((p) => p.id === tap.playerId)!.team === sim.humanTeam) n++;
          break;
        }
      }
      return n;
    };
    expect(wins(0.02)).toBeGreaterThan(wins(0.4) + 12);
  }, 60_000);

  it('taps the ball the way the player points', () => {
    const sim = start(4, false);
    const h = { ...emptyHumanIntent(), moveZ: 1 };
    for (let t = 0; t < 400; t++) {
      const tap = sim.update(DT, h).find((e) => e.text === 'hitout');
      if (!tap) continue;
      expect(sim.state.ball.y).toBeCloseTo(TAP_Y, 0);
      if (sim.state.players.find((p) => p.id === tap.playerId)!.team === sim.humanTeam) expect(sim.state.ball.vz).toBeGreaterThan(0);
      return;
    }
    throw new Error('no tap');
  });

  it('has the hand up in the clip when the ball gets there', () => {
    const clips = JSON.parse(readFileSync(new URL('../public/assets/afl_moves.json', import.meta.url), 'utf8')).clips as
      { id: string; duration: number; contactFraction: number }[];
    const c = clips.find((m) => m.id === RUCK_CLIP)!;
    expect(c.contactFraction * c.duration).toBeCloseTo(LEAP_S, 1);
  });
});
