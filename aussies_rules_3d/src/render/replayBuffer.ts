/**
 * Instant replay ring buffer & slow-motion multi-angle director (#695).
 * Stores read-only snapshots of MatchState without touching authoritative sim state.
 */
import type { BallMode, MatchState, PlayPhase } from '../rules/types';

export interface ReplayScoreSnapshot {
  goals: number;
  behinds: number;
}

export interface ReplayPlayerSnapshot {
  id: number;
  x: number;
  y: number;
  z: number;
  vx: number;
  vz: number;
  facing: number;
  onBench: boolean;
  slot?: number;
  /** The kick, mark, tackle or fall he was drawn in. */
  move?: ShownMove | null;
}

export interface ShownMove { clip: string; phase: number }
/** What the drawing side adds to a frame: each player's move, and the umpires. */
export interface DrawnExtras {
  move(playerId: number): ShownMove | null;
  officials: ReplayPlayerSnapshot[];
}

export interface ReplayBallSnapshot {
  x: number;
  y: number;
  z: number;
  vx: number;
  vy: number;
  vz: number;
  spin: number;
  /** #694: the orientation the ball was drawn in, so a replay draws it as it was. */
  tumble: number;
  mode: BallMode;
  holderId: number | null;
}

export interface ReplayFrame {
  quarter: number;
  secondsRemaining: number;
  phase: PlayPhase;
  scores: [ReplayScoreSnapshot, ReplayScoreSnapshot];
  ball: ReplayBallSnapshot;
  players: ReplayPlayerSnapshot[];
  officials?: ReplayPlayerSnapshot[];
}

export type ReplayCutName = 'BEHIND GOAL' | 'TIGHT FOLLOW' | 'HIGH WING';
export const REPLAY_CUT_NAMES: readonly ReplayCutName[] = [
  'BEHIND GOAL',
  'TIGHT FOLLOW',
  'HIGH WING',
];

export function snapshotMatchState(state: MatchState, drawn?: DrawnExtras): ReplayFrame {
  return {
    quarter: state.clock.quarter,
    secondsRemaining: state.clock.secondsRemaining,
    phase: state.phase,
    scores: [
      { ...state.scores[0] },
      { ...state.scores[1] },
    ],
    ball: {
      x: state.ball.x,
      y: state.ball.y,
      z: state.ball.z,
      vx: state.ball.vx,
      vy: state.ball.vy,
      vz: state.ball.vz,
      spin: state.ball.spin,
      tumble: state.ball.tumble,
      mode: state.ball.mode,
      holderId: state.ball.holderId,
    },
    players: state.players.map((p) => ({
      id: p.id,
      x: p.x,
      y: p.y,
      z: p.z,
      vx: p.vx,
      vz: p.vz,
      facing: p.facing,
      onBench: p.onBench,
      slot: p.slot,
      move: drawn?.move(p.id) ?? null,
    })),
    officials: drawn?.officials,
  };
}

export class ReplayBuffer {
  readonly capacity: number;
  private frames: (ReplayFrame | undefined)[];
  private head = 0;
  private count = 0;

  constructor(capacity = 300) {
    this.capacity = Math.max(30, capacity);
    this.frames = new Array(this.capacity);
  }

  get length(): number {
    return this.count;
  }

  push(state: MatchState, drawn?: DrawnExtras): void {
    this.frames[this.head] = snapshotMatchState(state, drawn);
    this.head = (this.head + 1) % this.capacity;
    if (this.count < this.capacity) this.count++;
  }

  clear(): void {
    this.frames.fill(undefined);
    this.head = 0;
    this.count = 0;
  }

  orderedFrames(): ReplayFrame[] {
    const out: ReplayFrame[] = [];
    const start = (this.head - this.count + this.capacity) % this.capacity;
    for (let i = 0; i < this.count; i++) {
      const f = this.frames[(start + i) % this.capacity];
      if (f) out.push(f);
    }
    return out;
  }
}

export interface ReplayStepResult {
  frame: ReplayFrame;
  cutIndex: number;
  cutName: ReplayCutName;
  elapsed: number;
  finished: boolean;
}

export class ReplayDirector {
  active = false;
  pendingDelay = 0;
  pending = false;
  readonly playbackSpeed = 0.5;
  readonly cutIntervalS = 1.65;
  private clipFrames: ReplayFrame[] = [];
  /** The moment itself, kept while the celebration goes on in front of it. */
  private held: ReplayFrame[] | null = null;
  private holdIn = 0;
  private cursor = 0;
  private elapsed = 0;
  private fps = 60;

  /** Show it after `delaySeconds`; the footage ends `holdSeconds` from now, by default when it is shown. */
  queueAuto(delaySeconds = 0.9, holdSeconds = delaySeconds): void {
    if (this.active) return;
    this.pending = true;
    this.pendingDelay = Math.max(0, delaySeconds);
    this.holdIn = Math.max(0, holdSeconds);
    this.held = null;
  }

  cancelPending(): void {
    this.pending = false;
    this.pendingDelay = 0;
    this.held = null;
  }

  private static last(buffer: ReplayBuffer, seconds: number, fps: number): ReplayFrame[] {
    const all = buffer.orderedFrames();
    return all.slice(all.length - Math.min(all.length, Math.max(15, Math.round(seconds * fps))));
  }

  start(buffer: ReplayBuffer, maxSimSeconds = 3.5, fps = 60): boolean {
    if (this.active) return false;
    const clip = this.held ?? ReplayDirector.last(buffer, maxSimSeconds, fps);
    if (clip.length < 15) return false;
    this.clipFrames = clip;
    this.held = null;
    this.cursor = 0;
    this.elapsed = 0;
    this.fps = fps;
    this.active = true;
    this.pending = false;
    this.pendingDelay = 0;
    return true;
  }

  stop(): void {
    this.active = false;
    this.clipFrames = [];
    this.cursor = 0;
    this.elapsed = 0;
  }

  tickPending(dt: number, buffer?: ReplayBuffer, maxSimSeconds = 3.5, fps = 60): boolean {
    if (!this.pending || this.active) return false;
    this.holdIn -= dt;
    if (buffer && !this.held && this.holdIn <= 0) this.held = ReplayDirector.last(buffer, maxSimSeconds, fps);
    this.pendingDelay -= dt;
    if (this.pendingDelay <= 0) {
      this.pending = false;
      this.pendingDelay = 0;
      return true;
    }
    return false;
  }

  step(dt: number): ReplayStepResult | null {
    if (!this.active || this.clipFrames.length === 0) return null;
    this.elapsed += dt;
    this.cursor += dt * this.playbackSpeed * this.fps;
    const idx = Math.min(this.clipFrames.length - 1, Math.floor(this.cursor));
    const cutIndex = Math.floor(this.elapsed / this.cutIntervalS) % REPLAY_CUT_NAMES.length;
    const finished = this.cursor >= this.clipFrames.length - 1;
    return {
      frame: this.clipFrames[idx],
      cutIndex,
      cutName: REPLAY_CUT_NAMES[cutIndex],
      elapsed: this.elapsed,
      finished,
    };
  }

  computeCameraPose(
    frame: ReplayFrame,
    cutIndex: number,
    elapsed: number,
  ): { pos: [number, number, number]; target: [number, number, number]; fovy: number } {
    const b = frame.ball;
    const target: [number, number, number] = [b.x, 0.9 + Math.max(0, b.y) * 0.35, b.z];
    if (cutIndex === 0) {
      const side = b.x >= 0 ? 1 : -1;
      return {
        pos: [b.x - side * 14, 4.2 + Math.max(0, b.y) * 0.25, b.z + 12.5],
        target,
        fovy: 34,
      };
    }
    if (cutIndex === 1) {
      const ang = 0.45 + elapsed * 0.45;
      return {
        pos: [b.x + Math.sin(ang) * 11, 4.8, b.z + Math.cos(ang) * 11],
        target,
        fovy: 31,
      };
    }
    return {
      pos: [b.x * 0.85, 18.5, Math.max(26, b.z + 28)],
      target,
      fovy: 37,
    };
  }
}
