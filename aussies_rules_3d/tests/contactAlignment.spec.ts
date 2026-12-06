import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import * as THREE from 'three';
import {
  MotionDatabase,
  MotionEngine,
  amActionTime,
  computeReleasePhase,
  computeWindupEntryPhase,
  effectiveContactFraction,
  parseClipManifest,
} from '../src/motion';
import { MotionBinding, type MotionAssets } from '../src/render/motionBinding';
import { pickApproachTiming, pickDisposalTiming } from '../src/render/players';
import { ReleaseVisual, RELEASE_VISUAL_MAX_DISTANCE_M } from '../src/render/releaseVisual';
import { MatchSim } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';

function loadAssets(): MotionAssets {
  const clips = parseClipManifest(JSON.parse(readFileSync(resolve('public/assets/afl_motion.json'), 'utf8')));
  const database = MotionDatabase.parse(JSON.parse(readFileSync(resolve('public/assets/afl_motion_features.json'), 'utf8')));
  const engine = new MotionEngine();
  engine.loadClips(clips);
  engine.database = database;
  return { engine, meta: new Map(clips.map(c => [c.id, c])) };
}

function makeFakeGltf(clipNames: string[]): import('three/addons/loaders/GLTFLoader.js').GLTF {
  const root = new THREE.Group();
  const track = new THREE.VectorKeyframeTrack('.position', [0, 1], [0, 0, 0, 0, 0, 0]);
  const animations = clipNames.map(name => new THREE.AnimationClip(name, 1, [track]));
  return { scene: root, scenes: [root], animations, cameras: [], asset: {}, parser: {} as never, userData: {} };
}

describe('contact-phase alignment (#675 / #692)', () => {
  it('mirrors shared/arena_motion am_action_time across wind-up and follow-through', () => {
    expect(amActionTime(0, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeCloseTo(0.85, 5);
    expect(amActionTime(0.14, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeCloseTo(1.015, 5);
    expect(amActionTime(0.28, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeCloseTo(1.18, 5);
    expect(amActionTime(1.28, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeCloseTo(2.18, 5);
    expect(amActionTime(5.0, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeCloseTo(2.467, 5);
    expect(amActionTime(-0.1, 0.28, 0.85, 1.18, 1.0, 2.467)).toBeNull();
    expect(amActionTime(0.1, 0, 0.85, 1.18, 1.0, 2.467)).toBeNull();
  });

  it('provides FK-measured contact phases for mz_aussie_* clips without mutating afl_motion.json', () => {
    const assets = loadAssets();
    const dropPunt = assets.meta.get('mz_aussie_drop_punt')!;
    const handball = assets.meta.get('mz_aussie_handball')!;
    const mark = assets.meta.get('mz_aussie_mark')!;
    const pickup = assets.meta.get('mz_aussie_pick_up')!;
    expect(dropPunt.contactFraction).toBe(-1);
    expect(effectiveContactFraction(dropPunt)).toBeCloseTo(0.48, 2);
    expect(effectiveContactFraction(handball)).toBeCloseTo(0.28, 2);
    expect(effectiveContactFraction(mark)).toBeCloseTo(0.25, 2);
    expect(effectiveContactFraction(pickup)).toBeCloseTo(0.35, 2);

    const entry = computeWindupEntryPhase(dropPunt, 0.28);
    expect(entry).toBeGreaterThan(0.30);
    expect(entry).toBeLessThan(0.48);
    expect(computeReleasePhase(handball)).toBeGreaterThan(0.24);
  });

  it('aligns MotionBinding wind-up onto contact and preserves follow-through without resetting to phase 0', () => {
    const assets = loadAssets();
    const gltf = makeFakeGltf([...assets.meta.keys()]);
    const binding = new MotionBinding(new THREE.AnimationMixer(gltf.scene), gltf, assets, 1, 0);
    const dt = 1 / 60;
    // Simulate 0.28s running kick wind-up
    for (let i = 0; i < 17; i++) {
      const remaining = Math.max(0.01, 0.28 - i * dt);
      binding.update(dt, { vx: 3.5, vz: 0, facing: 0 }, 'Possessed', 'shoot', remaining);
    }
    expect(binding.state.renderClipId).toBe('mz_aussie_drop_punt');
    const contactPhase = effectiveContactFraction(assets.meta.get('mz_aussie_drop_punt')!);
    expect(Math.abs(binding.state.renderPhase - contactPhase)).toBeLessThan(0.09);

    // Release event fires: forceOneShot('kick') must NOT snap back to phase 0
    const phaseAtRelease = binding.state.renderPhase;
    binding.forceOneShot('kick');
    binding.update(dt, { vx: 3.5, vz: 0, facing: 0 }, 'None', 'move', -1);
    expect(binding.state.renderClipId).toBe('mz_aussie_drop_punt');
    expect(binding.state.renderPhase).toBeGreaterThanOrEqual(phaseAtRelease - 0.02);

    // Follow-through finishes cleanly without hanging until 1.00 idle tail
    for (let i = 0; i < 90; i++) {
      binding.update(dt, { vx: 3.5, vz: 0, facing: 0 }, 'None', 'move', -1);
    }
    expect(binding.state.renderClipId).not.toBe('mz_aussie_drop_punt');
  });

  it('starts instant human handballs at the strike phase and allows kick_run loop fallback', () => {
    const assets = loadAssets();
    const gltf = makeFakeGltf([...assets.meta.keys()]);
    const binding = new MotionBinding(new THREE.AnimationMixer(gltf.scene), gltf, assets, 2, 0);
    const dt = 1 / 60;
    binding.update(dt, { vx: 2.0, vz: 0, facing: 0 }, 'Possessed', 'move', -1);
    binding.forceOneShot('handball');
    for (let i = 0; i < 10; i++) {
      binding.update(dt, { vx: 2.0, vz: 0, facing: 0 }, 'None', 'move', -1);
    }
    expect(binding.state.renderClipId).toBe('mz_aussie_handball');
    expect(binding.state.renderPhase).toBeGreaterThanOrEqual(0.24);

    // Legacy fallback where only kick_run exists (loop: true)
    const legacyGltf = makeFakeGltf(['idle', 'run', 'kick_run']);
    const legacy = new MotionBinding(new THREE.AnimationMixer(legacyGltf.scene), legacyGltf, assets, 3, 0);
    legacy.update(dt, { vx: 3.5, vz: 0, facing: 0 }, 'Possessed', 'move', -1);
    legacy.forceOneShot('kick');
    for (let i = 0; i < 8; i++) {
      legacy.update(dt, { vx: 3.5, vz: 0, facing: 0 }, 'None', 'move', -1);
    }
    expect(legacy.state.renderClipId).toBe('kick_run');
  });

  it('exposes human kick charging and pre-contact aerial/ground approach timing', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    sim.state.phase = 'live';
    const carrier = sim.controlled()!;
    sim.engine.giveBallTo(carrier.id);
    const charging = pickDisposalTiming(carrier, sim.state.ball, false, 0.7);
    expect(charging.intent).toBe('shoot');
    expect(charging.secondsUntilContact).toBeGreaterThan(0);

    // Loose airborne ball arriving near receiver
    const receiver = sim.state.players.find(p => !p.onBench && p.id !== carrier.id)!;
    for (const p of sim.state.players) { p.x = -50; p.z = 40; p.vx = p.vz = 0; }
    receiver.x = 10; receiver.z = 0; receiver.vx = 4; receiver.vz = 0;
    Object.assign(sim.state.ball, { mode: 'loose', holderId: null, x: 11.2, y: 1.9, z: 0, vx: -3, vy: -2, vz: 0 });
    const aerial = pickApproachTiming(receiver, sim.state);
    expect(aerial).not.toBeNull();
    expect(aerial!.ballState).toBe('Aerial');
    expect(aerial!.secondsUntilContact).toBeGreaterThan(0);

    // Loose ground ball scoop
    Object.assign(sim.state.ball, { mode: 'loose', holderId: null, x: 10.9, y: 0.15, z: 0, vx: 0, vy: 0, vz: 0 });
    const ground = pickApproachTiming(receiver, sim.state);
    expect(ground).not.toBeNull();
    expect(ground!.ballState).toBe('Approaching');
  });

  it('bridges contact bone origin to simulated ball cleanly with ReleaseVisual', () => {
    const rv = new ReleaseVisual();
    rv.start({ x: 1.0, y: 0.72, z: 0.4 }, { x: 0.5, y: 1.15, z: 0 }, 0.13);
    expect(rv.isActive).toBe(true);
    const first = rv.step(0, { x: 0.5, y: 1.15, z: 0 });
    expect(first.x).toBeCloseTo(1.0, 4);
    expect(first.y).toBeCloseTo(0.72, 4);
    const mid = rv.step(0.065, { x: 1.5, y: 2.0, z: 0 });
    expect(mid.x).toBeLessThan(1.6);
    const done = rv.step(0.08, { x: 2.5, y: 2.5, z: 0 });
    expect(done).toEqual({ x: 2.5, y: 2.5, z: 0 });
    expect(rv.isActive).toBe(false);

    // Distance clamp check
    rv.start({ x: 10, y: 0, z: 0 }, { x: 0, y: 0, z: 0 }, 0.13);
    const clamped = rv.step(0, { x: 0, y: 0, z: 0 });
    expect(clamped.x).toBeCloseTo(RELEASE_VISUAL_MAX_DISTANCE_M, 5);
  });
});
