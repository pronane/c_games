/**
 * RulesEngine — the authoritative match state machine.
 *
 * Owns the clock, scores, phases, free kicks and ball legality state; the
 * simulation (`src/sim`) drives player/ball motion and reports what happened,
 * and every decision is made here by the pure law functions in `laws.ts`.
 */
import {
  AFL_SETTINGS,
  type Ends,
  BallState,
  FIELD,
  FreeKick,
  MatchEvent,
  MatchSettings,
  MatchState,
  PlayerRole,
  PlayerState,
  PlayerStats,
  TeamId,
  slotOf,
  totalPoints,
} from './types';
import type { TacticalPhysicsObserver } from './types';
import {
  attackDir,
  attackGoalX,
  attackerAt,
  boundaryCrossing,
  clampInside,
  defendGoalX,
  isOutOfBounds,
} from './field';
import {
  applyFiftyMetrePenalty,
  applyScore,
  checkSixSixSix,
  decideMark,
  decideOutOfBounds,
  decideRunTooFar,
  decideTackle,
  isSetShot,
  makeFreeKick,
  scoreLineOutcome,
  TackleContext,
} from './laws';

export interface RosterEntry {
  name: string;
  number: number;
  role: PlayerRole;
  stats: PlayerStats;
}

export const TEAM_NAMES: [string, string] = ['North Harbour', 'Ironbark City'];

const ROLE_PLAN: PlayerRole[] = [
  'fullback', 'keyDefender', 'keyDefender', 'halfBack', 'halfBack', 'halfBack',
  'midfielder', 'midfielder', 'midfielder', 'midfielder', 'ruck', 'midfielder',
  'halfForward', 'halfForward', 'halfForward', 'keyForward', 'keyForward', 'fullForward',
];

const FIRST_NAMES = [
  'Jack', 'Tom', 'Liam', 'Noah', 'Oliver', 'Harry', 'Cooper', 'Bailey', 'Mitch', 'Luke',
  'Josh', 'Sam', 'Will', 'Charlie', 'Alex', 'Max', 'Ben', 'Jake', 'Toby', 'Oscar',
  'Hugh', 'Finn', 'Ned', 'Rory', 'Darcy', 'Jai', 'Kye', 'Lockie', 'Trent', 'Bailey',
];
const LAST_NAMES = [
  'McKenzie', 'Kelly', 'O’Brien', 'Smith', 'Jones', 'Brown', 'Williams', 'Wilson',
  'Taylor', 'Davies', 'Martin', 'Anderson', 'Walker', 'White', 'Thompson', 'Harris',
  'Nelson', 'Ryan', 'Bennett', 'Foster', 'Grant', 'Palmer', 'Walsh', 'Reid', 'Mills',
  'Pearce', 'Chen', 'Patel', 'Kowalski', 'Villa',
];

function statsFor(role: PlayerRole, rng: () => number): PlayerStats {
  const base = 0.55 + rng() * 0.35;
  const tweak = (v: number) => Math.min(1, Math.max(0.2, v));
  switch (role) {
    case 'ruck':
      return { speed: tweak(base - 0.12), strength: tweak(base + 0.25), kicking: tweak(base - 0.05), marking: tweak(base + 0.2), tackling: tweak(base + 0.1), endurance: tweak(base - 0.1) };
    case 'midfielder':
      return { speed: tweak(base + 0.12), strength: tweak(base), kicking: tweak(base + 0.1), marking: tweak(base - 0.05), tackling: tweak(base + 0.08), endurance: tweak(base + 0.2) };
    case 'keyForward':
    case 'fullForward':
      return { speed: tweak(base), strength: tweak(base + 0.15), kicking: tweak(base + 0.18), marking: tweak(base + 0.22), tackling: tweak(base - 0.05), endurance: tweak(base - 0.05) };
    case 'keyDefender':
    case 'fullback':
      return { speed: tweak(base), strength: tweak(base + 0.15), kicking: tweak(base + 0.05), marking: tweak(base + 0.18), tackling: tweak(base + 0.12), endurance: tweak(base) };
    default:
      return { speed: tweak(base + 0.08), strength: tweak(base), kicking: tweak(base + 0.12), marking: tweak(base + 0.05), tackling: tweak(base + 0.05), endurance: tweak(base + 0.1) };
  }
}

export function mulberry32(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a |= 0;
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

export function buildRoster(team: TeamId, seed: number, bench: number): RosterEntry[] {
  const rng = mulberry32(seed * 1000 + team * 101 + 7);
  const roster: RosterEntry[] = [];
  for (let i = 0; i < 18 + bench; i++) {
    const role = i < 18 ? ROLE_PLAN[i] : 'midfielder';
    roster.push({
      name: `${FIRST_NAMES[Math.floor(rng() * FIRST_NAMES.length)]} ${LAST_NAMES[Math.floor(rng() * LAST_NAMES.length)]}`,
      number: i + 1 + team * 20,
      role,
      stats: statsFor(role, rng),
    });
  }
  return roster;
}

interface PossessionMeta {
  holderSince: number;
  priorOpportunity: boolean;
  metresSinceBounce: number;
  shrugOrFend: boolean;
}

/** Time with the ball that counts as a fair chance to get rid of it. */
const PRIOR_OPPORTUNITY_S = 0.65;
/** How long a goal is celebrated before the ball goes back to the middle. */
export const GOAL_CELEBRATION_S = 3.8;
/** From a tackle that locks the ball in to the ball-up. */
const TACKLE_BALL_UP_S = 1.9;
/** The umpire's throw at a ball-up or throw-in, upwards: it comes down to the ruckmen after about 1.2 s. */
const THROW_UP_SPEED = 6.5;
const THROW_IN_FLIGHT_S = 1.27;
/** How far in from the line a boundary throw-in comes down. */
const THROW_IN_METRES = 10;

export class RulesEngine {
  state: MatchState;
  /** Optional #1007 observation hook; not match state and not used by laws. */
  physicsObserver?: TacticalPhysicsObserver;
  private rng: () => number;
  private possession: PossessionMeta = {
    holderSince: 0,
    priorOpportunity: false,
    metresSinceBounce: 0,
    shrugOrFend: false,
  };
  private phaseTimer = 0;
  /** Seconds until a ball-up or throw-in puts the ball back in play. */
  get restartIn(): number { return this.phaseTimer; }
  private kickInTimer = 0;
  /** The set shot that was his before the siren went. */
  private sirenKick: FreeKick | null = null;
  private celebrationIsGoal = false;
  private celebrationDefendingTeam: TeamId = 1;

  constructor(settings: MatchSettings = AFL_SETTINGS) {
    this.rng = mulberry32(settings.seed);
    this.state = {
      ends: 1,
      settings,
      clock: { quarter: 1, secondsRemaining: settings.quarterSeconds, running: false, timeOn: 0 },
      scores: [{ goals: 0, behinds: 0 }, { goals: 0, behinds: 0 }],
      ball: this.freshBall(),
      players: [],
      phase: 'preMatch',
      freeKick: null,
      restartX: 0,
      restartZ: 0,
      nominatedRucks: [null, null],
      rotations: [0, 0],
      events: [],
      winner: null,
      setShotDeadline: 0,
    };
  }

  private freshBall(): BallState {
    return {
      x: 0, y: 0.3, z: 0,
      vx: 0, vy: 0, vz: 0,
      spin: 0,
      tumble: 0,
      mode: 'dead',
      holderId: null,
      kickedById: null,
      kickedFromX: 0,
      kickedFromZ: 0,
      kickDistance: 0,
      kickedAt: 0,
      touched: false,
      bounced: false,
      lastDisposal: 'none',
      handballedById: null,
    };
  }

  // ------------------------------------------------------------------ setup

  buildTeams(rosters?: [RosterEntry[], RosterEntry[]]): void {
    const [home, away] = rosters ?? [
      buildRoster(0, this.state.settings.seed, this.state.settings.interchange),
      buildRoster(1, this.state.settings.seed, this.state.settings.interchange),
    ];
    this.state.players = [];
    for (const team of [0, 1] as TeamId[]) {
      const roster = team === 0 ? home : away;
      roster.forEach((entry, i) => {
        this.state.players.push({
          id: team * 100 + i,
          team,
          number: entry.number,
          name: entry.name,
          role: entry.role,
          stats: entry.stats,
          distanceRun: 0,
          stamina: 1,
          slot: i,
          sprintRamp: 0,
          tackleCooldown: 0,
          x: 0,
          z: 0,
          y: 0,
          vx: 0,
          vy: 0,
          vz: 0,
          facing: team === 0 ? 0 : Math.PI,
          onBench: i >= 18,
        });
      });
    }
  }

  startMatch(): void {
    this.state.ends = 1;
    this.state.clock.quarter = 1;
    this.state.clock.secondsRemaining = this.state.settings.quarterSeconds;
    this.state.scores = [{ goals: 0, behinds: 0 }, { goals: 0, behinds: 0 }];
    this.beginQuarter();
    this.emit({ type: 'centreBallUp', x: 0, z: 0 });
  }

  private beginQuarter(): void {
    this.state.clock.running = false;
    this.state.clock.timeOn = 0;
    this.state.phase = 'centreBallUp';
    this.phaseTimer = 1.6;
    this.state.restartX = 0;
    this.state.restartZ = 0;
    this.setupSixSixSix();
  }

  /** Place players in the 6-6-6 formation for a centre ball-up, matched to roles. */
  setupSixSixSix(): void {
    for (const team of [0, 1] as const) {
      const dir = attackDir(team, this.state.ends);
      const on = this.state.players.filter((p) => p.team === team && !p.onBench);
      // 6 defenders inside defensive 50, 6 mids/ruck in middle, 6 forwards inside attacking 50.
      const defendSlots: { x: number; z: number }[] = [
        { x: -dir * 80, z: 0 },    // fullback
        { x: -dir * 72, z: -13 },  // keyDefender
        { x: -dir * 72, z: 13 },   // keyDefender
        { x: -dir * 60, z: -26 },  // halfBack
        { x: -dir * 60, z: 0 },    // halfBack
        { x: -dir * 60, z: 26 },   // halfBack
      ];
      // Middle corridor: every slot >= 50 m from BOTH goals with slack for +/-1 m jitter.
      const midSlots: { x: number; z: number }[] = [
        { x: 0, z: -28 },          // wing
        { x: 0, z: 28 },           // wing
        { x: -dir * 10, z: -8 },   // midfielder
        { x: -dir * 10, z: 8 },    // midfielder
        { x: -dir * 3, z: 0 },     // ruck near centre circle
        { x: dir * 12, z: 0 },     // midfielder
      ];
      const forwardSlots: { x: number; z: number }[] = [
        { x: dir * 60, z: -26 },   // halfForward
        { x: dir * 60, z: 0 },     // halfForward
        { x: dir * 60, z: 26 },    // halfForward
        { x: dir * 72, z: -13 },   // keyForward
        { x: dir * 72, z: 13 },    // keyForward
        { x: dir * 80, z: 0 },     // fullForward
      ];
      const buckets: Record<'def' | 'mid' | 'fwd', PlayerState[]> = { def: [], mid: [], fwd: [] };
      for (const p of on) {
        if (p.role === 'fullback' || p.role === 'keyDefender' || p.role === 'halfBack') buckets.def.push(p);
        else if (p.role === 'halfForward' || p.role === 'keyForward' || p.role === 'fullForward') buckets.fwd.push(p);
        else buckets.mid.push(p);
      }
      const assign = (group: PlayerState[], slots: { x: number; z: number }[]) => {
        group.forEach((p, i) => {
          const s = slots[i % slots.length];
          p.x = s.x + (this.rng() - 0.5) * 2;
          p.z = s.z + (this.rng() - 0.5) * 2;
          this.physicsObserver?.(p.id, 'restart_placement', 'authoritative 6-6-6 restart slot');
          p.vx = 0;
          p.vz = 0;
          p.y = 0;
        });
      };
      // Handle custom/unbalanced rosters cleanly by filling standard 6-6-6 buckets if needed.
      if (buckets.def.length === 6 && buckets.mid.length === 6 && buckets.fwd.length === 6) {
        // Put ruck specifically on the centre-circle slot (index 4).
        const ruckIdx = buckets.mid.findIndex((p) => p.role === 'ruck');
        if (ruckIdx >= 0 && ruckIdx !== 4) {
          const tmp = buckets.mid[4];
          buckets.mid[4] = buckets.mid[ruckIdx];
          buckets.mid[ruckIdx] = tmp;
        }
        assign(buckets.def, defendSlots);
        assign(buckets.mid, midSlots);
        assign(buckets.fwd, forwardSlots);
      } else {
        const allSlots = [...defendSlots, ...midSlots, ...forwardSlots];
        assign(on, allSlots);
      }
    }
    // Team 1 stands on the half-turn of team 0, including the opening jitter.
    // The away rng draws above are still consumed so later calls stay in order.
    for (const home of this.state.players) {
      if (home.team !== 0 || home.onBench) continue;
      const away = this.state.players.find((p) => p.team !== home.team && !p.onBench && slotOf(p) === slotOf(home));
      if (!away) continue;
      away.x = -home.x;
      away.z = -home.z;
      this.physicsObserver?.(away.id, 'restart_placement', 'authoritative mirrored 6-6-6 restart slot');
      away.vx = 0;
      away.vz = 0;
      away.y = 0;
    }
    // Audit self-check: the placement must satisfy the 6-6-6 law it implements.
    for (const team of [0, 1] as TeamId[]) {
      const check = checkSixSixSix(this.state.players, team, this.state.ends);
      if (!check.ok) {
        console.warn(
          `[laws] 6-6-6 centre placement violated for team ${team}:`,
          check,
        );
      }
    }
  }

  // ----------------------------------------------------------------- clock

  step(dt: number): void {
    const s = this.state;
    const phaseAtStart = s.phase;

    switch (s.phase) {
      case 'centreBallUp':
      case 'ballUp':
      case 'throwIn':
        this.phaseTimer -= dt;
        if (this.phaseTimer <= 0) this.completeRestart();
        break;
      case 'scoreCelebration':
        this.phaseTimer -= dt;
        if (this.phaseTimer <= 0) this.completeCelebration();
        break;
      case 'quarterBreak':
        this.phaseTimer -= dt;
        if (this.phaseTimer <= 0) this.startNextQuarter();
        break;
      case 'freeKick':
      case 'kickIn':
        if (s.freeKick) {
          s.freeKick.shotClock -= dt;
          if (s.phase === 'kickIn') this.kickInTimer += dt;
          if (s.freeKick.shotClock <= 0) this.shotClockExpired();
        }
        break;
      default:
        break;
    }

    // The 20-minute clock runs while the ball is live (and while a free kick
    // is being taken — matches "20 min + time on", where the clock stops for
    // scores, quarter breaks and injuries). The clock state at the START of
    // the step decides, so a restart completed mid-step doesn't eat time.
    const running =
      phaseAtStart === 'live' ||
      phaseAtStart === 'freeKick' ||
      phaseAtStart === 'kickIn' ||
      phaseAtStart === 'ballUp' ||
      phaseAtStart === 'throwIn';
    s.clock.running = running || s.phase === 'live';
    if (s.clock.siren) {
      if (!this.kickStillToSettle()) this.endQuarter();
    } else if (running) {
      s.clock.secondsRemaining -= dt;
      if (s.clock.secondsRemaining <= 0) {
        s.clock.secondsRemaining = 0;
        this.sirenKick = s.phase === 'freeKick' && s.freeKick?.isSetShot ? s.freeKick : null;
        if (this.kickStillToSettle()) {
          s.clock.siren = true;
          this.emit({ type: 'siren', text: 'quarter' });
        } else {
          this.endQuarter();
        }
      }
    } else if (
      phaseAtStart !== 'quarterBreak' &&
      phaseAtStart !== 'preMatch' &&
      phaseAtStart !== 'matchEnd'
    ) {
      s.clock.timeOn += dt;
    }

    // Prior opportunity accrues while holding the ball (PRIOR_OPPORTUNITY_S, or a shrug).
    const b = s.ball;
    if (b.mode === 'held' && b.holderId !== null) {
      if (s.clock.secondsRemaining >= 0 && this.possession.holderSince >= 0) {
        const held = this.elapsedHeld();
        if (held > PRIOR_OPPORTUNITY_S) this.possession.priorOpportunity = true;
      }
    }
  }

  /**
   * Law 16.5: the siren does not cancel a score from a mark or free kick given
   * before it, or from a ball already on its way. Anything else ends the quarter.
   */
  private kickStillToSettle(): boolean {
    const s = this.state;
    if (s.phase === 'scoreCelebration') return true;
    if (s.phase === 'freeKick') return s.freeKick !== null && s.freeKick === this.sirenKick;
    const b = s.ball;
    return s.phase === 'live' && b.mode === 'loose' && b.lastDisposal !== 'none' && b.kickedById !== null
      && Math.hypot(b.vx, b.vy, b.vz) > 1;
  }

  private elapsedHeld(): number {
    return this.state.settings.quarterSeconds - this.state.clock.secondsRemaining - this.possession.holderSince;
  }

  // ------------------------------------------------------------ restarts

  private completeRestart(): void {
    const s = this.state;
    const b = s.ball;
    b.mode = 'loose';
    b.holderId = null;
    b.lastDisposal = 'none';
    b.touched = false;
    b.bounced = false;
    b.kickDistance = 0;
    b.kickedById = null;
    b.handballedById = null;
    if (s.phase === 'throwIn') {
      // Back over the boundary umpire's head, dropping where the ruckmen meet it.
      b.y = 2.4;
      b.vx = 0;
      b.vy = THROW_UP_SPEED;
      b.vz = (s.restartZ - b.z) / THROW_IN_FLIGHT_S;
    } else {
      b.x = s.restartX;
      b.z = s.restartZ;
      b.y = 2.1;
      b.vx = (this.rng() - 0.5) * 0.5;
      b.vy = THROW_UP_SPEED;
      b.vz = (this.rng() - 0.5) * 0.5;
    }
    s.phase = 'live';
    s.freeKick = null;
  }

  private completeCelebration(): void {
    const s = this.state;
    if (s.phase === 'matchEnd') return;
    if (s.clock.siren) { this.endQuarter(); return; }
    // Goal → centre ball-up. Behind → kick-in by the defending team.
    if (!this.celebrationIsGoal) {
      this.startKickIn(this.celebrationDefendingTeam);
    } else {
      s.phase = 'centreBallUp';
      this.phaseTimer = 1.4;
      s.restartX = 0;
      s.restartZ = 0;
      this.setupSixSixSix();
    }
  }

  startKickIn(defendingTeam: TeamId): void {
    const s = this.state;
    const gx = defendGoalX(defendingTeam, s.ends);
    s.phase = 'kickIn';
    this.kickInTimer = 0;
    const taker = this.nearestPlayer(defendingTeam, gx, 0, true);
    const spot = clampInside(gx + attackDir(defendingTeam, s.ends) * 6, 0);
    if (taker) {
      taker.x = spot.x;
      taker.z = spot.z;
      this.physicsObserver?.(taker.id, 'restart_placement', 'authoritative kick-in taker placement');
      this.giveBallTo(taker.id);
    }
    s.freeKick = makeFreeKick(defendingTeam, taker ? taker.id : -1, spot.x, spot.z, 'advantage', {
      shotClock: FIELD.restartSeconds,
    });
    this.emit({ type: 'kickIn', team: defendingTeam, playerId: taker?.id, x: spot.x, z: spot.z });
  }

  startBallUp(x: number, z: number, throwIn = false): void {
    const s = this.state;
    const line = clampInside(x, z);
    const inward = Math.min(THROW_IN_METRES, Math.abs(line.z) * 0.5);
    const spot = throwIn ? { x: line.x, z: line.z - Math.sign(line.z) * inward } : line;
    s.restartX = spot.x;
    s.restartZ = spot.z;
    s.phase = throwIn ? 'throwIn' : 'ballUp';
    this.phaseTimer = throwIn ? 1.6 : 1.4;
    s.freeKick = null;
    const b = s.ball;
    b.mode = 'dead';
    b.holderId = null;
    b.x = line.x;
    b.z = line.z;
    b.y = 2.0;
    this.emit({ type: throwIn ? 'throwIn' : 'ballUp', x: spot.x, z: spot.z });
  }

  /** Bring the ball back into play after a mark or free kick. */
  awardFreeKick(fk: FreeKick): void {
    const s = this.state;
    s.freeKick = fk;
    s.phase = 'freeKick';
    s.clock.running = true;
    const taker = s.players.find((p) => p.id === fk.takerId);
    if (taker) {
      taker.x = fk.x;
      taker.z = fk.z;
      this.physicsObserver?.(taker.id, 'restart_placement', 'authoritative free-kick taker placement');
      this.giveBallTo(taker.id);
    } else if (s.players.length > 0) {
      // pick the nearest eligible player to take it
      const t = this.nearestPlayer(fk.team, fk.x, fk.z, true);
      if (t) {
        fk.takerId = t.id;
        t.x = fk.x;
        t.z = fk.z;
        this.physicsObserver?.(t.id, 'restart_placement', 'authoritative free-kick taker placement');
        this.giveBallTo(t.id);
      }
    }
    fk.isSetShot = isSetShot(fk, s.ends);
    if (fk.isSetShot) {
      fk.shotClock = Math.max(fk.shotClock, FIELD.setShotSeconds);
      s.setShotDeadline = s.clock.secondsRemaining - fk.shotClock;
    }
    this.emit({
      type: 'freeKick',
      team: fk.team,
      playerId: fk.takerId,
      x: fk.x,
      z: fk.z,
      text: fk.reason,
    });
    if (fk.fiftyMetres) this.emit({ type: 'fiftyMetres', team: fk.team, playerId: fk.takerId });
  }

  private shotClockExpired(): void {
    const s = this.state;
    const fk = s.freeKick;
    if (!fk) return;
    // Delay of play: umpire balls it up (or, on a kick-in, free kick against).
    if (s.phase === 'kickIn') {
      const other: TeamId = fk.team === 0 ? 1 : 0;
      const spot = clampInside(fk.x, fk.z);
      this.awardFreeKick(
        makeFreeKick(other, -1, spot.x, spot.z, 'kickInNotCleared')
      );
      return;
    }
    this.startBallUp(fk.x, fk.z);
    this.emit({ type: 'hold', text: 'Time!' });
  }

  // ------------------------------------------------------------- possession

  giveBallTo(playerId: number): void {
    const s = this.state;
    const p = s.players.find((x) => x.id === playerId);
    if (!p) return;
    const b = s.ball;
    b.mode = 'held';
    b.holderId = playerId;
    b.x = p.x;
    b.z = p.z;
    b.y = 1.1;
    b.vx = 0;
    b.vy = 0;
    b.vz = 0;
    b.kickDistance = 0;
    this.possession = {
      holderSince: this.state.settings.quarterSeconds - this.state.clock.secondsRemaining,
      priorOpportunity: false,
      metresSinceBounce: 0,
      shrugOrFend: false,
    };
  }

  /** Player gained possession in open play (pickup or short handball receive). */
  onPossessionGained(playerId: number): void {
    const wasLive = this.state.phase === 'live';
    this.giveBallTo(playerId);
    if (!wasLive && (this.state.phase === 'freeKick' || this.state.phase === 'kickIn')) {
      // picked up during a set-up — ignore
      return;
    }
  }

  onBounce(playerId: number): void {
    if (this.state.ball.holderId === playerId) {
      this.possession.metresSinceBounce = 0;
    }
    this.state.ball.bounced = true;
    this.emit({ type: 'stat', playerId, text: 'bounce' });
  }

  onTouchDown(playerId: number): void {
    if (this.state.ball.holderId === playerId) {
      this.possession.metresSinceBounce = 0;
    }
  }

  onShrugOrFend(playerId: number): void {
    if (this.state.ball.holderId === playerId) {
      this.possession.shrugOrFend = true;
      this.possession.priorOpportunity = true; // 2026: a shrug is prior opportunity
    }
  }

  /** Accumulate run-with-ball distance; enforces the 15 m bounce law. */
  onRunMetres(playerId: number, metres: number): void {
    const b = this.state.ball;
    if (b.holderId !== playerId) return;
    this.possession.metresSinceBounce += metres;
    const call = decideRunTooFar(this.possession.metresSinceBounce, false);
    if (call.kind === 'freeKick') {
      const p = this.state.players.find((x) => x.id === playerId);
      if (p) {
        const other: TeamId = p.team === 0 ? 1 : 0;
        this.awardFreeKick(makeFreeKick(other, -1, p.x, p.z, 'runningTooFar'));
      }
    }
  }

  onKick(playerId: number, opts: { handball?: boolean } = {}): void {
    const s = this.state;
    const b = s.ball;
    const p = s.players.find((x) => x.id === playerId);
    if (!p) return;
    b.mode = 'loose';
    b.holderId = null;
    b.lastDisposal = opts.handball ? 'handball' : 'kick';
    b.kickedById = playerId;
    b.handballedById = opts.handball ? playerId : null;
    b.kickedFromX = p.x;
    b.kickedFromZ = p.z;
    b.kickDistance = 0;
    b.touched = false;
    b.bounced = false;
    b.kickedAt = s.settings.quarterSeconds - s.clock.secondsRemaining;
    if (s.phase === 'freeKick' || s.phase === 'kickIn') {
      s.phase = 'live';
      s.freeKick = null;
      this.emit({ type: 'playOn', playerId });
    }
    this.possession.metresSinceBounce = 0;
    this.emit({ type: 'stat', playerId, text: opts.handball ? 'handball' : 'kick' });
  }

  /** Ball caught in flight — checks the mark. */
  onBallCaught(playerId: number): void {
    const s = this.state;
    const p = s.players.find((x) => x.id === playerId);
    if (!p) return;
    // Snapshot the flight BEFORE giving up the ball (giveBallTo resets meta).
    const snapshot: BallState = { ...s.ball, mode: 'held', holderId: playerId };
    const decision = decideMark(snapshot, p);
    this.giveBallTo(playerId);
    if (decision.kind === 'mark') {
      this.emit({ type: 'mark', team: p.team, playerId, x: p.x, z: p.z });
      this.awardFreeKick(
        makeFreeKick(p.team, playerId, p.x, p.z, 'mark', { isMark: true })
      );
    }
  }

  /** He has pushed a tackler off: that was his chance to get rid of it (Law 1.1). */
  onFendOff(carrierId: number): void {
    if (this.state.ball.holderId !== carrierId) return;
    this.possession.shrugOrFend = true;
    this.emit({ type: 'stat', playerId: carrierId, text: 'fendOff' });
  }

  onTackle(tacklerId: number, carrierId: number, ctx: TackleContext): void {
    const s = this.state;
    const tackler = s.players.find((p) => p.id === tacklerId);
    const carrier = s.players.find((p) => p.id === carrierId);
    if (!tackler || !carrier) return;

    const prior = this.possession.priorOpportunity || this.possession.shrugOrFend;
    const decision = decideTackle(tackler, carrier, {
      ...ctx,
      priorOpportunity: prior || ctx.priorOpportunity,
    });

    switch (decision.kind) {
      case 'holdingTheBall':
      case 'incorrectDisposal':
        this.emit({ type: 'tackle', playerId: tacklerId, x: carrier.x, z: carrier.z });
        this.awardFreeKick(
          // Taken from where he made the tackle, so he is not moved on top of his man.
          makeFreeKick(tackler.team, tacklerId, tackler.x, tackler.z,
            decision.kind === 'holdingTheBall' ? 'holdingTheBall' : 'throwing')
        );
        break;
      case 'highTackle':
      case 'pushInTheBack':
        this.emit({ type: 'tackle', playerId: tacklerId });
        this.awardFreeKick(
          makeFreeKick(carrier.team, carrierId, carrier.x, carrier.z,
            decision.kind === 'highTackle' ? 'highTackle' : 'pushInTheBack')
        );
        break;
      case 'legalTacklePlayOn': {
        // Knocked out as he disposed of it: nobody's ball, and play goes on.
        this.emit({ type: 'tackle', playerId: tacklerId });
        const b = s.ball;
        b.mode = 'loose';
        b.holderId = null;
        b.lastDisposal = 'none';
        b.kickedById = null; // knocked out of him: nobody disposed of it
        b.handballedById = null;
        b.touched = true;
        b.bounced = false;
        b.kickDistance = 0;
        break;
      }
      case 'noPriorBallUp': {
        this.emit({ type: 'tackle', playerId: tacklerId });
        // Clear of the two on the ground, and long enough for the umpire to get the ball off them.
        const out = Math.hypot(carrier.x, carrier.z) || 1;
        this.startBallUp(carrier.x - (carrier.x / out) * 2.5, carrier.z - (carrier.z / out) * 2.5);
        this.phaseTimer = TACKLE_BALL_UP_S;
        break;
      }
    }
  }

  /** An opponent infringed inside the protected area or interfered → 50 m. */
  onProtectedAreaBreach(playerId: number): void {
    const s = this.state;
    const fk = s.freeKick;
    if (!fk) return;
    const p = s.players.find((x) => x.id === playerId);
    if (!p || p.team === fk.team) return;
    const upgraded = applyFiftyMetrePenalty(fk, this.state.ends);
    upgraded.reason = 'protectedArea';
    this.awardFreeKick(upgraded);
  }

  onInterferenceAfterMark(playerId: number): void {
    this.onProtectedAreaBreach(playerId);
  }

  // ------------------------------------------------------------ ball flight

  /** Called by the sim each frame the ball is loose: tracks flight distance. */
  onBallFlight(dt: number): void {
    const b = this.state.ball;
    if (b.mode === 'loose' && b.lastDisposal !== 'none') {
      b.kickDistance += Math.hypot(b.vx, b.vy, b.vz) * dt;
    }
  }

  onBallTouched(playerId: number): void {
    this.state.ball.touched = true;
    this.emit({ type: 'touch', playerId });
  }

  onBallBounced(): void {
    this.state.ball.bounced = true;
    this.state.ball.kickDistance = 0; // a bounce ends the "air distance"
    this.state.ball.touched = this.state.ball.touched || false;
    // After the bounce the ball can no longer be marked, and OOB rules change.
  }

  /**
   * The whole ball crossed the boundary line (not the goal line).
   * `prev` is the previous in-bounds position for the crossing point.
   */
  onBoundaryCrossed(
    prevX: number,
    prevZ: number,
    crossed: { x: number; z: number },
    smotheredOrDeflected: boolean,
    deliberate: boolean
  ): void {
    const s = this.state;
    const b = s.ball;
    const crossing = boundaryCrossing(prevX, prevZ, crossed.x, crossed.z);
    const holder = b.holderId !== null ? s.players.find((p) => p.id === b.holderId) : null;
    const lastTouchTeam: TeamId | null =
      holder?.team ??
      (b.kickedById !== null
        ? s.players.find((p) => p.id === b.kickedById)?.team ?? null
        : null);

    const decision = decideOutOfBounds(
      b,
      crossing.x,
      crossing.z,
      lastTouchTeam,
      smotheredOrDeflected,
      deliberate
    );
    b.mode = 'dead';
    b.holderId = null;

    switch (decision.kind) {
      case 'outOnTheFull':
      case 'lastDisposal':
      case 'deliberate': {
        this.emit({
          type: decision.kind === 'outOnTheFull' ? 'outOnTheFull' : 'lastDisposal',
          team: decision.toTeam,
          x: decision.x,
          z: decision.z,
          text: decision.kind,
        });
        const taker = this.nearestPlayer(decision.toTeam, decision.x, decision.z, true);
        this.awardFreeKick(
          makeFreeKick(decision.toTeam, taker ? taker.id : -1, decision.x, decision.z,
            decision.kind === 'outOnTheFull'
              ? 'outOnTheFull'
              : decision.kind === 'lastDisposal'
                ? 'lastDisposalOOB'
                : 'deliberateOOB')
        );
        break;
      }
      case 'throwIn':
        this.startBallUp(decision.x, decision.z, true);
        break;
    }
    void isOutOfBounds;
  }

  /**
   * The ball crossed the goal line (between the behind posts) or hit a post.
   * `endX` sign: +1 = east goal line, -1 = west.
   */
  onGoalLineCrossed(
    crossX: number,
    crossZ: number,
    opts: { postHit?: 'goalPost' | 'behindPost'; deliberateRush?: boolean } = {}
  ): void {
    const s = this.state;
    const b = s.ball;

    const scoringTeam: TeamId = attackerAt(crossX, s.ends);
    const otherTeam: TeamId = scoringTeam === 0 ? 1 : 0;

    // Physics may report a post strike; the pure law function classifies the
    // crossing either way, and both agree on the scoring outcome (a post hit
    // is a behind for the attacking side). One source of truth, fully tested.
    const kicker = b.kickedById === null ? undefined : s.players.find((p) => p.id === b.kickedById);
    const classify = (z: number) => scoreLineOutcome(b, crossX, z, kicker?.team ?? null, opts.deliberateRush ?? false, s.ends);
    let outcome = classify(crossZ);
    if (outcome.kind === 'none' && opts.postHit) {
      // The physics post is a little wider (0.45 m) than the law's (0.3 m), so a
      // strike on the outside of a behind post came back as no outcome at all.
      const post = opts.postHit === 'goalPost' ? FIELD.goalPostHalf : FIELD.behindPostHalf;
      outcome = classify(Math.sign(crossZ) * post);
    }
    // Nothing happened, so play goes on. Killing the ball here left the match
    // frozen in live play until the siren.
    if (outcome.kind === 'none') return;

    b.mode = 'dead';
    b.holderId = null;

    switch (outcome.kind) {
      case 'behindPostOnFull': {
        // Behind post on the full → free kick to the opposition beside the post.
        this.emit({ type: 'outOnTheFull', team: outcome.freeKickTeam, x: crossX, z: crossZ });
        const taker = this.nearestPlayer(outcome.freeKickTeam, crossX, crossZ, true);
        this.awardFreeKick(
          makeFreeKick(outcome.freeKickTeam, taker ? taker.id : -1, crossX, crossZ, 'outOnTheFull')
        );
        return;
      }
      case 'behindPostBounced': {
        this.startBallUp(crossX, crossZ, true);
        return;
      }
      case 'goalPost': {
        applyScore(s.scores, outcome);
        this.emit({ type: 'behind', team: outcome.behindTeam, points: 1, x: crossX, z: crossZ });
        this.celebrate(false, otherTeam);
        return;
      }
      case 'goal': {
        applyScore(s.scores, outcome);
        this.emit({ type: 'goal', team: outcome.team, playerId: kicker?.id, points: 6, x: crossX, z: crossZ });
        this.celebrate(true, otherTeam);
        return;
      }
      case 'behind': {
        applyScore(s.scores, outcome);
        this.emit({ type: 'behind', team: outcome.team, points: 1, x: crossX, z: crossZ });
        if (opts.deliberateRush) {
          // Law 18.11.3: from the middle of the goal line, or where it crossed the behind line.
          const gx = attackGoalX(scoringTeam, s.ends);
          const spot = { x: gx - Math.sign(gx), z: Math.abs(crossZ) <= FIELD.goalPostHalf ? 0 : crossZ };
          const taker = this.nearestPlayer(scoringTeam, spot.x, spot.z, true);
          this.awardFreeKick(
            makeFreeKick(scoringTeam, taker ? taker.id : -1, spot.x, spot.z, 'deliberateRushedBehind')
          );
          return;
        }
        this.celebrate(false, otherTeam);
        return;
      }
    }
  }

  private celebrate(wasGoal: boolean, defendingTeam: TeamId): void {
    const s = this.state;
    s.phase = 'scoreCelebration';
    this.phaseTimer = wasGoal ? 2.6 : 1.1;
    this.celebrationIsGoal = wasGoal;
    this.celebrationDefendingTeam = defendingTeam;
    s.clock.running = false;
    this.emit({ type: 'siren', text: 'score' });
  }

  // ------------------------------------------------------------- quarters

  private endQuarter(): void {
    const s = this.state;
    s.phase = 'quarterBreak';
    s.clock.running = false;
    s.clock.siren = false;
    s.freeKick = null;
    this.sirenKick = null;
    this.phaseTimer = 6.0;
    s.ball.mode = 'dead';
    s.ball.holderId = null;
    this.emit({ type: 'quarterEnd', text: `Q${s.clock.quarter}` });
    if (s.clock.quarter >= s.settings.quarters) {
      this.emit({ type: 'siren', text: 'final' });
    }
  }

  private startNextQuarter(): void {
    const s = this.state;
    if (s.clock.quarter >= s.settings.quarters) {
      s.phase = 'matchEnd';
      const m = totalPoints(s.scores[0]) - totalPoints(s.scores[1]);
      s.winner = m === 0 ? null : m > 0 ? 0 : 1;
      this.emit({ type: 'matchEnd', text: s.winner === null ? 'draw' : `team${s.winner}` });
      return;
    }
    s.clock.quarter += 1;
    s.ends = -s.ends as Ends; // Law 12.1
    s.clock.secondsRemaining = s.settings.quarterSeconds;
    s.clock.timeOn = 0;
    this.beginQuarter();
    this.emit({ type: 'centreBallUp', x: 0, z: 0 });
  }

  // -------------------------------------------------------------- utilities

  nearestPlayer(team: TeamId, x: number, z: number, excludeBench = true): PlayerState | null {
    let best: PlayerState | null = null;
    let bestD = Infinity;
    for (const p of this.state.players) {
      if (p.team !== team) continue;
      if (excludeBench && p.onBench) continue;
      const d = (p.x - x) ** 2 + (p.z - z) ** 2;
      if (d < bestD) {
        bestD = d;
        best = p;
      }
    }
    return best;
  }

  nearestToBall(): PlayerState | null {
    const b = this.state.ball;
    return this.nearestPlayer(0, b.x, b.z) ?? this.nearestPlayer(1, b.x, b.z);
  }

  /** A goal with somebody to run to: give them time to get there. */
  celebrateGoal(): void {
    if (this.state.phase === 'scoreCelebration') this.phaseTimer = GOAL_CELEBRATION_S;
  }

  /** The player has seen enough of the celebration. */
  cutCelebration(): void {
    if (this.state.phase === 'scoreCelebration') this.phaseTimer = Math.min(this.phaseTimer, 0.05);
  }

  callPlayOn(): void {
    const s = this.state;
    if (s.phase === 'freeKick' || s.phase === 'kickIn') {
      s.phase = 'live';
      s.freeKick = null;
      this.possession.priorOpportunity = true; // he had the kick to himself (Law 1.1)
      this.emit({ type: 'playOn' });
    }
  }

  drainEvents(): MatchEvent[] {
    const ev = this.state.events;
    this.state.events = [];
    return ev;
  }

  emit(e: MatchEvent): void {
    this.state.events.push(e);
  }

  /** Human/AI helper: where should a kick for goal be aimed? */
  targetGoalPoint(team: TeamId): { x: number; z: number } {
    return { x: attackGoalX(team, this.state.ends), z: 0 };
  }

  /**
   * Perform an interchange rotation for `team` (2026: 5-player bench, 75-rotation cap).
   * Returns false if the cap is reached, either player is ineligible, or `offPlayerId` holds the ball.
   */
  interchange(team: TeamId, offPlayerId: number, onPlayerId: number): boolean {
    const s = this.state;
    if (s.rotations[team] >= s.settings.rotationCap) return false;
    if (s.ball.mode === 'held' && s.ball.holderId === offPlayerId) return false;
    const off = s.players.find((p) => p.id === offPlayerId && p.team === team && !p.onBench);
    const on = s.players.find((p) => p.id === onPlayerId && p.team === team && p.onBench);
    if (!off || !on) return false;
    on.x = off.x;
    on.z = off.z;
    this.physicsObserver?.(on.id, 'restart_placement', 'authoritative interchange entry placement');
    on.y = 0;
    on.vx = 0;
    on.vy = 0;
    on.vz = 0;
    on.facing = off.facing;
    // He takes over the job as well as the spot.
    [on.slot, off.slot] = [slotOf(off), slotOf(on)];
    [on.role, off.role] = [off.role, on.role];
    on.down = false;
    off.onBench = true;
    off.vx = 0;
    off.vy = 0;
    off.vz = 0;
    on.onBench = false;
    s.rotations[team] += 1;
    return true;
  }
}
