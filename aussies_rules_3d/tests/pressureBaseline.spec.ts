import { describe, it, expect } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { PRESSURE_FIXTURES, setupPressureFixture, pressureIntent } from '../src/sim/captureScenario';
import { BroadcastCamera } from '../src/render/camera';
import { contestContext } from '../src/render/contestContext';
import { TackleProbe } from '../src/sim/tackleProbe';

const create = () => { const s = new MatchSim({ ...AFL_SETTINGS, seed: 42 }); s.start(); return s; };

describe('pressure baseline fixtures', () => {
  for (const name of PRESSURE_FIXTURES) it(`${name} replays deterministic events and diagnostics`, () => {
    const run = () => {
      const s = create(); setupPressureFixture(s, name);
      const events: string[] = [];
      for (let tick = 0; tick < 180; tick++) {
        for (const e of s.update(1 / 60, pressureIntent(name, tick))) events.push(`${tick}:${e.type}:${e.text}`);
      }
      return { events, probe: s.tackleProbe.snapshot(), ball: { ...s.state.ball } };
    };
    const a = run(); expect(a).toEqual(run());
    if (name === 'pressure-tackle') {
      expect(a.probe.counts.attempt).toBeGreaterThan(0);
      expect(a.probe.counts.contact).toBeGreaterThan(0);
    }
    if (name === 'pressure-kick') expect(a.events.some(e => e.endsWith(':stat:kick'))).toBe(true);
    if (name === 'pressure-handball') expect(a.events.some(e => e.endsWith(':stat:handball'))).toBe(true);
  });
  it('distinguishes human no-button, out-of-range, cooldown and protected samples', () => {
    const s = create(); setupPressureFixture(s, 'pressure-tackle');
    s.update(1 / 60, emptyHumanIntent());
    expect(s.tackleProbe.counts.buttonNotPressed).toBeGreaterThan(0);
    const carrierId = s.state.ball.holderId;
    const button = s.tackleProbe.snapshot().decisions.filter(d => d.stage === 'buttonNotPressed');
    expect(button.length).toBeGreaterThan(0);
    expect(button.every(d => d.tackler === s.controlledId && d.carrier === carrierId && Number.isFinite(d.distance))).toBe(true);
    const human = s.controlled()!;
    human.tackleCooldown = 1;
    s.update(1 / 60, emptyHumanIntent());
    expect(s.tackleProbe.counts.cooldown).toBeGreaterThan(0);
    expect(s.tackleProbe.snapshot().decisions.some(d => d.stage === 'cooldown' && d.tackler === human.id && d.carrier === carrierId)).toBe(true);
    expect(s.tackleProbe.snapshot().decisions.filter(d => d.stage === 'outOfRange').every(d => d.distance !== null && d.distance > 0 && d.tackler !== d.carrier)).toBe(true);
    expect(s.tackleProbe.counts.outOfRange).toBeGreaterThan(0);
    const decisionCount = s.tackleProbe.snapshot().decisions.length;
    s.state.phase = 'freeKick';
    s.update(1 / 60, emptyHumanIntent());
    expect(s.tackleProbe.counts.protected).toBeGreaterThan(0);
    expect(s.tackleProbe.snapshot().decisions).toHaveLength(decisionCount);
  });
  it('keeps bounded diagnostic copies', () => {
    const p = new TackleProbe();
    for (let i = 0; i < 100; i++) p.record('attempt', i, 1, 2);
    expect(p.recent).toHaveLength(32);
    const snap = p.snapshot(); snap.counts.attempt = -1; snap.recent[0].tackler = -1;
    expect(p.counts.attempt).toBe(100); expect(p.recent[0].tackler).not.toBe(-1);
  });
});

describe('contest composition matrix (geometry, not visual acceptance)', () => {
  for (const aspect of [16 / 9, 4 / 3])
  for (const [x, z] of [[0, 0], [-68, 50], [68, -50], [-68, -50], [68, 50]]) {
    it(`fits readable nearby context at ${x},${z}, aspect=${aspect}`, () => {
      const s = create(); setupPressureFixture(s, 'pressure-kick');
      // Shift the whole isolated fixture, preserving local relative positions.
      for (const p of s.state.players) { p.x += x; p.z += z; }
      Object.assign(s.state.ball, { x, z, y: 1 });
      const camera = new PerspectiveCamera(46, aspect, 0.5, 1600);
      const rig = new BroadcastCamera(camera);
      for (let i = 0; i < 240; i++) rig.update(1 / 60, s.state);
      const ball = new Vector3(x, 1, z).project(camera);
      expect(Math.abs(ball.x)).toBeLessThan(0.78);
      expect(Math.abs(ball.y)).toBeLessThan(0.78);
      expect(rig.diagnostics.contextPlayers).toBeGreaterThan(0);
      expect(rig.diagnostics.contextVisible).toBe(rig.diagnostics.contextPlayers);
      expect(rig.diagnostics.landingVisible).toBe(true);
      expect(contestContext(s.state).players.length).toBeLessThanOrEqual(4);
      // Projected-size regression only; continuous visual review is still required.
      const feet = new Vector3(x, 0, z).project(camera);
      const head = new Vector3(x, 1.8, z).project(camera);
      const heightPx = Math.hypot((head.x - feet.x) * aspect, head.y - feet.y) * 720 / 2;
      expect(heightPx).toBeGreaterThan(24);
      expect(camera.position.z).toBeGreaterThan(60);
    });
  }
});
