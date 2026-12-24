/**
 * The ruck contest that follows a ball-up, a centre bounce or a boundary throw-in. Each side sends
 * its ruckman. They stand off while the umpire has the ball, run in under it and leap, and whoever
 * gets a hand to it first taps it down to a team-mate.
 */
import { attackDir } from '../rules/field';
import type { BallState, MatchState, PlayerState, TeamId } from '../rules/types';
import { GRAVITY } from './ball';

/** Height of the ball when a leaping ruckman reaches it, metres. */
export const TAP_Y = 2.75;
/** From the crouch to the hand on the ball: how long before contact he goes up. */
export const LEAP_S = 0.63;
/** Where he waits, and where he takes off, measured from under the ball. */
const STAND_OFF = 2.6;
const TAKE_OFF = 0.5;
/** Further from the ball than this he does not get a hand to it. */
const REACH = 1.15;
/** A ruckman is worth this many metres over a nearer team-mate; a key forward or back, less. */
const RUCK_WORTH = 30;
const TALL_WORTH = 7;
const RUN_PACE = 6.5;
/** Full width of the fan a tap can come out in, radians: it is a fist in a pack, not a pass. */
const TAP_SPREAD = 2.4;

const WAITING: ReadonlySet<string> = new Set(['centreBallUp', 'ballUp', 'throwIn']);

/** Seconds until a thrown ball comes down to the hands of the men jumping for it. */
export function secondsToTap(b: BallState): number {
  const drop = b.y - TAP_Y;
  const under = b.vy * b.vy + 2 * GRAVITY * drop;
  return under < 0 ? 0 : Math.max(0, (b.vy + Math.sqrt(under)) / GRAVITY);
}

/** What a player who controls his ruckman is asking for. */
export interface RuckInput { playerId: number; jump: boolean; aimX: number; aimZ: number }

export class RuckContest {
  private started: Record<TeamId, number | null> = { 0: null, 1: null };
  /** Seconds the player jumped away from the ideal moment; null while he has not. */
  private timing: number | null = null;
  private phase = '';
  private thrown = false;

  /** True from the whistle until a hand gets to the ball or it comes down untouched. */
  get on(): boolean { return this.phase !== ''; }
  get ballInTheAir(): boolean { return this.on && this.thrown; }

  /** After the rules have stepped. `restartIn` is how long the umpire still has the ball. */
  begin(state: MatchState, restartIn: number): void {
    if (WAITING.has(state.phase)) {
      if (this.phase === state.phase && !this.thrown) return;
      this.phase = state.phase;
      this.thrown = false;
      this.timing = null;
      this.started = { 0: null, 1: null };
      state.nominatedRucks = [this.pick(state, 0, restartIn), this.pick(state, 1, restartIn)];
      return;
    }
    if (!this.on) return;
    if (state.phase !== 'live' || state.ball.mode !== 'loose') { this.end(state); return; }
    this.thrown = true;
  }

  private end(state: MatchState): void {
    this.phase = '';
    this.thrown = false;
    state.nominatedRucks = [null, null];
  }

  /** The ruckman if he can get there, or else the best man who can. */
  private pick(state: MatchState, team: TeamId, restartIn: number): number | null {
    const inTime = (restartIn + 1.2) * RUN_PACE;
    let best: PlayerState | null = null;
    let least = Infinity;
    for (const p of state.players) {
      if (p.team !== team || p.onBench || p.down) continue;
      const d = Math.hypot(p.x - state.restartX, p.z - state.restartZ);
      const worth = d > inTime ? 0 : p.role === 'ruck' ? RUCK_WORTH
        : p.role === 'keyForward' || p.role === 'keyDefender' ? TALL_WORTH : 0;
      if (d - worth < least) { least = d - worth; best = p; }
    }
    return best?.id ?? null;
  }

  isRuck(state: MatchState, id: number): boolean {
    return this.on && (state.nominatedRucks[0] === id || state.nominatedRucks[1] === id);
  }

  /** Where a ruckman runs this tick, as a stick direction. */
  move(state: MatchState, p: PlayerState): { moveX: number; moveZ: number; sprint: boolean } {
    const side = -attackDir(p.team, state.ends); // each on the side of his own goal
    const left = this.thrown ? secondsToTap(state.ball) : Infinity;
    const off = this.thrown && left < LEAP_S + 0.45 ? TAKE_OFF : STAND_OFF;
    const dx = state.restartX + side * off - p.x;
    const dz = state.restartZ - p.z;
    const d = Math.hypot(dx, dz);
    if (d < 0.12) return { moveX: 0, moveZ: 0, sprint: false };
    // In stride to be under the ball as it comes down; hard at it if he is late.
    const pace = this.thrown ? Math.min(1, (d / Math.max(0.12, left)) / 5.5) : Math.min(1, d / 2.5);
    return { moveX: (dx / d) * pace, moveZ: (dz / d) * pace, sprint: d > 5 };
  }

  /** The leap and the tap. Returns who won it on the tick the ball is hit. */
  step(state: MatchState, rng: () => number, human: RuckInput | null): PlayerState | null {
    if (!this.thrown || !this.on) return null;
    const b = state.ball;
    const left = secondsToTap(b);
    const up: PlayerState[] = [];
    for (const team of [0, 1] as const) {
      const p = state.players.find((q) => q.id === state.nominatedRucks[team]);
      if (!p || p.down || p.onBench) continue;
      if (this.started[team] === null) {
        const near = Math.hypot(p.x - state.restartX, p.z - state.restartZ) < REACH + 2.2;
        const pressed = human?.playerId === p.id && human.jump;
        if (pressed) this.timing = Math.abs(left - LEAP_S);
        if (near && (pressed || left <= LEAP_S)) {
          this.started[team] = left;
          p.leaps = (p.leaps ?? 0) + 1;
        }
      }
      if (this.started[team] !== null) up.push(p);
    }
    if (b.vy > 0 || b.y > TAP_Y) return null;
    const there = up.filter((p) => Math.hypot(p.x - b.x, p.z - b.z) < REACH);
    let winner: PlayerState | null = there[0] ?? null;
    if (there.length === 2) {
      const edge = this.strength(there[0], b, human) - this.strength(there[1], b, human);
      winner = rng() < Math.min(0.92, Math.max(0.08, 0.5 + edge)) ? there[0] : there[1];
    }
    if (winner) this.tap(state, winner, rng, human?.playerId === winner.id ? human : null);
    this.end(state);
    return winner;
  }

  private strength(p: PlayerState, b: BallState, human: RuckInput | null): number {
    let s = 0.35 * p.stats.strength + 0.25 * p.stats.marking - 0.2 * Math.hypot(p.x - b.x, p.z - b.z);
    if (p.role === 'ruck') s += 0.12;
    if (human?.playerId === p.id && this.timing !== null) s += this.timing < 0.1 ? 0.3 : this.timing < 0.22 ? 0.12 : -0.25;
    return s;
  }

  /** Down to a team-mate in space near him, or the way the player is pointing. */
  private tap(state: MatchState, p: PlayerState, rng: () => number, human: RuckInput | null): void {
    const b = state.ball;
    let angle = p.team === 0 ? 0 : Math.PI;
    let reach = 5;
    if (human && Math.hypot(human.aimX, human.aimZ) > 0.3) angle = Math.atan2(human.aimZ, human.aimX);
    else {
      let best = -Infinity;
      for (const q of state.players) {
        if (q.team !== p.team || q.id === p.id || q.onBench || q.down) continue;
        const d = Math.hypot(q.x - b.x, q.z - b.z);
        if (d < 1.5 || d > 12) continue;
        let space = 8;
        for (const o of state.players) if (o.team !== p.team && !o.onBench && !o.down) space = Math.min(space, Math.hypot(o.x - q.x, o.z - q.z));
        const score = space - 0.5 * d;
        if (score > best) { best = score; angle = Math.atan2(q.z - b.z, q.x - b.x); reach = d; }
      }
    }
    angle += (rng() - 0.5) * TAP_SPREAD;
    const speed = Math.min(7, Math.max(3.5, reach * 1.35)) * (0.85 + rng() * 0.3);
    b.vx = Math.fround(Math.cos(angle) * speed);
    b.vz = Math.fround(Math.sin(angle) * speed);
    b.vy = Math.fround(0.4);
  }
}
