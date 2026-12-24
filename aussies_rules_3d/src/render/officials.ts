/**
 * The people on the ground who are not playing: two field umpires, two boundary umpires, two goal
 * umpires and the staff at each bench. Drawing only: they read the match and never change it.
 */
import * as THREE from 'three';
import type { GLTF } from 'three/addons/loaders/GLTFLoader.js';
import { FIELD, type MatchEvent, type MatchState, type PlayerState } from '../rules/types';
import { clampInside, lineAt } from '../rules/field';
import { angleDelta, stepLocomotion } from '../sim/locomotion';
import type { MotionAssets } from './motionBinding';
import type { ReplayFrame, ReplayPlayerSnapshot } from './replayBuffer';
import { createPlayerViews, syncPlayerViews, syncReplayPlayerViews, type PlayerView, type Teams } from './players';

/** Original kits: bright yellow umpires, dark staff polos. Neither is close to a club's colours. */
export const OFFICIAL_KITS: Teams = {
  home: { primary: '#232a36', secondary: '#aeb6c2', name: 'Bench staff' },
  away: { primary: '#f2e21b', secondary: '#15171c', name: 'Umpires' },
};

/** Length and release point of the two throws in afl_moves.json. */
export const BALL_UP = { clip: 'ump_ball_up', seconds: 2, release: 0.75 } as const;
export const THROW_IN = { clip: 'ump_throw_in', seconds: 1.6, release: 0.75 } as const;

type Role = 'field' | 'boundary' | 'goal' | 'staff';
export interface Official { body: PlayerState; role: Role; side: 1 | -1; signal: string | null; signalWait: number }

const FIRST_ID = 9000;
/** Field umpires keep this far from the ball, one each side of play. */
const FIELD_GAP = 6.5;
/** He stands this far from the spot the ball is thrown up from. */
const BALL_UP_REACH = 0.75;
/** Once the ball has left his hands he gets out from between the ruckmen. */
const CLEAR_OUT_S = 0.15;
/** Boundary umpires run just outside the line. */
const LINE_GAP = 0.7;
const GOAL_LINE_GAP = 1.3;

function body(id: number, team: 0 | 1, x: number, z: number, facing: number): PlayerState {
  return {
    id, team, number: 0, name: '', role: 'midfielder',
    stats: { speed: 0.8, strength: 0, kicking: 0, marking: 0, tackling: 0, endurance: 1 },
    distanceRun: 0, stamina: 1, sprintRamp: 0, tackleCooldown: 0,
    x, y: 0, z, vx: 0, vy: 0, vz: 0, facing, onBench: false,
  };
}

/** Who is where, and what each is doing. No three.js, so it can be tested on its own. */
export class OfficialsPlan {
  readonly all: Official[] = [];
  private restart: { by: Official; move: typeof BALL_UP | typeof THROW_IN; thrown: boolean; x: number; z: number } | null = null;

  private phase = '';
  /** Seconds since the last ball-up or throw-in was thrown. */
  sinceThrow = 0;

  constructor(benchStaff = true) {
    let id = FIRST_ID;
    const add = (role: Role, side: 1 | -1, x: number, z: number, facing: number) =>
      this.all.push({ body: body(id++, role === 'staff' ? 0 : 1, x, z, facing), role, side, signal: null, signalWait: 0 });
    add('field', 1, 3, 10, -Math.PI / 2);
    add('field', -1, -3, -10, Math.PI / 2);
    add('boundary', 1, 0, FIELD.boundaryB + LINE_GAP, -Math.PI / 2);
    add('boundary', -1, 0, -FIELD.boundaryB - LINE_GAP, Math.PI / 2);
    add('goal', 1, FIELD.goalLineX + GOAL_LINE_GAP, 0, Math.PI);
    add('goal', -1, -FIELD.goalLineX - GOAL_LINE_GAP, 0, 0);
    if (benchStaff) for (const side of [1, -1] as const) for (const x of [-9, -5.5, 6, 10]) {
      add('staff', side, x, side * (lineAt(x) + 1.1), side > 0 ? -Math.PI / 2 : Math.PI / 2);
    }
  }

  step(state: MatchState, restartIn: number, events: readonly MatchEvent[], dt: number): void {
    const b = state.ball;
    for (const e of events) {
      if (e.type === 'goal' || e.type === 'behind') {
        const at = this.all.find((o) => o.role === 'goal' && o.side === (b.x >= 0 ? 1 : -1))!;
        at.signal = e.type === 'goal' ? 'ump_goal' : 'ump_behind';
        at.signalWait = 0.35;
      } else if (e.type === 'freeKick' && state.freeKick && !state.freeKick.isMark) {
        const at = this.nearest('field', b.x, b.z);
        at.signal = 'ump_free';
        at.signalWait = 0.15;
      }
    }
    const waiting = state.phase === 'ballUp' || state.phase === 'centreBallUp' || state.phase === 'throwIn';
    this.sinceThrow = waiting ? 0 : this.sinceThrow + dt;
    if (!waiting) this.restart = null;
    else if (!this.restart || this.phase !== state.phase || this.restart.x !== state.restartX || this.restart.z !== state.restartZ) {
      const throwIn = state.phase === 'throwIn';
      const by = this.nearest(throwIn ? 'boundary' : 'field', state.restartX, state.restartZ);
      this.restart = { by, move: throwIn ? THROW_IN : BALL_UP, thrown: false, x: state.restartX, z: state.restartZ };
      if (state.phase === 'centreBallUp') this.lineUp(state);
    }
    this.phase = state.phase;
    for (const o of this.all) {
      if (o.role === 'staff') { this.turn(o.body, b.x, b.z, dt); continue; }
      const r = this.restart?.by === o ? this.restart : null;
      const spot = r ? this.throwSpot(state, o, r.move === THROW_IN) : this.post(o, b);
      this.run(o, spot, b, state, dt, r !== null);
      if (r) {
        const release = r.move.seconds * r.move.release;
        if (!r.thrown && restartIn <= release && this.inPlace(o, spot)) {
          r.thrown = true;
          o.signal = `${r.move.clip}@${(r.move.release - Math.max(0, restartIn) / r.move.seconds).toFixed(3)}`;
          o.signalWait = 0;
        }
      }
    }
  }

  /** The umpire with the ball in his hands, if one has got to it. */
  get holding(): Official | null {
    return this.restart && this.restart.thrown ? this.restart.by : null;
  }

  /** The players are put in their places for a centre ball-up, so the field umpires are too. */
  private lineUp(state: MatchState): void {
    for (const o of this.all) {
      if (o.role !== 'field') continue;
      const spot = this.restart?.by === o ? this.throwSpot(state, o, false) : this.post(o, { x: 0, z: 0 });
      if (Math.hypot(o.body.x - spot.x, o.body.z - spot.z) < 4) continue;
      Object.assign(o.body, { ...spot, vx: 0, vz: 0, facing: o.side > 0 ? -Math.PI / 2 : Math.PI / 2 });
    }
  }

  private nearest(role: Role, x: number, z: number): Official {
    return this.all.filter((o) => o.role === role)
      .reduce((a, o) => (Math.hypot(o.body.x - x, o.body.z - z) < Math.hypot(a.body.x - x, a.body.z - z) ? o : a));
  }

  private inPlace(o: Official, spot: { x: number; z: number }): boolean {
    return Math.hypot(o.body.x - spot.x, o.body.z - spot.z) < 1.2;
  }

  /** Where he stands to put the ball back in play. */
  private throwSpot(state: MatchState, o: Official, throwIn: boolean): { x: number; z: number } {
    const { restartX: x, restartZ: z } = state;
    if (throwIn) {
      const side = z >= 0 ? 1 : -1;
      // Off a behind post it is thrown in from there, well inside the oval on this ground.
      const line = lineAt(x) - Math.abs(state.ball.z) > 6 ? Math.abs(state.ball.z) : lineAt(x);
      return { x, z: side * (line + 0.3) };
    }
    return { x, z: z + o.side * BALL_UP_REACH };
  }

  /** Where he watches play from. */
  private post(o: Official, b: { x: number; z: number }): { x: number; z: number } {
    if (o.role === 'goal') {
      return { x: o.side * (FIELD.goalLineX + GOAL_LINE_GAP), z: Math.max(-2.4, Math.min(2.4, b.z * 0.12)) };
    }
    if (o.role === 'boundary') {
      // A few metres at a time, so he follows the curve of the line instead of cutting across the field.
      const near = Math.max(o.body.x - 7, Math.min(o.body.x + 7, b.x));
      const x = Math.max(-FIELD.goalLineX - 4, Math.min(FIELD.goalLineX + 4, near));
      return { x, z: o.side * (lineAt(x) + LINE_GAP) };
    }
    return clampInside(b.x - o.side * 4, b.z + o.side * FIELD_GAP, 1.5);
  }

  private run(o: Official, spot: { x: number; z: number }, b: { x: number; z: number }, state: MatchState, dt: number, hurry: boolean): void {
    const p = o.body;
    let dx = spot.x - p.x;
    let dz = spot.z - p.z;
    const d = Math.hypot(dx, dz);
    const speed = Math.hypot(p.vx, p.vz);
    // Off the mark only when play has really moved, so he does not shuffle after every step of the ball.
    const slack = hurry ? 0.15 : o.role === 'goal' ? 0.4 : speed > 0.5 ? 0.5 : 2;
    const standing = o.signal !== null || d < slack;
    if (standing) { dx = 0; dz = 0; }
    else {
      const pace = Math.min(1, d / (hurry ? 1.6 : 5));
      dx = (dx / d) * pace;
      dz = (dz / d) * pace;
      if (!hurry && o.role === 'field') {
        for (const q of state.players) { // round the players, not through them
          if (q.onBench) continue;
          const ax = p.x - q.x;
          const az = p.z - q.z;
          const near = Math.hypot(ax, az);
          if (near > 0.01 && near < 2.2) { dx += (ax / near) * (2.2 - near); dz += (az / near) * (2.2 - near); }
        }
        const m = Math.hypot(dx, dz);
        if (m > 1) { dx /= m; dz /= m; }
      }
    }
    if (standing && speed < 0.4) {
      p.vx = 0;
      p.vz = 0;
      // Back to the play for a throw-in, face to it for everything else.
      if (this.restart?.by === o && this.restart.move === THROW_IN) this.turn(p, p.x, p.z * 2, dt);
      else if (this.restart?.by === o) this.turn(p, state.restartX, state.restartZ, dt);
      else this.turn(p, b.x, b.z, dt);
      return;
    }
    stepLocomotion(p, dx, dz, o.role === 'goal' ? 3 : hurry ? 9.4 : 8.2, dt);
    p.x += p.vx * dt;
    p.z += p.vz * dt;
    // He runs round the outside of the line, not across the corner of the field.
    const line = lineAt(p.x);
    if (o.role === 'boundary' && Math.abs(p.z) > line - 3) p.z = o.side * Math.max(Math.abs(p.z), line - 0.5);
  }

  private turn(p: PlayerState, x: number, z: number, dt: number): void {
    if (Math.hypot(x - p.x, z - p.z) < 0.2) return;
    const step = 5 * dt;
    p.facing += Math.max(-step, Math.min(step, angleDelta(Math.atan2(z - p.z, x - p.x), p.facing)));
  }
}

export class Officials {
  private plan = new OfficialsPlan();
  private views = new Map<number, PlayerView>();
  private grip = 0;

  constructor(private readonly scene: THREE.Scene) {}

  /** Bring them out for a new match. */
  begin(squad: GLTF, assets: MotionAssets | null, benchStaff = true): void {
    this.end();
    this.plan = new OfficialsPlan(benchStaff);
    this.views = createPlayerViews(squad, this.asState(), OFFICIAL_KITS, assets);
    for (const v of this.views.values()) this.scene.add(v.root);
  }

  end(): void {
    for (const v of this.views.values()) this.scene.remove(v.root);
    this.views.clear();
    this.grip = 0;
  }

  /** After each simulation tick, with the events it returned. */
  step(state: MatchState, restartIn: number, events: readonly MatchEvent[], dt: number): void {
    if (!this.views.size) return;
    this.plan.step(state, restartIn, events, dt);
    const goal = events.find((e) => e.type === 'goal');
    if (goal) for (const o of this.plan.all) {
      // Home staff stand at the lower end of the benches, the away staff at the other.
      if (o.role !== 'staff') continue;
      const pleased = (o.body.x < 0 ? 0 : 1) === goal.team;
      this.views.get(o.body.id)?.motion?.playMove(!pleased ? 'afl_hands_on_head' : o.body.id % 2 ? 'afl_goal_roar' : 'afl_applaud');
    }
    for (const o of this.plan.all) {
      const motion = this.views.get(o.body.id)?.motion;
      if (!motion) { o.signal = null; continue; }
      if (o.role === 'staff') {
        if (!motion.move) motion.playMove(o.body.id % 4 === 1 ? 'staff_shout' : 'staff_stand', ((o.body.id * 7) % 10) / 14);
        continue;
      }
      if (!o.signal) continue;
      o.signalWait -= dt;
      const [clip, phase] = o.signal.split('@');
      if (o.signalWait > 0) continue;
      if (o.signalWait > -dt - 1e-9) motion.playMove(clip, Number(phase ?? 0));
      else if (clip === BALL_UP.clip && this.plan.sinceThrow > CLEAR_OUT_S) { motion.follow(null); o.signal = null; }
      else if (motion.move !== clip) o.signal = null; // finished: he can move off
    }
  }

  /** Once per frame. Draws them, and the ball in the hands of the umpire who has it. */
  draw(dt: number, ball: THREE.Object3D, camera: THREE.Camera, lod: [number, number], ahead = 0): void {
    if (!this.views.size) return;
    syncPlayerViews(this.views, this.asState(), dt, false, null, false, undefined, undefined, camera, lod, 0, ahead);
    const o = this.plan.holding;
    this.grip = o ? Math.min(1, this.grip + dt / 0.22) : 0;
    const root = o ? this.views.get(o.body.id)?.root : undefined;
    if (!root) return;
    root.updateMatrixWorld(true);
    const l = root.getObjectByName('hand_l')?.getWorldPosition(new THREE.Vector3());
    const r = root.getObjectByName('hand_r')?.getWorldPosition(new THREE.Vector3());
    if (l && r) ball.position.lerp(l.add(r).multiplyScalar(0.5), this.grip);
  }

  /** Where they all are and what they are doing, for a replay. */
  snapshot(): ReplayPlayerSnapshot[] {
    if (!this.views.size) return [];
    return this.plan.all.map(({ body: p }) => ({
      id: p.id, x: p.x, y: p.y, z: p.z, vx: p.vx, vz: p.vz, facing: p.facing, onBench: false,
      move: this.views.get(p.id)?.motion?.shown ?? null,
    }));
  }

  /** Draw them as they were in a recorded frame. */
  drawReplay(frame: ReplayFrame, dt: number, camera: THREE.Camera, lod: [number, number]): void {
    if (this.views.size && frame.officials) syncReplayPlayerViews(this.views, { ...frame, players: frame.officials }, dt, camera, lod);
  }

  /** The replay is over. */
  release(): void {
    for (const v of this.views.values()) v.motion?.follow(null);
  }

  private asState(): MatchState {
    return { players: this.plan.all.map((o) => o.body), ball: { mode: 'dead', holderId: null, x: 0, y: 0, z: 0, vx: 0, vy: 0, vz: 0 } } as unknown as MatchState;
  }
}
