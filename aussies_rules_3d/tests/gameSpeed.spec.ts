import { describe, expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { sportsSimFrame } from '../src/sim/fixedStep';
import { GAME_SPEEDS, gameSpeed } from '../src/sim/gameSpeed';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

describe('game speed', () => {
  it('is real time unless asked otherwise', () => {
    expect(gameSpeed(undefined)).toBe(1);
    expect(gameSpeed('nonsense')).toBe(1);
    expect(gameSpeed('normal')).toBe(1);
    expect(gameSpeed('fast')).toBe(1.25);
    expect(gameSpeed('faster')).toBe(1.5);
  });

  it.each([60, 120, 144])('draws a runner moving evenly at every speed on a %s Hz screen', (hz) => {
    for (const speed of Object.values(GAME_SPEEDS)) {
      let accumulator = 0;
      let x = 0;
      let last = 0;
      const steps: number[] = [];
      for (let frame = 0; frame < hz; frame++) {
        const budget = sportsSimFrame(accumulator, speed / hz, false);
        accumulator = budget.accumulator;
        x += budget.steps * 8 / 60;
        const drawn = x + 8 * accumulator;
        if (frame) steps.push(drawn - last);
        last = drawn;
      }
      expect(Math.max(...steps) - Math.min(...steps)).toBeLessThan(0.001);
      expect(steps[5]).toBeCloseTo(8 * speed / hz, 5);
    }
  });

  it('plays the same match whatever the speed', () => {
    const play = (speed: number) => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed: 9 });
      sim.attract = true;
      sim.start();
      let accumulator = 0;
      for (let ticks = 0; ticks < 1500;) {
        const budget = sportsSimFrame(accumulator, speed / 60, false);
        accumulator = budget.accumulator;
        for (let i = 0; i < budget.steps && ticks < 1500; i++, ticks++) sim.update(1 / 60, emptyHumanIntent());
      }
      return JSON.stringify(sim.state.players.map((p) => [p.x, p.z])) + JSON.stringify(sim.state.ball);
    };
    expect(play(1.25)).toBe(play(1));
  });
});
