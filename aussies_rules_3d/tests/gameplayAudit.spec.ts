import { it, expect } from 'vitest';
import { mkdirSync, writeFileSync } from 'node:fs';
import { MatchSim } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { captureIntent } from '../src/sim/captureScenario';

it('audits seeded gameplay flow without treating aggregate numbers as visual acceptance', () => {
  const reports = [];
  for (const seed of [11, 42, 123]) {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 300 }); sim.start();
    const reasons: Record<string, number> = {};
    const possessionTimeline: { tick: number; before: unknown; after: unknown; events: unknown; commitments: unknown }[] = [];
    const ballState = () => ({mode: sim.state.ball.mode, holderId: sim.state.ball.holderId, phase: sim.state.phase});
    let crowd = 0, crowdSamples = 0, backwards = 0, runningSamples = 0;
    for (let tick = 0; tick < 3600; tick++) {
      const before = ballState();
      const events = sim.update(1 / 60, captureIntent(tick));
      const after = ballState();
      const commitmentsNow = sim.tackleProbe.snapshot().commitments.filter(row => row.tick === tick + 1);
      if (JSON.stringify(before) !== JSON.stringify(after) || commitmentsNow.length)
        possessionTimeline.push({tick: tick + 1, before, after, events: events.map(e => ({...e})), commitments: commitmentsNow});
      for (const event of events) {
        const key = `${event.type}:${event.text ?? ''}`;
        reasons[key] = (reasons[key] ?? 0) + 1;
      }
      if (tick % 30 === 0) {
        const b = sim.state.ball;
        if (sim.state.phase === 'live') {
          crowd += sim.state.players.filter(p => !p.onBench && Math.hypot(p.x - b.x, p.z - b.z) < 5).length;
          crowdSamples++;
        }
        for (const p of sim.state.players) {
          if (p.onBench || Math.hypot(p.vx, p.vz) < 3) continue;
          runningSamples++;
          if (p.vx * Math.cos(p.facing) + p.vz * Math.sin(p.facing) < 0) backwards++;
        }
      }
    }
    expect(sim.tackleProbe.updateTick).toBe(3600);
    const commitments = sim.tackleProbe.snapshot().commitments;
    expect(commitments.every((row, i) => row.tick > 0 && (i === 0 || row.tick >= commitments[i - 1].tick))).toBe(true);
    // Every reset row in commitments must correspond to a matching state/event transition at that tick.
    const resets = commitments.filter(row => row.reason !== 'accumulate');
    for (const row of resets) {
      const timelineRow = possessionTimeline.find(t => t.tick === row.tick);
      expect(timelineRow).toBeDefined();
      expect(timelineRow!.commitments).toContainEqual(row);
    }
    if (seed === 42) {
      expect(commitments.length).toBeGreaterThan(0);
      expect(resets.some(row => row.reason === 'noCarrier' || row.reason === 'attempt')).toBe(true);
    }
    expect(Object.keys(reasons).length).toBeGreaterThan(0);
    expect(sim.diagnostics.liveSeconds).toBeGreaterThan(0);
    reports.push({ seed, simulatedSeconds: 60, diagnostics: sim.diagnostics, tackleFunnel: sim.tackleProbe.snapshot(), possessionTimeline,
      meanLiveCrowd5: crowd / Math.max(1, crowdSamples), backwards, runningSamples, events: reasons });
  }
  mkdirSync('build/gameplay-audit', { recursive: true });
  writeFileSync('build/gameplay-audit/simulation.json', JSON.stringify(reports, null, 2));
}, 20000);
