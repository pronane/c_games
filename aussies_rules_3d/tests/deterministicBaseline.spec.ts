import { mkdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createHash } from 'node:crypto';
import { expect, it } from 'vitest';
import { AFL_SETTINGS } from '../src/rules/types';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { captureIntent, PRESSURE_FIXTURES, pressureIntent, setupPressureFixture } from '../src/sim/captureScenario';

for (const scenario of ['open-play', 'short-match', ...PRESSURE_FIXTURES] as const) {
  it(`repeats the seeded ${scenario} trace`, () => {
    const settings = { ...AFL_SETTINGS, seed: 11, quarterSeconds: scenario === 'short-match' ? 5 : 20 };
    const execute = () => {
      const sim = new MatchSim(settings, 'afl', 0);
      sim.start();
      const pressure = scenario !== 'open-play' && scenario !== 'short-match';
      if (pressure) setupPressureFixture(sim, scenario);
      const rows = [JSON.stringify({ schema: 'afl-trace-v1', scenario, hz: 60, settings })];
      const observed = new Set<string>();
      for (let tick = 0; tick < (pressure ? 180 : 3600); tick++) {
        const input = pressure ? pressureIntent(scenario, tick) :
          scenario === 'short-match' ? emptyHumanIntent() : captureIntent(tick);
        const events = sim.update(1 / 60, input);
        for (const event of events) observed.add(event.type);
        const { phase, ball, clock, players, scores, freeKick } = sim.state;
        expect(players.filter(p => !p.onBench)).toHaveLength(36);
        rows.push(JSON.stringify({ tick, input, events, phase, ball, clock, players, scores, freeKick }));
        if (phase === 'matchEnd') break;
      }
      if (scenario === 'short-match') expect(observed.has('matchEnd')).toBe(true);
      return rows;
    };
    const reference = execute();
    for (let run = 2; run <= 10; run++) {
      const actual = execute();
      const mismatch = reference.findIndex((row, i) => actual[i] !== row);
      expect(mismatch, `run ${run}, first divergent row (0=metadata)`).toBe(-1);
      expect(actual.length).toBe(reference.length);
    }
    if (process.env.TRACE_DIR) {
      const trace = `${reference.join('\n')}\n`;
      mkdirSync(process.env.TRACE_DIR, { recursive: true });
      writeFileSync(join(process.env.TRACE_DIR, `afl-${scenario}.jsonl`), trace);
      console.log(`${scenario}: ${reference.length - 1} ticks, ${createHash('sha256').update(trace).digest('hex')}`);
    }
  }, 30_000);
}
