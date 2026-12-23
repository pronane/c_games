import { expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';

/**
 * The shape of a real game. Bands sit round the AFL 2026 season totals (afltables.com): 1.37 kicks to a
 * handball, 0.43 marks a kick, 0.16 tackles and 0.05 free kicks a disposal.
 */
it('plays in the proportions of a real game, without two men trading tackles', () => {
  const n = { kick: 0, handball: 0, mark: 0, markEvents: 0, tackle: 0, free: 0, traded: 0 };
  for (let seed = 1; seed <= 12; seed++) {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const recent: { t: number; tackler: number; carrier: number }[] = [];
    let t = 0;
    const onTackle = sim.engine.onTackle.bind(sim.engine);
    sim.engine.onTackle = (tackler, carrier, ctx) => {
      n.tackle++;
      if (recent.some((k) => t - k.t < 8 && k.tackler === carrier && k.carrier === tackler)) n.traded++;
      recent.push({ t, tackler, carrier });
      onTackle(tackler, carrier, ctx);
    };
    for (let i = 0; i < 300 * 60; i++) {
      t = i / 60;
      for (const e of sim.update(1 / 60, emptyHumanIntent())) {
        if (e.type === 'stat' && e.text === 'kick') n.kick++;
        else if (e.type === 'stat' && e.text === 'handball') n.handball++;
        else if (e.type === 'mark') n.markEvents++;
        else if (e.type === 'freeKick') { if (sim.state.freeKick?.isMark) n.mark++; else n.free++; }
      }
    }
  }
  expect(n.markEvents).toBe(n.mark); // each mark is announced once
  const disposals = n.kick + n.handball;
  expect(n.traded / n.tackle).toBeLessThan(0.02);
  expect(n.kick / n.handball).toBeGreaterThan(1.1);
  expect(n.kick / n.handball).toBeLessThan(1.7);
  expect(n.mark / n.kick).toBeGreaterThan(0.28);
  expect(n.mark / n.kick).toBeLessThan(0.5);
  expect(n.tackle / disposals).toBeGreaterThan(0.1);
  expect(n.tackle / disposals).toBeLessThan(0.2);
  expect(n.free / disposals).toBeLessThan(0.07);
}, 120_000);
