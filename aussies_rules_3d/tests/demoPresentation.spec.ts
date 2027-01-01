import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { PerspectiveCamera, Vector3 } from 'three';
import { demoPresentationMode } from '../src/render/demoPresentation';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { BroadcastCamera } from '../src/render/camera';

const read = (rel: string) =>
  readFileSync(fileURLToPath(new URL(rel, import.meta.url)), 'utf8');

describe('default AI-vs-AI demo presentation (#1032)', () => {
  it('uses the live-match spectator camera unless attract is explicit', () => {
    expect(demoPresentationMode({ attractQuery: false, abManualAttractCapture: false })).toBe('spectator');
    expect(demoPresentationMode({ attractQuery: true, abManualAttractCapture: false })).toBe('attract');
    expect(demoPresentationMode({ attractQuery: false, abManualAttractCapture: true })).toBe('attract');
  });

  it('title menu offers Watch Demo and Stadium Attract, and default boot is not fly-around', () => {
    const html = read('../index.html');
    expect(html).toContain('id="btn-watch"');
    expect(html).toContain('id="btn-attract"');
    const main = read('../src/main.ts');
    expect(main).toContain("demoPresentationMode");
    expect(main).toContain("AB_PARAMS?.get('attract') === '1'");
    expect(main).toMatch(/syncPlayerViews\(\s*this\.demoViews[\s\S]*?false,\s*-1,\s*false/);
  });
});

describe('spectator celebration does not cut the camera (#1032/#491)', () => {
  it.each([20261030, 1])('seed %s keeps celebration steps under 2.09 m unless the ball is restarted', (seed) => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 300 }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const camera = new PerspectiveCamera(38, 16 / 9, 0.5, 1600);
    const rig = new BroadcastCamera(camera);
    let last: Vector3 | null = null;
    let lastBall: { x: number; z: number } | null = null;
    let maxStep = 0;
    let celebrations = 0;
    for (let tick = 0; tick < 3600; tick++) {
      sim.update(1 / 60, emptyHumanIntent());
      rig.updateSpectator(1 / 60, sim.state, 'auto');
      const b = sim.state.ball;
      const restarted = !!lastBall && Math.hypot(b.x - lastBall.x, b.z - lastBall.z) > 20;
      if (sim.state.phase === 'scoreCelebration') celebrations++;
      if (last && !restarted) maxStep = Math.max(maxStep, camera.position.distanceTo(last));
      last = camera.position.clone();
      lastBall = { x: b.x, z: b.z };
    }
    expect(celebrations).toBeGreaterThan(30);
    expect(maxStep).toBeLessThan(2.09);
  }, 30000);
});
