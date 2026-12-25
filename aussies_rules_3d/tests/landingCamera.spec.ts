import { beforeAll, describe, expect, it } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { loadStadiumGeometry } from './stadiumGeometry';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { BroadcastCamera, VIEW_ORDER, type ViewName } from '../src/render/camera';
import { contestContext } from '../src/render/contestContext';
import { createStadiumCutaway } from '../src/render/stadiumCutaway';

/**
 * #672 and #491: when a kick rises past head height the place it will land becomes the contest, up to
 * 60 m away in one tick. The camera used to jump with it: 58 m in one frame in the chase, aerial and
 * tactical views, and 50 degrees of lens in the television one.
 */
const MAX_STEP = 2.09; // metres a frame, the limit #491 set
let cutaway: ReturnType<typeof createStadiumCutaway>;
beforeAll(async () => { cutaway = createStadiumCutaway((await loadStadiumGeometry()).scene); });

function watch(view: ViewName, seed: number, seconds: number) {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed, quarterSeconds: 300 }, 'afl', 0);
  sim.attract = true;
  sim.start();
  const camera = new PerspectiveCamera(46, 16 / 9, 0.5, 1600);
  const rig = new BroadcastCamera(camera);
  rig.beginMatch();
  rig.view = view;
  const seen = { landings: 0, step: 0, lens: 1, ballOut: 0, behindStand: 0, samples: 0 };
  let last: { pos: Vector3; fov: number; ball: Vector3; anchor: { x: number; z: number } } | null = null;
  for (let tick = 0; tick < seconds * 60; tick++) {
    sim.update(1 / 60, emptyHumanIntent());
    const s = sim.state;
    const b = s.ball;
    const mine = s.players.filter((p) => !p.onBench && p.team === 0)
      .sort((p, q) => Math.hypot(p.x - b.x, p.z - b.z) - Math.hypot(q.x - b.x, q.z - b.z))[0];
    rig.update(1 / 60, s, { x: mine.x, y: 1, z: mine.z });
    const ball = new Vector3(b.x, Math.max(b.y, 0.15), b.z);
    const at = ball.clone().project(camera);
    if (Math.abs(at.x) > 0.8 || Math.abs(at.y) > 0.8 || at.z > 1) seen.ballOut++;
    const anchor = contestContext(s).anchor;
    const moved = !last || Math.hypot(last.ball.x - b.x, last.ball.z - b.z) > 3; // put somewhere else for a restart
    if (last && !moved) {
      if (Math.hypot(anchor.x - last.anchor.x, anchor.z - last.anchor.z) > 20) seen.landings++;
      seen.step = Math.max(seen.step, camera.position.distanceTo(last.pos));
      seen.lens = Math.max(seen.lens, camera.fov / last.fov);
    }
    if (tick % 45 === 0) {
      seen.samples++;
      if (cutaway(camera, [ball]).some((part) => !/^(Goal|Behind)Post|^Flag/.test(part))) seen.behindStand++;
    }
    last = { pos: camera.position.clone(), fov: camera.fov, ball, anchor };
  }
  return seen;
}

describe('the camera when a long kick goes up', () => {
  it.each(VIEW_ORDER)('%s: does not jump, keeps the ball, and is never behind a stand', (view) => {
    for (const seed of [1, 3]) {
      const seen = watch(view, seed, 150);
      expect(seen.landings).toBeGreaterThan(3); // the case is really there
      expect(seen.step).toBeLessThan(MAX_STEP);
      expect(seen.lens).toBeLessThan(1.35);
      expect(seen.ballOut).toBe(0);
      expect(seen.behindStand).toBe(0);
      console.log(JSON.stringify({ view, seed, ...seen }));
    }
  }, 60000);
});
