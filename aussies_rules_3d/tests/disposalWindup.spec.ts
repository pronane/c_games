import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AI_DISPOSAL_WINDUP_S, AFL_SETTINGS } from '../src/rules/types';
import { pickDisposalTiming } from '../src/render/players';
import { MotionDatabase, MotionEngine, initialMotionState, parseClipManifest } from '../src/motion';

function loadEngine(): MotionEngine {
  const clips = parseClipManifest(JSON.parse(readFileSync(resolve('public/assets/afl_motion.json'), 'utf8')));
  const db = MotionDatabase.parse(JSON.parse(readFileSync(resolve('public/assets/afl_motion_features.json'), 'utf8')));
  const engine = new MotionEngine();
  engine.loadClips(clips);
  engine.database = db;
  return engine;
}

describe('AI disposal wind-up and contact-frame alignment (#692)', () => {
  it('winds up AI kicks over 0.28s before releasing the ball', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    sim.state.phase = 'live';
    const carrier = sim.state.players.find(p => p.team === 1 && !p.onBench)!;
    const teammate = sim.state.players.find(p => p.team === 1 && p.id !== carrier.id && !p.onBench)!;
    for (const p of sim.state.players) {
      p.x = p.team === 1 ? -40 : -80;
      p.z = 35 + (p.id % 6) * 3;
      p.vx = p.vz = 0;
    }
    carrier.x = 0; carrier.z = 0; carrier.facing = Math.PI;
    teammate.x = -32; teammate.z = 0;
    sim.engine.giveBallTo(carrier.id);

    // Advance past liveTime > 0.45 so kick intent is eligible, then wind-up completes.
    let startedWindup = false;
    let releasedTick = -1;
    let windupTicks = 0;
    for (let tick = 0; tick < 150; tick++) {
      const events = sim.update(1 / 60, emptyHumanIntent());
      if (carrier.disposalWindup) {
        startedWindup = true;
        windupTicks++;
        expect(sim.state.ball.mode).toBe('held');
        expect(sim.state.ball.holderId).toBe(carrier.id);
        expect(carrier.disposalWindup.duration).toBeCloseTo(AI_DISPOSAL_WINDUP_S.kick, 5);
        const timing = pickDisposalTiming(carrier, sim.state.ball, false);
        expect(timing.intent).toBe('shoot');
        expect(timing.secondsUntilContact).toBeGreaterThan(0);
      }
      if (events.some(e => e.type === 'stat' && e.playerId === carrier.id && e.text === 'kick')) {
        releasedTick = tick;
        break;
      }
    }
    expect(startedWindup).toBe(true);
    expect(windupTicks).toBeGreaterThanOrEqual(15);
    expect(releasedTick).toBeGreaterThan(0);
    expect(carrier.disposalWindup).toBeNull();
    expect(sim.state.ball.mode).toBe('loose');
  });

  it('winds up AI handballs over 0.22s and cancels cleanly if tackled mid-windup', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 7 });
    sim.start();
    sim.state.phase = 'live';
    const carrier = sim.state.players.find(p => p.team === 1 && !p.onBench)!;
    const defender = sim.state.players.find(p => p.team === 0 && !p.onBench && p.id !== sim.controlledId)!;
    sim.engine.giveBallTo(carrier.id);
    carrier.disposalWindup = {
      kind: 'handball',
      remaining: AI_DISPOSAL_WINDUP_S.handball,
      duration: AI_DISPOSAL_WINDUP_S.handball,
      aimX: -1,
      aimZ: 0,
      power: 0.6,
    };
    expect(pickDisposalTiming(carrier, sim.state.ball, false)).toEqual({
      intent: 'pass',
      secondsUntilContact: AI_DISPOSAL_WINDUP_S.handball,
    });

    // Simulate tackle stripping possession mid-windup.
    sim.engine.onTackle(defender.id, carrier.id, {
      priorOpportunity: true,
      highContact: false,
      backContact: false,
      incorrectDisposal: false,
      attemptedDisposal: false,
      ballSpilledFree: true,
    });
    const events = sim.update(1 / 60, emptyHumanIntent());
    expect(carrier.disposalWindup).toBeNull();
    expect(events.some(e => e.type === 'stat' && e.playerId === carrier.id && (e.text === 'kick' || e.text === 'handball'))).toBe(false);
  });

  it('converges MotionEngine clip phase onto contactFraction across the wind-up', () => {
    const engine = loadEngine();
    const state = initialMotionState(1);
    const dt = 1 / 60;
    const total = AI_DISPOSAL_WINDUP_S.kick;
    let remaining = total;
    let sawContact = false;
    while (remaining > 0) {
      engine.update(state, 2.0, 0, 'Possessed', 'shoot', dt, Math.max(0.01, remaining));
      if (state.contactCrossed) sawContact = true;
      remaining -= dt;
    }
    const clip = engine.tryGetClip(state.renderClipId);
    expect(clip).not.toBeNull();
    expect(clip!.category).toBe('Kick');
    expect(clip!.contactFraction).toBeGreaterThan(0);
    expect(sawContact || Math.abs(state.renderPhase - clip!.contactFraction) < 0.08).toBe(true);
  });
});
