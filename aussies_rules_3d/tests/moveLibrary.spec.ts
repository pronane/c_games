import { readFileSync } from 'node:fs';
import { beforeAll, describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { clone } from 'three/addons/utils/SkeletonUtils.js';
import type { GLTF } from 'three/addons/loaders/GLTFLoader.js';
import { loadStadiumGeometry } from './stadiumGeometry';
import { MotionDatabase, MotionEngine, effectiveContactFraction, parseClipManifest } from '../src/motion';
import { MotionBinding, type MotionAssets } from '../src/render/motionBinding';
import { markStyle } from '../src/render/players';
import { CARRIER_DOWN_S } from '../src/sim/tackleFall';

const read = (name: string) => JSON.parse(readFileSync(new URL(`../public/assets/${name}`, import.meta.url), 'utf8'));
const library = read('afl_moves.json');
const DT = 1 / 60;
let squad: GLTF;
let assets: MotionAssets;

beforeAll(async () => {
  squad = await loadStadiumGeometry('public/assets/afl_player.glb');
  const moves = await loadStadiumGeometry('public/assets/afl_moves.glb');
  const clips = [...parseClipManifest(read('afl_motion.json')), ...parseClipManifest(library)];
  const engine = new MotionEngine();
  engine.loadClips(clips);
  engine.database = MotionDatabase.parse(read('afl_motion_features.json'));
  assets = { engine, meta: new Map(clips.map((c) => [c.id, c])), moves: moves.animations };
}, 60_000);

/** One real player, driven the way syncPlayerViews drives him. */
function player(speed: number) {
  const root = clone(squad.scene) as THREE.Group;
  const mixer = new THREE.AnimationMixer(root);
  const binding = new MotionBinding(mixer, squad, assets, 4, 0);
  root.rotation.y = Math.PI / 2;
  const at = (n: string) => root.getObjectByName(n)!.getWorldPosition(new THREE.Vector3());
  const step = (ball: 'Possessed' | 'None' | 'Aerial', intent: Parameters<MotionBinding['update']>[3], contact = -1) => {
    binding.update(DT, { vx: speed, vz: 0, facing: 0, y: 0 }, ball, intent, contact);
    root.position.x += speed * DT;
    mixer.update(DT);
    binding.drawLegs(DT);
    root.updateMatrixWorld(true);
  };
  return { binding, step, at, root };
}

describe('move library (tools/build_moves.py)', () => {
  it('ships licensed moves, with a measured contact for each one that touches something', () => {
    expect(library.clips.map((c: { id: string }) => c.id)).toEqual(
      ['afl_running_kick', 'afl_overhead_mark', 'afl_leaping_mark', 'afl_ruck_tap', 'afl_spoil', 'afl_fend_off', 'afl_fend_off_left', 'afl_wrap_tackle',
        'afl_tackled_forward', 'afl_tackled_back',
        'afl_goal_roar', 'afl_goal_fist', 'afl_goal_embrace', 'afl_goal_high_five', 'afl_hands_on_head', 'afl_applaud',
        'ump_ball_up', 'ump_throw_in', 'ump_goal', 'ump_behind', 'ump_free', 'staff_stand', 'staff_shout']);
    for (const c of library.clips) {
      if (c.category === 'Recovery' || c.category === 'Conduct') expect(c.contactFraction).toBe(-1);
      else {
        expect(c.contactFraction).toBeGreaterThan(0.2);
        expect(c.contactFraction).toBeLessThan(0.7);
      }
      for (const source of [c.source].flat()) {
        expect(source.motion ? source.licence.redistribution : source.asset).toBeTruthy();
      }
      expect(assets.moves!.some((a) => a.name === c.id)).toBe(true);
    }
  });

  it.each([4, 6])('stands on the left foot through a running kick at %s m/s', (speed) => {
    const p = player(speed);
    for (let i = 0; i < 40; i++) p.step('Possessed', 'move');
    for (let i = 0; i < 17; i++) p.step('Possessed', 'shoot', Math.max(0.01, 0.28 - i * DT));
    expect(p.binding.state.renderClipId).toBe('afl_running_kick');
    p.binding.forceOneShot('kick');
    const meta = assets.meta.get('afl_running_kick')!;
    let slide = 0;
    let boot = -9;
    let last = p.at('foot_l');
    for (let i = 0; i < 40; i++) {
      p.step('None', 'move');
      const since = (p.binding.state.renderPhase - effectiveContactFraction(meta)) * meta.duration;
      const now = p.at('foot_l');
      if (p.binding.state.renderClipId === meta.id && since < 0.08) slide += Math.hypot(now.x - last.x, now.z - last.z);
      last = now;
      boot = Math.max(boot, p.at('foot_r').y);
    }
    if (process.env.GAIT_PRINT) console.log(speed, { slide, boot });
    expect(slide).toBeLessThan(0.12);
    expect(boot).toBeGreaterThan(0.9);
  });

  it('reaches up for a high ball and leaves the ground', () => {
    for (const [style, height] of [['mark_jump', 1.85], ['mark_speccy', 2.05]] as const) {
      const p = player(2);
      const intent = style === 'mark_speccy' ? 'dive' : 'trap';
      for (let i = 0; i < 24; i++) p.step('Aerial', intent, Math.max(0.05, 0.4 - i * DT));
      p.binding.forceOneShot(style);
      let hands = 0;
      let feet = 0;
      for (let i = 0; i < 30; i++) {
        p.step('Possessed', 'move');
        hands = Math.max(hands, (p.at('hand_l').y + p.at('hand_r').y) / 2);
        feet = Math.max(feet, Math.min(p.at('foot_l').y, p.at('foot_r').y));
      }
      expect(hands).toBeGreaterThan(height);
      expect(feet).toBeGreaterThan(0.25);
    }
  });

  it('keeps running through a chest mark', () => {
    const p = player(6);
    for (let i = 0; i < 30; i++) p.step('None', 'move');
    p.binding.forceOneShot('mark_chest');
    let stride = 0;
    for (let i = 0; i < 30; i++) {
      p.step('Possessed', 'move');
      stride = Math.max(stride, Math.abs(p.at('foot_l').x - p.at('foot_r').x));
    }
    expect(stride).toBeGreaterThan(0.7);
  });

  it('chooses the mark by the height of the ball', () => {
    expect([1.0, 1.5, 1.7, 2.1, 2.4].map(markStyle)).toEqual(
      ['mark_chest', 'mark_chest', 'mark_jump', 'mark_jump', 'mark_speccy']);
  });

  it.each(['tackled_forward', 'tackled_back'])('%s puts him on the ground and back on his feet', (anim) => {
    const p = player(0);
    for (let i = 0; i < 20; i++) p.step('None', 'move');
    const standing = p.at('head').y;
    p.binding.forceOneShot(anim);
    let lowest = 9;
    for (let i = 0; i < Math.round(CARRIER_DOWN_S / DT) + 12; i++) {
      p.step('None', 'move');
      lowest = Math.min(lowest, p.at('head').y);
      for (const bone of ['head', 'pelvis', 'hand_l', 'hand_r']) expect(p.at(bone).y).toBeGreaterThan(-0.05);
    }
    expect(lowest).toBeLessThan(0.6);
    expect(p.at('head').y).toBeGreaterThan(standing * 0.93);
  });

  it('repeats a recorded kick in a replay, frame for frame', () => {
    const live = player(4);
    for (let i = 0; i < 40; i++) live.step('Possessed', 'move');
    expect(live.binding.shown).toBeNull();
    live.binding.forceOneShot('kick');
    const tape: ({ clip: string; phase: number } | null)[] = [];
    for (let i = 0; i < 50; i++) { live.step('None', 'move'); tape.push(live.binding.shown); }
    expect(tape.filter(Boolean).length).toBeGreaterThan(15);
    const again = player(4);
    for (let i = 0; i < 40; i++) again.step('None', 'move');
    let matched = 0;
    for (const shot of tape) {
      again.binding.follow(shot);
      again.step('None', 'move');
      const now = again.binding.shown;
      if (shot && now?.clip === shot.clip && Math.abs(now.phase - shot.phase) < 0.05) matched++;
    }
    expect(matched / tape.filter(Boolean).length).toBeGreaterThan(0.75);
    again.binding.follow(null);
    for (let i = 0; i < 40; i++) again.step('None', 'move');
    expect(again.binding.shown).toBeNull();
  });

  it('lunges at a missed tackle and runs on', () => {
    const p = player(5);
    for (let i = 0; i < 30; i++) p.step('None', 'move');
    p.binding.forceOneShot('missed_tackle');
    p.step('None', 'move');
    expect(p.binding.move).toBe('stumble');
    for (let i = 0; i < 120; i++) p.step('None', 'move');
    expect(p.binding.move).toBeNull();
  });
});
