/**
 * MatchSim — the gameplay layer: player kinematics, ball physics, contests,
 * tackles and the human control model, all driven through the RulesEngine so
 * every outcome follows the laws of the game.
 */
import {
  AI_DISPOSAL_WINDUP_S,
  BallState,
  DisposalWindup,
  FIELD,
  FreeKick,
  MatchEvent,
  MatchSettings,
  PLAYER_HANDBALL_WINDUP_S,
  PlayerState,
  TeamId,
  playerKickWindup,
} from '../rules/types';
import { attackDir, attackGoalX, attackerAt, clampInside, defendGoalX, isOutOfBounds } from '../rules/field';
import { stepLocomotion } from './locomotion';
import { goalWindow, normalSample, kickSpread } from './shot';
import { TeamPlan } from './teamPlan';
import { CARRIER_DOWN_S, TACKLER_DOWN_S, TackleFalls } from './tackleFall';
import { RuckContest, type RuckInput } from './ruckContest';
import { TackleProbe } from './tackleProbe';
import { BREAK_REST, planChanges, restOnBench, tire } from './interchange';
import { HUDDLE_GAP, celebratingTogether, celebrationMove, startCelebration } from './celebration';
import { RUN_UP_METRES, manOnTheMark, pickManOnTheMark, runUp } from './setShot';
import { RulesEngine } from '../rules/engine';
import { isDeliberateRush } from '../rules/laws';
import { launchHandball, launchKick, stepBall, predictDrop } from './ball';
import { AiContext, AiIntent, Difficulty, aiIntentFor, emptyIntent, takesSetShot } from './ai';
import { mulberry32 } from '../rules/engine';
import type { TacticalDecisionObserver, TacticalPhysicsObserver } from '../rules/types';

export interface HumanIntent {
  moveX: number;
  moveZ: number;
  sprint: boolean;
  kickHeld: boolean;
  kickReleased: boolean;
  handball: boolean;
  tackle: boolean;
  switchPlayer: boolean;
  bounce: boolean;
  /** Aim offset -1..1 (set shots): positive aims toward +z. */
  aimZ: number;
}

export function emptyHumanIntent(): HumanIntent {
  return {
    moveX: 0, moveZ: 0, sprint: false,
    kickHeld: false, kickReleased: false,
    handball: false, tackle: false, switchPlayer: false, bounce: false,
    aimZ: 0,
  };
}

export const CATCH_RADIUS = 1.45;
const CPU_TACKLE_RANGE = 1.95;
const CPU_TACKLE_COMMIT_TIME = 0.3;
const CPU_TACKLE_COOLDOWN = 0.9;
const HUMAN_TACKLE_RADIUS = 2.15;
/** Seconds after getting up before a player goes into another tackle. */
const WINDED_S = 3;
/** A defender this far from the ball carrier is no use to the player any more. */
const LOST_HIM_METRES = 16;
/** How far the player's kicks stray beside a computer player's: help on the easier settings, none on the hardest. */
const PLAYER_KICK_SPREAD: Record<Difficulty, number> = { rookie: 0.6, club: 0.8, afl: 1 };
/** A pass is weighted to a team-mate with time to run onto it; a shot has to split two posts. */
const FIELD_KICK_SPREAD = 0.57;
/** A step over the mark, or this far off the line behind it, is playing on. */
const PLAY_ON_OVER = 1;
const PLAY_ON_WIDE = 2.5;
const MARK_GRACE_S = 0.8;
/** Lining one up, the player's man waits here with the kick held, metres behind the mark. */
const HOLD_SHORT_METRES = 3;
const SPILL_CHANCE = 0.8;
/** A kick is still climbing off the boot for this far. */
const OFF_THE_BOOT_METRES = 6;
/** A fist reaches further than two hands; bodies are also held ~1.7 m apart. */
export const SPOIL_RADIUS = 2.4;
/** Chance an evenly matched opponent in the contest spoils a mark. */
const SPOIL_CHANCE = 0.65;
/** Added to that when the man under the ball is within range of goal. */
const DEEP_SPOIL = 0.5;
/** The lowest a kick can be marked, metres. */
export const CHEST_MARK_Y = 1.0;
/** The highest, metres. */
export const OVERHEAD_REACH_Y = 2.65;
/** Share of his pace a runner keeps while he gets rid of it. */
const RUNNING_KICK_PACE = 0.95;
/** The law allows 15 m; he bounces it with a stride in hand. */
const BOUNCE_AT_METRES = 14.2;
/** He can only fend a man he can see: the cosine of the angle off the way he faces. */
const FEND_CONE = -0.1;
const FEND_MIN_PACE = 3;
const FEND_PUSH = 3.5;
/** On top of the chance a tackle slides off anyway, for the strongest runner. */
const FEND_EXTRA = 0.35;
/** He runs on this long before a computer player gets rid of it, so the arm is seen out. */
const FEND_ARM_S = 0.55;
/** The player's own fend: how long before the tackle it may be pressed, how often, and how well it works. */
const FEND_WINDOW_S = 0.35;
const FEND_AGAIN_S = 1;
const FEND_TIMED_CHANCE = 0.65;
/** Opponents under a dropping ball may stand this close. */
const SHOULDER_TO_SHOULDER = 0.9;
const CONTEST_METRES = 3;
// Keep bodies from stacking, but stay below the tackle range (1.55 m) so the
// contest resolves — and resolve softly so a standing player isn't bulldozed.
const SEPARATION_RADIUS = 0.85;


/** Squared intent magnitude (no sqrt) — cheap ramp gate. */
function mag2(intent: { moveX: number; moveZ: number }): number {
  return intent.moveX * intent.moveX + intent.moveZ * intent.moveZ;
}

/** Distance from point (px,pz) to segment (ax,az)-(bx,bz). */
function pointSegDist(px: number, pz: number, ax: number, az: number, bx: number, bz: number): number {
  const abx = bx - ax;
  const abz = bz - az;
  const len2 = abx * abx + abz * abz;
  if (len2 < 1e-6) return Math.hypot(px - ax, pz - az);
  let t = ((px - ax) * abx + (pz - az) * abz) / len2;
  t = Math.max(0, Math.min(1, t));
  return Math.hypot(px - (ax + abx * t), pz - (az + abz * t));
}

export class MatchSim {
  engine: RulesEngine;
  difficulty: Difficulty;
  humanTeam: TeamId;
  controlledId: number;
  kickCharge = 0;
  private rng: () => number;
  private liveTime = 0;
  private cpuTackleTimer = 0;
  private cpuTacklerId = -1;
  private cpuCarrierId = -1;
  private teamPlan = new TeamPlan();
  private falls = new TackleFalls();
  readonly ruck = new RuckContest();
  /** The man under a tackle that ended in a ball-up: he has the ball until the umpire takes it. */
  private heldInId = -1;
  readonly tackleProbe = new TackleProbe();
  readonly diagnostics = { tackles: 0, misses: 0, frees: 0, ballUps: 0, whistles: 0, liveSeconds: 0,
    freesByReason: {} as Record<string, number>, lastTackles: [] as { tackler: number; carrier: number; phase: string; distance: number; outcome: string }[] };
  private runSinceBounce = 0;
  /** Seconds left in which the player's fend counts, and until he can try another. */
  private fendPressT = 0;
  private fendWaitT = 0;
  private fendArmT = 0;
  /** The set shot being lined up: whether its taker has started his run, and who stands the mark. */
  private setShot: { kick: FreeKick; going: boolean; shooting: boolean; markId: number } | null = null;
  private heldTime = 0;
  private lastHolderId: number | null = null;
  private eventsOut: MatchEvent[] = [];
  /** Player who last disposed of the ball; can't regather it briefly (smother/protection). */
  private kickGraceId = -1;
  private kickGraceT = 0;
  private disposedUnderPressure = false;
  /** Optional #1007 observation hooks. Decision logic never reads these. */
  decisionObserver?: TacticalDecisionObserver;
  physicsObserver?: TacticalPhysicsObserver;
  /** Keep the player on one man, for measuring how that man moves. */
  holdControl = false;
  /** Attract/demo mode — both sides play themselves (menu backdrop). */
  attract = false;
  /** Gaelic-style assisted targets for the human carrier — -1 when none. */
  handTargetId = -1;
  kickTargetId = -1;
  /** Increments every control change — the renderer flashes a ring on it. */
  switchCount = 0;
  private switchLockT = 0;
  /** Who had the ball when control was last looked at in open play. */
  private followedHolder: number | null = null;
  private looseSwitchCooldown = 0;
  private walkIds: number[] = [];
  private walkIndex = 0;
  private walkTimer = 0;

  constructor(settings: MatchSettings, difficulty: Difficulty = 'afl', humanTeam: TeamId = 0) {
    this.engine = new RulesEngine(settings);
    this.engine.physicsObserver = (playerId, owner, reason) => {
      this.physicsObserver?.(playerId, owner, reason);
    };
    this.difficulty = difficulty;
    this.humanTeam = humanTeam;
    this.rng = mulberry32(settings.seed ^ 0x5f5f);
    this.controlledId = -1;
  }

  start(): void {
    this.engine.buildTeams();
    this.engine.startMatch();
    this.pickControlled(true);
  }

  get teamDiagnostics() { return { ...this.teamPlan.diagnostics }; }

  get state() {
    return this.engine.state;
  }

  // ------------------------------------------------------------- control

  pickControlled(force = false): void {
    if (this.attract) {
      this.controlledId = -1;
      return;
    }
    const s = this.engine.state;
    const b = s.ball;
    const candidates = s.players.filter((p) => p.team === this.humanTeam && !p.onBench && !p.down);
    if (candidates.length === 0) return;

    // Free kicks / kick-ins to the human team: control the taker.
    if (s.freeKick && s.freeKick.team === this.humanTeam && s.freeKick.takerId >= 0) {
      const taker = candidates.find((p) => p.id === s.freeKick!.takerId);
      if (taker) {
        this.setControlled(taker.id);
        return;
      }
    }

    const carrier =
      b.mode === 'held' && b.holderId !== null
        ? s.players.find((p) => p.id === b.holderId) ?? null
        : null;

    // Instant takeover when our team wins the ball — the core FIFA rule.
    if (carrier && carrier.team === this.humanTeam) {
      if (this.controlledId !== carrier.id) this.setControlled(carrier.id);
      return;
    }

    // Defence: best goal-side defender (or hold our manual pick while locked).
    if (carrier && carrier.team !== this.humanTeam) {
      if (this.switchLockT > 0 && !force) return;
      const pick = this.bestGoalSideDefender(candidates, carrier);
      if (pick && pick.id !== this.controlledId) this.setControlled(pick.id);
      return;
    }

    // Loose / high ball: best arrival-time estimate with hysteresis + cooldown.
    if (b.mode === 'loose') {
      if ((this.looseSwitchCooldown > 0 || this.switchLockT > 0) && !force) return;
      const current = candidates.find((p) => p.id === this.controlledId);
      const curScore = current ? this.arrivalScore(current, b) : Infinity;
      let best = candidates[0];
      let bestScore = Infinity;
      for (const p of candidates) {
        const score = this.arrivalScore(p, b);
        if (score < bestScore) {
          bestScore = score;
          best = p;
        }
      }
      if (force || bestScore < curScore * 0.82 || !current) {
        if (best.id !== this.controlledId) {
          this.setControlled(best.id);
          this.looseSwitchCooldown = 1.0;
        }
      }
      return;
    }

    if (force) {
      const nearest = candidates.reduce((a, c) =>
        (a.x - b.x) ** 2 + (a.z - b.z) ** 2 < (c.x - b.x) ** 2 + (c.z - b.z) ** 2 ? a : c);
      this.setControlled(nearest.id);
    }
  }

  /**
   * In open play the player follows the ball: he is whoever on his team has it, the best man to a
   * loose ball, and one defender at a time when the other side has it.
   */
  private followPlay(): void {
    if (this.attract || this.holdControl) return;
    const s = this.engine.state;
    const b = s.ball;
    const holder = b.mode === 'held' ? b.holderId : null;
    const carrier = holder !== null ? s.players.find((p) => p.id === holder) : undefined;
    if (carrier && carrier.team !== this.humanTeam) {
      // A new man to stop, or his own man is out of it. Otherwise he keeps the defender he has.
      const mine = this.controlled();
      const beaten = !mine || mine.down || Math.hypot(mine.x - carrier.x, mine.z - carrier.z) > LOST_HIM_METRES;
      if (holder === this.followedHolder && !(beaten && this.looseSwitchCooldown <= 0)) return;
      if (beaten) this.looseSwitchCooldown = 1.0;
    }
    this.followedHolder = holder;
    this.pickControlled();
  }

  /** At a ball-up the player has his ruckman. */
  private takeTheRuck(): void {
    const id = this.engine.state.nominatedRucks[this.humanTeam];
    if (!this.attract && !this.holdControl && id !== null) this.setControlled(id);
  }

  private ruckInput(human: HumanIntent): RuckInput | null {
    return this.attract ? null
      : { playerId: this.controlledId, jump: human.tackle, aimX: human.moveX, aimZ: human.moveZ };
  }

  /** The one place control actually changes — bumps the switch flash counter. */
  private setControlled(id: number): void {
    if (this.controlledId !== id) {
      this.controlledId = id;
      this.switchCount++;
      this.kickCharge = 0; // a kick wound up by one man is not taken by the next
    }
  }

  /** Arrival-time estimate for a loose ball (seconds-weighted distance). */
  private arrivalScore(p: PlayerState, b: BallState): number {
    const relX = b.x - p.x;
    const relZ = b.z - p.z;
    const v2 = b.vx * b.vx + b.vz * b.vz;
    let t = 0;
    if (v2 > 1) t = Math.max(0, Math.min(3, -(relX * b.vx + relZ * b.vz) / v2));
    const px = b.x + b.vx * t - p.x;
    const pz = b.z + b.vz * t - p.z;
    return Math.hypot(px, pz) + t * 0.35;
  }

  /** Point-segment distance from a player to the carrier→goal line. */
  private bestGoalSideDefender(candidates: PlayerState[], carrier: PlayerState): PlayerState | null {
    const gx = defendGoalX(this.humanTeam, this.engine.state.ends);
    let best: PlayerState | null = null;
    let bestScore = Infinity;
    for (const p of candidates) {
      const dSeg = pointSegDist(p.x, p.z, carrier.x, carrier.z, gx, 0);
      const dBall = Math.hypot(p.x - carrier.x, p.z - carrier.z);
      const score = dSeg * 1.15 + dBall * 0.35;
      if (score < bestScore) {
        bestScore = score;
        best = p;
      }
    }
    return best;
  }

  switchPlayer(): void {
    if (this.attract) return;
    const s = this.engine.state;
    const b = s.ball;
    const candidates = s.players
      .filter((p) => p.team === this.humanTeam && !p.onBench && !p.down && p.id !== this.controlledId)
      .sort(
        (a, c) =>
          (a.x - b.x) ** 2 + (a.z - b.z) ** 2 - ((c.x - b.x) ** 2 + (c.z - b.z) ** 2)
      );
    if (candidates.length === 0) return;
    // tap repeatedly to walk through the nearest options (1.2 s window)
    if (this.walkTimer > 0 && this.walkIds.length > 1) {
      this.walkIndex = (this.walkIndex + 1) % this.walkIds.length;
    } else {
      this.walkIds = candidates.map((c) => c.id);
      this.walkIndex = 0;
    }
    this.walkTimer = 1.2;
    this.switchLockT = 2.0;
    this.setControlled(this.walkIds[this.walkIndex]);
  }

  // -------------------------------------------------------------- update

  update(dt: number, human: HumanIntent): MatchEvent[] {
    this.tackleProbe.updateTick++;
    dt = Math.min(dt, 1 / 20); // clamp long frames
    const s = this.engine.state;
    const b = s.ball;
    this.eventsOut = [];
    if (this.kickGraceT > 0) this.kickGraceT -= dt;
    if (this.switchLockT > 0) this.switchLockT -= dt;
    if (this.looseSwitchCooldown > 0) this.looseSwitchCooldown -= dt;
    if (this.walkTimer > 0) this.walkTimer -= dt;
    if (this.fendPressT > 0) this.fendPressT -= dt;
    if (this.fendWaitT > 0) this.fendWaitT -= dt;
    if (this.fendArmT > 0) this.fendArmT -= dt;

    if (s.phase === 'live') this.diagnostics.liveSeconds += dt;
    if (s.phase !== 'scoreCelebration') s.celebration = null;
    else if (s.celebration) s.celebration.t += dt;
    const wasPhase = s.phase;
    this.engine.step(dt);
    if (s.phase !== wasPhase) {
      if (s.phase === 'centreBallUp' || s.phase === 'kickIn' || s.phase === 'quarterBreak') this.falls.clear();
      this.liveTime = 0;
      if (s.phase === 'centreBallUp') this.makeChanges(wasPhase === 'quarterBreak');
      this.pickControlled();
    } else {
      this.liveTime += dt;
    }
    const contested = this.ruck.on;
    this.ruck.begin(s, this.engine.restartIn);
    if (this.ruck.on) { if (!contested) this.takeTheRuck(); }
    else if (s.phase === wasPhase) this.followPlay();

    if (s.phase === 'matchEnd') {
      // Observation-only: make the authoritative early-return hold visible to
      // the all-tick ownership audit instead of fabricating it in the exporter.
      for (const p of s.players) {
        if (p.onBench) continue;
        this.decisionObserver?.(p.id, { ...emptyIntent() }, {
          intent: 'match_end_hold', reason: 'authoritative matchEnd early return',
          owner: 'restart', targetStatus: 'not_applicable', assignmentStatus: 'not_applicable',
        });
      }
      this.eventsOut = this.engine.drainEvents();
      return this.eventsOut;
    }

    if (human.switchPlayer) this.switchPlayer();

    const carrier =
      b.mode === 'held' && b.holderId !== null
        ? s.players.find((p) => p.id === b.holderId) ?? null
        : null;

    const holderId = carrier ? carrier.id : null;
    this.heldTime = holderId !== null && holderId === this.lastHolderId ? this.heldTime + dt : 0;
    this.lastHolderId = holderId;

    const ctx: AiContext = {
      state: s,
      difficulty: this.difficulty,
      possessingTeam: carrier ? carrier.team : null,
      carrierId: carrier ? carrier.id : null,
      liveTime: this.liveTime,
      heldTime: this.heldTime,
      runMetres: this.runSinceBounce,
      rng: this.rng,
      jobs: this.teamPlan.update(s, dt, this.difficulty),
      decisionObserver: this.decisionObserver,
    };

    // assisted pass options for the human carrier (drives the rings)
    this.handTargetId = -1;
    this.kickTargetId = -1;
    if (carrier && carrier.team === this.humanTeam && carrier.id === this.controlledId) {
      this.computeTargets(carrier, human);
    }

    this.lineUpSetShot(carrier);

    // ---------------------------------------------------------- players
    for (const p of s.players) {
      if (p.onBench) {
        p.disposalWindup = null;
        p.stamina = restOnBench(p, dt);
        continue;
      }
      if (p.disposalWindup) {
        const stillCarrier = b.mode === 'held' && b.holderId === p.id && (p.id !== this.controlledId || !!p.disposalWindup.asked);
        if (!stillCarrier) p.disposalWindup = null;
      }
      if (p.down) { // where he goes is the tackle's business: see falls.step
        p.disposalWindup = null;
        if (p.tackleCooldown > 0) p.tackleCooldown = Math.max(0, p.tackleCooldown - dt);
        this.decisionObserver?.(p.id, { ...emptyIntent() }, {
          intent: 'tackle_recovery', reason: 'authoritative tackle: held, grounded or getting up',
          owner: 'other_ai', targetStatus: 'not_applicable', assignmentStatus: 'not_applicable',
        });
        continue;
      }
      let intent: AiIntent | HumanIntent;
      const routine = this.restartMove(p, human);
      if (s.celebration) {
        intent = { ...emptyIntent(), ...celebrationMove(p, s, s.celebration) };
        this.decisionObserver?.(p.id, { ...intent }, {
          intent: 'celebration', reason: 'authoritative goal celebration: the clock is stopped',
          owner: 'restart', targetStatus: 'not_applicable', assignmentStatus: 'not_applicable',
        });
      } else if (routine) {
        intent = { ...emptyIntent(), ...routine };
        this.decisionObserver?.(p.id, { ...intent }, {
          intent: 'set_shot', reason: 'authoritative set shot: the run-up, or standing the mark',
          owner: p.id === this.controlledId ? 'human' : 'restart', targetStatus: 'not_applicable', assignmentStatus: 'not_applicable',
        });
      } else if (p.id === this.controlledId) {
        const assisted = { ...human };
        if (this.ruck.isRuck(s, p.id)) Object.assign(assisted, this.ruck.move(s, p)); // his stick aims the tap
        else this.applyMagnetism(p, assisted, b);
        // He pulls up as he is paid the mark, so a stick still held from the run does not give it away.
        if (s.phase === 'freeKick' && b.holderId === p.id && this.heldTime < MARK_GRACE_S) assisted.moveX = assisted.moveZ = 0;
        intent = humanToIntents(assisted, this.kickCharge);
        const moving = mag2(assisted) > 0.0001;
        const assistedTarget = human.handball ? this.handTargetId : human.kickReleased ? this.kickTargetId : -1;
        const hasAim = moving || intent.wantKick || intent.wantHandball;
        this.decisionObserver?.(p.id, { ...intent }, {
          intent: human.handball ? 'human_handball' : human.kickReleased ? 'human_kick'
            : human.tackle ? 'human_tackle' : moving ? 'human_control' : 'human_hold',
          reason: 'authoritative human input after pickup magnetism and pass assistance',
          owner: 'human', targetStatus: hasAim ? 'direction_only' : 'not_applicable',
          aim: hasAim ? { x: intent.aimX, z: intent.aimZ } : undefined,
          targetPlayerId: assistedTarget >= 0 ? assistedTarget : undefined,
          assignmentStatus: assistedTarget >= 0 ? 'observed' : 'not_applicable',
        });
      } else if (p.disposalWindup) {
        // A disposal on the run keeps nearly all of its pace; from a stand he only steps into it.
        const pace = Math.hypot(p.vx, p.vz);
        const onTheRun = (s.phase === 'live' || this.setShot !== null) && pace > 2.5;
        intent = {
          moveX: onTheRun ? (p.vx / pace) * RUNNING_KICK_PACE : p.disposalWindup.aimX * 0.25,
          moveZ: onTheRun ? (p.vz / pace) * RUNNING_KICK_PACE : p.disposalWindup.aimZ * 0.25,
          sprint: false,
          wantKick: false,
          wantHandball: false,
          wantTackle: false,
          wantBounce: false,
          aimX: p.disposalWindup.aimX,
          aimZ: p.disposalWindup.aimZ,
          power: p.disposalWindup.power,
        };
        this.decisionObserver?.(p.id, { ...intent }, {
          intent: 'disposal_windup',
          reason: `${p.disposalWindup.kind} wind-up owns movement; release direction retained, receiver assignment unavailable`,
          owner: 'carrier', targetStatus: 'direction_only',
          aim: { x: p.disposalWindup.aimX, z: p.disposalWindup.aimZ },
          assignmentStatus: 'unavailable',
        });
      } else if (this.ruck.isRuck(s, p.id)) {
        intent = { ...emptyIntent(), ...this.ruck.move(s, p) };
        this.decisionObserver?.(p.id, { ...intent }, {
          intent: 'ruck_contest', reason: 'authoritative ball-up: stands off, runs in and leaps',
          owner: 'restart', targetStatus: 'observed', target: { x: s.restartX, z: s.restartZ },
          assignmentStatus: 'not_applicable',
        });
      } else {
        intent = aiIntentFor(p, ctx);
      }
      this.movePlayer(p, intent, dt);
      if (p.id === this.controlledId) this.walkedOffHisMark(p);

      if (p.id !== this.controlledId) {
        if (p.disposalWindup) {
          p.disposalWindup.remaining -= dt;
          if (p.disposalWindup.remaining <= 0) {
            this.executeAiWindup(p);
          }
        } else {
          this.tryAiActions(p, intent, ctx);
        }
      }
    }

    this.falls.step(dt);
    this.separatePlayers(dt);

    // ------------------------------------------------------------- ball
    this.carryDeadBall(b);
    if (b.mode === 'held' && carrier) {
      const fromX = b.x;
      const fwd = carrier.facing;
      b.x = carrier.x + Math.cos(fwd) * 0.55;
      b.z = carrier.z + Math.sin(fwd) * 0.55;
      b.y = 1.05;
      b.vx = carrier.vx;
      b.vz = carrier.vz;
      b.vy = 0;
      // running with the ball: track metres and auto-bounce
      // Setting himself on his mark is not running with it: the count starts when he plays on.
      const moved = s.phase === 'freeKick' ? 0 : Math.hypot(carrier.vx, carrier.vz) * dt;
      this.runSinceBounce += moved;
      if (this.runSinceBounce > 0.01) this.engine.onRunMetres(carrier.id, moved);
      if (this.runSinceBounce > BOUNCE_AT_METRES || (human.bounce && carrier.id === this.controlledId)) {
        this.runSinceBounce = 0;
        this.engine.onBounce(carrier.id);
        b.y = 0.3;
      }
      this.carriedOver(carrier, fromX, b);
    } else if (b.mode === 'loose') {
      const before = { x: b.x, z: b.z };
      const res = stepBall(b, dt, this.rng);
      this.engine.onBallFlight(dt);
      const tapped = this.ruck.step(s, this.rng, this.ruckInput(human));
      if (tapped) {
        this.engine.onBallTouched(tapped.id);
        this.engine.emit({ type: 'stat', playerId: tapped.id, text: 'hitout' });
      }
      if (res.bounced) this.engine.onBallBounced();

      if (res.postHit) {
        const side = b.x > 0 ? 1 : -1;
        this.engine.onGoalLineCrossed(side * FIELD.goalLineX, b.z, {
          postHit: res.postHit,
        });
      } else if (res.crossedGoalLine) {
        this.handleGoalLine(res.goalLineSide, before);
      } else if (res.crossedBoundary) {
        this.handleBoundary(before, b);
      } else if (!this.ruck.on) { // nobody takes it out of the umpire's throw
        this.tryPickupOrCatch();
      }
    }

    // ---------------------------------------------------------- tackles
    if (b.mode === 'held' && carrier && b.holderId === carrier.id) {
      this.tryTackles(carrier, dt, human);
      if (b.mode !== 'held' || b.holderId !== carrier.id) {
        carrier.disposalWindup = null;
      }
    } else {
      for (const p of s.players) {
        if (p.disposalWindup) p.disposalWindup = null;
      }
      this.tackleProbe.record('noCarrier');
      this.observeCommitReset('noCarrier');
      this.cpuTackleTimer = 0; this.cpuTacklerId = -1; this.cpuCarrierId = -1;
    }

    // ------------------------------------------------- human disposals
    if (carrier && carrier.id === this.controlledId) {
      this.humanActions(carrier, human, dt);
    }

    // charging
    if (human.kickHeld) {
      this.kickCharge = Math.min(1, this.kickCharge + dt * 1.35);
    }

    const drained = this.engine.drainEvents();
    for (const event of drained) {
      if (event.type === 'freeKick') {
        this.diagnostics.frees++;
        const reason = event.text ?? 'unknown';
        this.diagnostics.freesByReason[reason] = (this.diagnostics.freesByReason[reason] ?? 0) + 1;
      }
      if (event.type === 'ballUp' || event.type === 'centreBallUp' || event.type === 'throwIn') this.diagnostics.ballUps++;
    }
    for (const event of drained) {
      if (event.type !== 'goal' || event.playerId === undefined) continue;
      s.celebration = startCelebration(s, event.playerId);
      if (s.celebration) this.engine.celebrateGoal();
    }
    this.eventsOut.push(...drained);
    return this.eventsOut;
  }

  /** Both benches are used while everyone is walking back for a centre ball-up. */
  private makeChanges(atBreak: boolean): void {
    const s = this.engine.state;
    if (atBreak) for (const p of s.players) p.stamina = Math.min(1, p.stamina + BREAK_REST);
    for (const team of [0, 1] as const) {
      for (const { off, on } of planChanges(s, team, atBreak, this.controlledId)) this.engine.interchange(team, off, on);
    }
  }

  // ------------------------------------------------------------ set shots

  /** A kick at goal is being lined up, as opposed to a mark near goal that will be played on. */
  get shotOn(): boolean { return this.setShot?.shooting ?? false; }

  private lineUpSetShot(carrier: PlayerState | null): void {
    const s = this.engine.state;
    const kick = s.phase === 'freeKick' && s.freeKick?.isSetShot ? s.freeKick : null;
    if (!kick || !carrier) { this.setShot = null; return; }
    if (this.setShot?.kick === kick) return;
    this.setShot = {
      kick, going: false, markId: pickManOnTheMark(s.players, kick, s.ends),
      shooting: carrier.id === this.controlledId || takesSetShot(carrier, s, this.difficulty),
    };
  }

  /** Movement that belongs to a set shot, or null for everyone it does not concern. */
  private restartMove(p: PlayerState, human: HumanIntent): { moveX: number; moveZ: number; sprint: boolean } | null {
    const shot = this.setShot;
    if (!shot || p.disposalWindup) return null;
    if (p.id === shot.markId && p.id !== this.controlledId) {
      const at = manOnTheMark(shot.kick, this.engine.state.ends);
      const d = Math.hypot(at.x - p.x, at.z - p.z);
      const to = d > 0.5 ? at : { x: this.engine.state.ball.x, z: this.engine.state.ball.z };
      const pace = d > 0.5 ? Math.min(1, 0.25 + d / 8) : 0.06;
      const far = Math.hypot(to.x - p.x, to.z - p.z) || 1;
      return { moveX: ((to.x - p.x) / far) * pace, moveZ: ((to.z - p.z) / far) * pace, sprint: false };
    }
    if (p.id !== shot.kick.takerId || !shot.shooting) return null;
    if (p.id === this.controlledId) {
      // He walks back by himself, and runs in while the kick is held. Sprinting off gives up the shot.
      if (human.kickReleased || human.handball) return null;
      if (human.sprint && !human.kickHeld && Math.hypot(human.moveX, human.moveZ) > 0.2 && this.heldTime > MARK_GRACE_S) return null;
      const back = Math.hypot(p.x - shot.kick.markX, p.z - shot.kick.markZ);
      if (human.kickHeld) shot.going = true;
      const step = runUp(p, shot.kick, 0, shot.going, this.engine.state.ends);
      const waiting = step.going && !human.kickHeld;
      if (waiting || (step.kick && back < HOLD_SHORT_METRES)) return { moveX: step.moveX * 0.08, moveZ: step.moveZ * 0.08, sprint: false };
      shot.going = human.kickHeld;
      return step;
    }
    const step = runUp(p, shot.kick, this.heldTime, shot.going, this.engine.state.ends);
    shot.going = step.going;
    return step.kick ? null : step; // from here his own decision to shoot takes over
  }

  /** Off his line or over the mark with the ball: the umpire calls play on (Law 20.2). */
  private walkedOffHisMark(p: PlayerState): void {
    const s = this.engine.state;
    const fk = s.freeKick;
    if (s.phase !== 'freeKick' || !fk || fk.takerId !== p.id || s.ball.holderId !== p.id) return;
    const goalX = attackGoalX(fk.team, s.ends);
    const len = Math.hypot(goalX - fk.markX, fk.markZ) || 1;
    const dx = (goalX - fk.markX) / len;
    const dz = -fk.markZ / len;
    const over = (p.x - fk.markX) * dx + (p.z - fk.markZ) * dz;
    const wide = Math.abs((p.x - fk.markX) * dz - (p.z - fk.markZ) * dx);
    if (over > PLAY_ON_OVER || wide > PLAY_ON_WIDE || over < -RUN_UP_METRES * 2) this.engine.callPlayOn();
  }

  // ------------------------------------------------------------ movement

  private movePlayer(p: PlayerState, intent: AiIntent | HumanIntent, dt: number): void {
    const stats = p.stats;
    const fatigue = 0.82 + 0.18 * p.stamina;
    const sprint = 'sprint' in intent ? intent.sprint : false;
    // sprint build-up: ramps over ~0.7 s instead of snapping on
    const ramping = sprint && mag2(intent) > 0.05;
    p.sprintRamp = Math.max(0, Math.min(1, p.sprintRamp + (ramping ? dt * 1.45 : -dt * 2.1)));
    const sprintMult = sprint ? 1 + 0.17 * p.sprintRamp : 1;
    const maxSpeed = (6.2 + stats.speed * 2.4) * fatigue * sprintMult * this.speedScale();
    let mx = intent.moveX;
    let mz = intent.moveZ;
    const mag = Math.hypot(mx, mz);
    if (mag > 1) {
      mx /= mag;
      mz /= mag;
    }
    stepLocomotion(p, mx, mz, maxSpeed, dt);
    // sin, cos and atan2 differ in the last bit between JavaScript engines, and
    // those bits grow into a different match. Holding state in single precision,
    // as the ball already does, drops them every tick.
    p.facing = Math.fround(p.facing);
    p.vx = Math.fround(p.vx);
    p.vz = Math.fround(p.vz);
    p.x = Math.fround(p.x + p.vx * dt);
    p.z = Math.fround(p.z + p.vz * dt);

    // keep everyone on the field
    if (isOutOfBounds(p.x, p.z, 0.35)) {
      const spot = clampInside(p.x, p.z, 2.5);
      p.x = spot.x;
      p.z = spot.z;
      p.vx *= 0.4;
      p.vz *= 0.4;
      this.physicsObserver?.(p.id, 'boundary_clamp', 'authoritative oval-boundary position clamp');
    }

    const speed = Math.hypot(p.vx, p.vz);
    p.distanceRun += speed * dt;
    if (p.tackleCooldown > 0) p.tackleCooldown = Math.max(0, p.tackleCooldown - dt);
    p.stamina = tire(p, speed, dt);
    p.y = 0;
  }

  private speedScale(): number {
    return this.difficulty === 'rookie' ? 0.94 : this.difficulty === 'club' ? 0.99 : 1;
  }

  private separatePlayers(dt: number): void {
    const ps = this.engine.state.players.filter((p) => !p.onBench);
    for (let i = 0; i < ps.length; i++) {
      for (let j = i + 1; j < ps.length; j++) {
        const a = ps[i];
        const c = ps[j];
        const dx = c.x - a.x;
        const dz = c.z - a.z;
        const d = Math.hypot(dx, dz);
        if (d > 0.001 && d < SEPARATION_RADIUS * 2) {
          const soft = (SEPARATION_RADIUS * 2 - d) * 0.4;
          // Ruckmen go up body to body.
          if (d > HUDDLE_GAP && celebratingTogether(this.engine.state.celebration, a.id, c.id)) continue;
          if (d > SHOULDER_TO_SHOULDER && a.team !== c.team && this.underTheBall(a) && this.underTheBall(c)) continue;
          if (d > 0.9 && this.ruck.isRuck(this.engine.state, a.id) && this.ruck.isRuck(this.engine.state, c.id)) continue;
          const push = Math.min(soft, this.falls.separationCap(a.id, c.id, dt) ?? soft);
          if (push <= 0) continue;
          const nx = dx / d;
          const nz = dz / d;
          // A man on the ground is not shoved along it; the one on his feet goes round.
          if (!a.down) { a.x -= nx * push; a.z -= nz * push; }
          if (!c.down) { c.x += nx * push; c.z += nz * push; }
          this.physicsObserver?.(a.id, 'contact', 'authoritative player-separation correction');
          this.physicsObserver?.(c.id, 'contact', 'authoritative player-separation correction');
        }
      }
    }
  }

  /** In a marking contest: a kick is coming down on him. */
  private underTheBall(p: PlayerState): boolean {
    const b = this.engine.state.ball;
    return b.mode === 'loose' && b.lastDisposal === 'kick' && !b.bounced && b.vy < 0 && b.y > CHEST_MARK_Y
      && Math.hypot(p.x - b.x, p.z - b.z) < CONTEST_METRES + b.y;
  }

  // ------------------------------------------------------------- contests

  private tryPickupOrCatch(): void {
    const s = this.engine.state;
    const b = s.ball;
    if (b.mode !== 'loose') return;
    // A ball can only be gathered when it is low and slow (ground pickup) or
    // overhead in a catchable window (mark). A kicked ball flies out untouched.
    const ballSpeed = Math.hypot(b.vx, b.vz);
    const groundPickup = b.y < 1.25 && ballSpeed < 9;
    // Nor is a kick caught as it leaves the boot: that is a smother, not a mark.
    // A spoiled ball has to come to ground before anyone can take it cleanly.
    // On the chest as well as over the head, as long as it is a kick taken on the full.
    const chest = b.lastDisposal === 'kick' && !b.bounced && b.y >= CHEST_MARK_Y;
    const markCatch = (b.y >= 1.8 || chest) && b.y < OVERHEAD_REACH_Y && !b.touched &&
      !(b.lastDisposal === 'kick' && !b.bounced && b.kickDistance < OFF_THE_BOOT_METRES);
    // A handball is meant for the hands: it is taken on the full at any pace.
    const handballReceive = b.lastDisposal === 'handball' && !b.bounced && b.y < 2.2;
    if (!groundPickup && !markCatch && !handballReceive) return;
    const candidates = s.players.filter(
      (p) =>
        !p.onBench && !p.down &&
        !(p.id === this.kickGraceId && this.kickGraceT > 0) &&
        Math.hypot(p.x - b.x, p.z - b.z) < CATCH_RADIUS &&
        b.y < OVERHEAD_REACH_Y
    );
    if (candidates.length === 0) return;

    // contest winner: closest to the ball, weighted by marking skill & jump
    candidates.sort((a, c) => {
      const da = Math.hypot(a.x - b.x, a.z - b.z) - a.stats.marking * 0.35;
      const dc = Math.hypot(c.x - b.x, c.z - b.z) - c.stats.marking * 0.35;
      return da - dc;
    });
    const winner = candidates[0];
    const airborne = b.y > 0.85;
    if (markCatch && b.lastDisposal === 'kick' && !b.bounced) {
      let spoiler: PlayerState | null = null;
      let reach = SPOIL_RADIUS;
      for (const p of s.players) {
        if (p.onBench || p.down || p.team === winner.team) continue;
        // In reach of the ball, or body to body with the man under it.
        const d = Math.min(Math.hypot(p.x - b.x, p.z - b.z), Math.hypot(p.x - winner.x, p.z - winner.z));
        if (d < reach) { reach = d; spoiler = p; }
      }
      // Deep in attack the defence is set and puts a fist to everything it can reach.
      const deep = Math.abs(attackGoalX(winner.team, s.ends) - winner.x) < 45 ? DEEP_SPOIL : 0;
      if (spoiler && this.rng() < SPOIL_CHANCE + deep + 0.4 * (spoiler.stats.marking - winner.stats.marking)) {
        this.spoil(spoiler, b);
        return;
      }
    }
    if (airborne && !handballReceive) {
      this.engine.onBallCaught(winner.id);
    } else {
      this.engine.onPossessionGained(winner.id);
    }
    this.runSinceBounce = 0;
  }

  /** A defender gets a fist to a marking contest: the ball drops to the pack. */
  private spoil(p: PlayerState, b: BallState): void {
    this.engine.onBallTouched(p.id);
    this.engine.emit({ type: 'stat', playerId: p.id, team: p.team, text: 'spoil' });
    // Punched away from the goal he is defending, with most of the flight taken off it.
    const dir = attackDir(p.team, this.engine.state.ends);
    b.vx = b.vx * 0.2 + dir * (1 + this.rng() * 3);
    b.vz = b.vz * 0.2 + dir * (this.rng() - 0.5) * 5;
    b.vy = -1;
  }

  private tryTackles(carrier: PlayerState, dt: number, human: HumanIntent): void {
    const s = this.engine.state;
    const RESTART_PHASES = new Set(['kickIn', 'centreBallUp', 'ballUp', 'throwIn', 'freeKick']);
    this.tackleProbe.heldTicks++;
    const opponents = s.players.filter(p => !p.onBench && !p.down && p.team !== carrier.team);
    const nearest = Math.min(...opponents.map(p => Math.hypot(p.x - carrier.x, p.z - carrier.z)));
    this.tackleProbe.nearestDistance = Number.isFinite(nearest) ? nearest : null;
    if (nearest <= 5) this.tackleProbe.pressureTicks++;
    if (RESTART_PHASES.has(s.phase)) { this.tackleProbe.record('protected', -1, carrier.id); this.observeCommitReset('protected'); this.cpuTackleTimer = 0; this.cpuTacklerId = -1; return; }
    let nearestAi: PlayerState | null = null;
    let nearestAiDist = Infinity;

    for (const p of s.players) {
      if (p.onBench || p.down || p.team === carrier.team || p.id === carrier.id) continue;
      const d = Math.hypot(p.x - carrier.x, p.z - carrier.z);
      // AI opponents get considered out to their commit range; the separation
      // force holds bodies at ~1.7 m, so the old 1.55 m cutoff was unreachable.
      if (d > (p.id === this.controlledId ? HUMAN_TACKLE_RADIUS : CPU_TACKLE_RANGE)) { this.tackleProbe.record('outOfRange', p.id, carrier.id, d); continue; }
      if (p.tackleCooldown > 0) { this.tackleProbe.record('cooldown', p.id, carrier.id, d); continue; }
      this.tackleProbe.record('eligible', p.id, carrier.id, d);

      if (p.id === this.controlledId) {
        // human tackle: only on the button — walking into a man isn't one
        if (human.tackle && d <= HUMAN_TACKLE_RADIUS) {
          this.tackleProbe.record('attempt', p.id, carrier.id, d);
          p.tackleCooldown = 0.6;
          this.commitTackle(p, carrier);
          return;
        }
        this.tackleProbe.record('buttonNotPressed', p.id, carrier.id, d);
        continue;
      }
      if (d < nearestAiDist) {
        nearestAiDist = d;
        nearestAi = p;
      }
    }

    // CPU tackle: must stay inside the range for a short commit window before
    // the pounce, like Gaelic_Football_3d — not a per-frame dice roll.
    if (nearestAi && nearestAiDist <= CPU_TACKLE_RANGE && !RESTART_PHASES.has(s.phase)) {
      if (this.cpuTacklerId !== nearestAi.id || this.cpuCarrierId !== carrier.id) {
        this.observeCommitReset('pairChanged');
        this.cpuTackleTimer = 0;
      }
      this.cpuTacklerId = nearestAi.id;
      this.cpuCarrierId = carrier.id;
      this.cpuTackleTimer += dt;
      this.tackleProbe.commitment('accumulate', nearestAi.id, carrier.id, this.cpuTackleTimer);
      this.tackleProbe.record('commitWait', nearestAi.id, carrier.id, nearestAiDist, this.cpuTackleTimer);
      if (this.cpuTackleTimer >= CPU_TACKLE_COMMIT_TIME) {
        this.observeCommitReset('attempt');
        this.cpuTackleTimer = 0;
        nearestAi.tackleCooldown = CPU_TACKLE_COOLDOWN;
        // difficulty tunes how clean the attempt is once committed
        const missChance = this.difficulty === 'afl' ? 0.2 : this.difficulty === 'club' ? 0.42 : 0.55;
        this.tackleProbe.record('attempt', nearestAi.id, carrier.id, nearestAiDist);
        const roll = this.rng();
        if (this.fendsOff(nearestAi, carrier, roll, missChance)) return;
        if (roll < missChance) { this.tackleProbe.record('miss', nearestAi.id, carrier.id, nearestAiDist); this.diagnostics.misses++; nearestAi.missedTackles = (nearestAi.missedTackles ?? 0) + 1; return; } // committed but brought down nothing — the carrier slips clear
        this.commitTackle(nearestAi, carrier);
      }
    } else {
      this.observeCommitReset('noEligibleCpu');
      this.cpuTackleTimer = 0;
    }
  }

  /**
   * A runner who can see the tackler may push him off, and hold on to a kick he has only just begun. The
   * player brings one on with the tackle button, if he times it.
   */
  private fendsOff(tackler: PlayerState, carrier: PlayerState, roll: number, missChance: number): boolean {
    const dx = tackler.x - carrier.x;
    const dz = tackler.z - carrier.z;
    const d = Math.hypot(dx, dz) || 1;
    const inView = (Math.cos(carrier.facing) * dx + Math.sin(carrier.facing) * dz) / d > FEND_CONE;
    const swing = carrier.disposalWindup;
    const committed = swing && (swing.asked || swing.remaining < swing.duration * 0.7);
    if (!inView || committed || Math.hypot(carrier.vx, carrier.vz) < FEND_MIN_PACE) return false;
    const pressed = carrier.id === this.controlledId && this.fendPressT > 0;
    if (roll >= (pressed ? FEND_TIMED_CHANCE : missChance + (carrier.id === this.controlledId ? 0 : FEND_EXTRA * carrier.stats.strength))) return false;
    carrier.disposalWindup = null;
    this.tackleProbe.record('miss', tackler.id, carrier.id, d);
    this.diagnostics.misses++;
    this.engine.onFendOff(carrier.id);
    carrier.fends = (carrier.fends ?? 0) + 1;
    carrier.fendLeft = Math.cos(carrier.facing) * dz < Math.sin(carrier.facing) * dx;
    this.fendPressT = 0;
    this.fendArmT = FEND_ARM_S;
    // The tackler is stopped and pushed back; the runner loses a little of his pace.
    tackler.vx = Math.fround(carrier.vx * 0.3 + (dx / d) * FEND_PUSH);
    tackler.vz = Math.fround(carrier.vz * 0.3 + (dz / d) * FEND_PUSH);
    tackler.missedTackles = (tackler.missedTackles ?? 0) + 1;
    carrier.vx = Math.fround(carrier.vx * 0.9);
    carrier.vz = Math.fround(carrier.vz * 0.9);
    return true;
  }

  private observeCommitReset(reason: string): void {
    if (this.cpuTackleTimer > 0)
      this.tackleProbe.commitment(reason, this.cpuTacklerId, this.cpuCarrierId, this.cpuTackleTimer);
  }

  private commitTackle(tackler: PlayerState, carrier: PlayerState): void {
    const s = this.engine.state;
    this.tackleProbe.record('contact', tackler.id, carrier.id, Math.hypot(tackler.x - carrier.x, tackler.z - carrier.z));
    this.diagnostics.tackles++;
    // This controller performs standing wraps only: being behind is legal and
    // is not evidence of a push. High/push actions need actual action geometry.
    // The rules engine retains and tests all illegal-contact decisions.
    // Caught in the act of kicking or handballing: the ball is usually jolted out and play goes on.
    // Now and then his arms are pinned with it and it is locked in.
    const trying = carrier.disposalWindup != null || (carrier.id === this.controlledId && this.kickCharge > 0);
    const disposing = trying && this.rng() < SPILL_CHANCE;
    const ctx = {
      priorOpportunity: false,
      highContact: false,
      backContact: false,
      incorrectDisposal: false,
      attemptedDisposal: disposing,
      ballSpilledFree: disposing,
    };
    const { vx, vz } = carrier;
    this.engine.onTackle(tackler.id, carrier.id, ctx);
    carrier.disposalWindup = null;
    const b = s.ball;
    if (b.mode === 'loose') this.spillBall(b, carrier, vx, vz);
    this.heldInId = s.phase === 'ballUp' ? carrier.id : -1;
    this.falls.start(tackler, carrier);
    // Winded: someone else makes the next tackle. A human may go again as soon as he is up.
    for (const [p, down] of [[tackler, TACKLER_DOWN_S], [carrier, CARRIER_DOWN_S]] as const) {
      if (p.id !== this.controlledId || this.attract) p.tackleCooldown = down + WINDED_S;
    }
    if (!this.attract && (carrier.id === this.controlledId || tackler.id === this.controlledId)) this.pickControlled(true);
    this.diagnostics.lastTackles.push({ tackler: tackler.id, carrier: carrier.id,
      phase: s.phase, distance: +Math.hypot(tackler.x - carrier.x, tackler.z - carrier.z).toFixed(2),
      outcome: s.phase === 'freeKick' ? s.freeKick?.reason ?? 'freeKick' : s.phase });
    if (this.diagnostics.lastTackles.length > 12) this.diagnostics.lastTackles.shift();
  }

  /** The ball comes out in front of the tackled man, with some of his pace on it. */
  private spillBall(b: BallState, carrier: PlayerState, vx: number, vz: number): void {
    const a = carrier.facing + (this.rng() - 0.5) * 1.6;
    const out = 2 + this.rng() * 2.5;
    b.x = Math.fround(carrier.x + Math.cos(a) * 0.6);
    b.z = Math.fround(carrier.z + Math.sin(a) * 0.6);
    b.y = 1;
    b.vx = Math.fround(vx * 0.5 + Math.cos(a) * out);
    b.vz = Math.fround(vz * 0.5 + Math.sin(a) * out);
    b.vy = 1.5;
    this.runSinceBounce = 0;
  }

  /** Before a ball-up the ball stays under the tackled man, then goes up from the restart spot. */
  private carryDeadBall(b: BallState): void {
    const s = this.engine.state;
    const man = s.phase === 'ballUp' && this.heldInId >= 0 ? s.players.find((p) => p.id === this.heldInId) : undefined;
    if (!man || b.mode !== 'dead') return;
    const left = this.engine.restartIn;
    const k = Math.max(0, Math.min(1, 1 - (left - 0.1) / 0.7));
    const ahead = 0.45;
    const x = man.x + Math.cos(man.facing) * ahead;
    const z = man.z + Math.sin(man.facing) * ahead;
    b.x = Math.fround(x + (s.restartX - x) * k);
    b.z = Math.fround(z + (s.restartZ - z) * k);
    b.y = Math.fround(man.down && k === 0 ? Math.max(0.25, b.y - 0.03) : 0.25 + 1.85 * k * k);
  }

  /** Running it over the goal or behind line scores a behind, whoever has it (Law 16.1.2). */
  private carriedOver(carrier: PlayerState, fromX: number, b: BallState): void {
    const line = FIELD.goalLineX;
    if (this.engine.state.phase !== 'live' || b.holderId !== carrier.id) return;
    if (Math.abs(fromX) >= line || Math.abs(b.x) < line || Math.abs(b.z) > FIELD.behindPostHalf - 0.3) return;
    const side = b.x > 0 ? 1 : -1;
    b.lastDisposal = 'none';
    b.kickedById = null;
    const rushed = side * line === defendGoalX(carrier.team, this.engine.state.ends);
    this.engine.onGoalLineCrossed(side * line, b.z, { deliberateRush: rushed && !this.underPressure(carrier) });
  }

  /** An opponent close enough to hurry him. */
  private underPressure(p: PlayerState): boolean {
    return this.engine.state.players.some((q) => q.team !== p.team && !q.onBench && !q.down
      && Math.hypot(q.x - p.x, q.z - p.z) < 3.2);
  }

  private handleGoalLine(side: 1 | -1, before: { x: number; z: number }): void {
    const s = this.engine.state;
    const b = s.ball;
    const crossX = side * FIELD.goalLineX;
    // interpolate z at the crossing
    const t = (crossX - before.x) / (b.x - before.x || 1);
    const crossZ = before.z + (b.z - before.z) * Math.max(0, Math.min(1, t));

    const at = attackerAt(crossX, s.ends);
    const defending: TeamId = at === 0 ? 1 : 0;
    const deliberateRush = this.lastTouchTeam() === defending && b.lastDisposal !== 'none' && !b.touched
      && isDeliberateRush(Math.abs(crossX - b.kickedFromX), this.disposedUnderPressure);

    this.engine.onGoalLineCrossed(crossX, crossZ, { deliberateRush });
  }

  private handleBoundary(before: { x: number; z: number }, b: BallState): void {
    const lastTouchTeam = this.lastTouchTeam();
    // "insufficient intent": a ball deliberately forced out by hand/carried
    const deliberate =
      b.lastDisposal === 'none' &&
      lastTouchTeam !== null &&
      this.rng() < 0.25;
    this.engine.onBoundaryCrossed(before.x, before.z, { x: b.x, z: b.z }, false, deliberate);
  }

  private lastTouchTeam(): TeamId | null {
    const s = this.engine.state;
    const b = s.ball;
    if (b.holderId !== null) {
      return s.players.find((p) => p.id === b.holderId)?.team ?? null;
    }
    const byId = b.kickedById ?? b.handballedById;
    if (byId !== null) {
      return s.players.find((p) => p.id === byId)?.team ?? null;
    }
    return null;
  }

  // --------------------------------------------------------------- actions

  /** The button starts the swing; the ball goes when the swing meets it, unless he is caught first. */
  private humanActions(carrier: PlayerState, human: HumanIntent, dt: number): void {
    const s = this.engine.state;
    if (human.tackle && this.fendWaitT <= 0) {
      this.fendPressT = FEND_WINDOW_S;
      this.fendWaitT = FEND_AGAIN_S;
    }
    const swing = carrier.disposalWindup;
    if (swing?.asked) {
      swing.remaining -= dt;
      if (swing.remaining > 0) return;
      carrier.disposalWindup = null;
      this.releaseHuman(carrier, swing.kind, swing.asked);
      return;
    }
    if (!human.handball && !human.kickReleased) return;
    const kind = human.handball ? 'handball' : 'kick';
    const charge = this.kickCharge;
    if (kind === 'kick') this.kickCharge = 0;
    const duration = kind === 'kick' ? playerKickWindup(charge) : PLAYER_HANDBALL_WINDUP_S;
    carrier.disposalWindup = {
      kind, remaining: duration, duration,
      aimX: Math.cos(carrier.facing), aimZ: Math.sin(carrier.facing), power: 0.25 + charge * 0.75,
      asked: {
        charge, aimZ: human.aimZ, targetId: kind === 'kick' ? this.kickTargetId : this.handTargetId,
        setShot: s.phase === 'freeKick' && !!s.freeKick?.isSetShot,
      },
    };
  }

  private releaseHuman(carrier: PlayerState, kind: 'kick' | 'handball', asked: NonNullable<DisposalWindup['asked']>): void {
    const s = this.engine.state;
    const b = s.ball;
    this.kickGraceId = carrier.id;
    this.kickGraceT = 0.85;
    this.disposedUnderPressure = this.underPressure(carrier);
    const chosen = s.players.find((p) => p.id === asked.targetId && !p.onBench && !p.down) ?? null;

    if (kind === 'handball') {
      let dirX = Math.cos(carrier.facing);
      let dirZ = Math.sin(carrier.facing);
      let power = 0.55;
      const target = chosen;
      if (target) {
        const dist = Math.hypot(target.x - carrier.x, target.z - carrier.z);
        // strike it where he will be, not where he stands
        const flightT = dist / 15.5;
        const lx = target.x + target.vx * flightT * 0.9;
        const lz = target.z + target.vz * flightT * 0.9;
        const dd = Math.hypot(lx - carrier.x, lz - carrier.z) || 1;
        dirX = (lx - carrier.x) / dd;
        dirZ = (lz - carrier.z) / dd;
        power = Math.min(0.72, Math.max(0.5, 0.5 + (dist - 8) / 70));
      }
      this.engine.onKick(carrier.id, { handball: true });
      launchHandball(b, carrier.x + dirX * 0.5, 1.1, carrier.z + dirZ * 0.5, dirX, dirZ, power, this.rng);
      this.runSinceBounce = 0;
      return;
    }

    const power = 0.25 + asked.charge * 0.75;
    let dirX = Math.cos(carrier.facing);
    let dirZ = Math.sin(carrier.facing);
    if (asked.setShot) {
      const goalX = attackGoalX(carrier.team, s.ends);
      const dx = goalX - carrier.x;
      const dz = -carrier.z;
      const d = Math.hypot(dx, dz) || 1;
      dirX = dx / d;
      dirZ = dz / d;
      // human aim offset bends the shot
      dirZ += asked.aimZ * 0.12;
      const dist = Math.hypot(goalX - carrier.x, carrier.z);
      const p2 = Math.min(1, 0.5 + dist / 95);
      this.engine.onKick(carrier.id);
      [dirX, dirZ] = this.spray(carrier, dirX, dirZ, true);
      launchKick(b, carrier.x + dirX * 0.5, 1.15, carrier.z + dirZ * 0.5, dirX, dirZ, p2, 1, this.rng);
      this.runSinceBounce = 0;
      return;
    }
    const target = chosen;
    let finalPower = power;
    if (target) {
      // weighted to reach him where he will be, however long the kick was held
      const flightLoft = 0.34;
      const flightT = (8 + power * 52) / (Math.cos(flightLoft) * Math.sqrt(((8 + power * 52) * 9.81) / Math.sin(2 * flightLoft)) * 1.15);
      const lx = target.x + target.vx * flightT * 0.85;
      const lz = target.z + target.vz * flightT * 0.85;
      const dd = Math.hypot(lx - carrier.x, lz - carrier.z) || 1;
      dirX = (lx - carrier.x) / dd;
      dirZ = (lz - carrier.z) / dd;
      finalPower = Math.min(1, Math.max(0.15, (dd - 8) / 52));
    }
    this.engine.onKick(carrier.id);
    [dirX, dirZ] = this.spray(carrier, dirX, dirZ, false, target !== null);
    launchKick(b, carrier.x + dirX * 0.5, 1.15, carrier.z + dirZ * 0.5, dirX, dirZ, finalPower, 1, this.rng);
    this.runSinceBounce = 0;
  }

  /** The player's kicks stray as everyone's do: more on the run and under pressure, less for a good kicker. */
  private spray(p: PlayerState, dirX: number, dirZ: number, setShot: boolean, pass = false): [number, number] {
    const pressured = this.underPressure(p);
    let off = normalSample(this.rng) * kickSpread(p, 'afl', { setShot, pressured }) * PLAYER_KICK_SPREAD[this.difficulty] * (pass ? FIELD_KICK_SPREAD : 1);
    if (dirZ < 0) off = -off;
    const a = Math.atan2(dirZ, dirX) + off;
    return [Math.cos(a), Math.sin(a)];
  }

  /**
   * Gaelic-style pass assist: pick the teammate the stick (or facing) points at,
   * best-scored by angle, spacing and distance. Deterministic.
   */
  private computeTargets(carrier: PlayerState, human: HumanIntent): void {
    let dx = human.moveX;
    let dz = human.moveZ;
    const mag = Math.hypot(dx, dz);
    if (mag > 0.15) {
      dx /= mag;
      dz /= mag;
    } else {
      dx = Math.cos(carrier.facing);
      dz = Math.sin(carrier.facing);
    }
    this.kickTargetId = this.bestPassOption(carrier, dx, dz, 58, Math.PI * 0.42)?.id ?? -1;
    this.handTargetId = this.bestPassOption(carrier, dx, dz, 24, Math.PI * 0.55)?.id ?? -1;
  }

  private bestPassOption(
    carrier: PlayerState,
    dx: number,
    dz: number,
    maxRange: number,
    maxAngle: number
  ): PlayerState | null {
    const s = this.engine.state;
    let best: PlayerState | null = null;
    let bestScore = -Infinity;
    for (const q of s.players) {
      if (q.team !== carrier.team || q.id === carrier.id || q.onBench || q.down) continue;
      const rx = q.x - carrier.x;
      const rz = q.z - carrier.z;
      const dist = Math.hypot(rx, rz);
      if (dist < 2.5 || dist > maxRange) continue;
      const dot = (rx * dx + rz * dz) / dist;
      const ang = Math.acos(Math.max(-1, Math.min(1, dot)));
      if (ang > maxAngle) continue;
      let space = 12;
      for (const o of s.players) {
        if (o.team === carrier.team || o.onBench || o.down) continue;
        space = Math.min(space, Math.hypot(o.x - q.x, o.z - q.z));
      }
      const score =
        (1 - ang / maxAngle) * 2.4 +
        Math.min(space, 12) * 0.09 +
        dist * 0.012;
      if (score > bestScore) {
        bestScore = score;
        best = q;
      }
    }
    return best;
  }

  /**
   * Pickup magnetism: with the stick idle (or aimed at the ball) the carrier-to-be
   * bends toward a loose ball within 7 m; a high ball sends him to the drop point.
   */
  private applyMagnetism(p: PlayerState, h: HumanIntent, b: BallState): void {
    if (b.mode !== 'loose') return;
    const dx = b.x - p.x;
    const dz = b.z - p.z;

    // high ball — run onto the drop point regardless of the small stick inputs
    // from the moment it is in the air, or he is shoved off the spot while it hangs
    if (b.y > 1.6) {
      const drop = predictDrop(b);
      const ddx = drop.x - p.x;
      const ddz = drop.z - p.z;
      const dd = Math.hypot(ddx, ddz);
      const stickMag = Math.hypot(h.moveX, h.moveZ);
      const aligned = dx * h.moveX + dz * h.moveZ > 0;
      const his = b.y < 6 || dd < 20;
      if (his && dd > (stickMag < 0.25 ? 0.3 : 1.2) && (stickMag < 0.25 || aligned)) {
        const w = stickMag < 0.25 ? 1 : 0.6;
        h.moveX = h.moveX * (1 - w) + (ddx / (dd || 1)) * w;
        h.moveZ = h.moveZ * (1 - w) + (ddz / (dd || 1)) * w;
        if (dd > 12) h.sprint = true;
      }
      return;
    }

    // ground ball within reach
    const dist = Math.hypot(dx, dz);
    if (dist > 7 || dist < 0.05) return;
    const nx = dx / dist;
    const nz = dz / dist;
    const stickMag = Math.hypot(h.moveX, h.moveZ);
    if (stickMag < 0.25) {
      h.moveX = nx;
      h.moveZ = nz;
      if (dist > 3) h.sprint = true;
    } else if (nx * h.moveX + nz * h.moveZ > 0.35) {
      h.moveX = h.moveX * 0.45 + nx * 0.55;
      h.moveZ = h.moveZ * 0.45 + nz * 0.55;
    }
  }

  private executeAiWindup(p: PlayerState): void {
    const w = p.disposalWindup;
    p.disposalWindup = null;
    if (!w) return;
    const s = this.engine.state;
    const b = s.ball;
    if (b.mode !== 'held' || b.holderId !== p.id) return;
    this.kickGraceId = p.id;
    this.kickGraceT = 0.85;
    this.disposedUnderPressure = this.underPressure(p);
    if (w.kind === 'handball') {
      this.engine.onKick(p.id, { handball: true });
      launchHandball(b, p.x, 1.1, p.z, w.aimX, w.aimZ, w.power, this.rng);
      this.runSinceBounce = 0;
      return;
    }
    const setShot = s.phase === 'freeKick';
    this.engine.onKick(p.id);
    // Spray is judged where the ball leaves the boot, not where he chose to kick.
    const pressured = this.disposedUnderPressure;
    const spread = kickSpread(p, this.difficulty, { setShot, pressured }) * (w.shot ? 1 : FIELD_KICK_SPREAD);
    let { aimX, aimZ, power } = w;
    if (w.shot) {
      const window = goalWindow(p.x, p.z, p.team, s.ends);
      aimX = window.dirX;
      aimZ = window.dirZ;
      power = Math.min(1, 0.55 + window.dist / 95);
    } else {
      power = Math.max(0, Math.min(1, power * (1 + normalSample(this.rng) * spread)));
    }
    let off = normalSample(this.rng) * spread;
    // A kick aimed to -z is the reflection of the same kick aimed to +z.
    if (aimZ < 0) off = -off;
    const ang = Math.atan2(aimZ, aimX) + off;
    launchKick(b, p.x, 1.15, p.z, Math.cos(ang), Math.sin(ang), power, 1, this.rng);
    this.runSinceBounce = 0;
  }

  private tryAiActions(p: PlayerState, intent: AiIntent, ctx: AiContext): void {
    const s = this.engine.state;
    const b = s.ball;
    const isCarrier = b.mode === 'held' && b.holderId === p.id;
    if (!isCarrier || this.fendArmT > 0) return;
    if (intent.playOn && s.phase === 'freeKick') {
      this.engine.callPlayOn();
      return;
    }

    if (intent.wantHandball) {
      p.disposalWindup = {
        kind: 'handball',
        remaining: AI_DISPOSAL_WINDUP_S.handball,
        duration: AI_DISPOSAL_WINDUP_S.handball,
        aimX: intent.aimX,
        aimZ: intent.aimZ,
        power: 0.6,
      };
      return;
    }
    if (intent.wantKick && (this.liveTime > 0.45 || s.phase === 'kickIn' || (s.phase === 'freeKick' && s.freeKick?.isSetShot))) {
      p.disposalWindup = {
        kind: 'kick',
        remaining: AI_DISPOSAL_WINDUP_S.kick,
        duration: AI_DISPOSAL_WINDUP_S.kick,
        aimX: intent.aimX,
        aimZ: intent.aimZ,
        power: intent.power,
        shot: intent.shot,
      };
    }
    void ctx;
  }

  /** Extra event stream for camera/audio (goal celebrations etc). */
  recentEvents(): MatchEvent[] {
    return this.eventsOut;
  }

  controlled(): PlayerState | null {
    return this.engine.state.players.find((p) => p.id === this.controlledId) ?? null;
  }
}

function humanToIntents(h: HumanIntent, charge: number): AiIntent {
  return {
    moveX: h.moveX,
    moveZ: h.moveZ,
    sprint: h.sprint,
    wantKick: h.kickReleased,
    wantHandball: h.handball,
    wantTackle: h.tackle,
    wantBounce: h.bounce,
    aimX: Math.abs(h.moveX) + Math.abs(h.moveZ) > 0.1 ? h.moveX : 1,
    aimZ: h.aimZ,
    power: 0.25 + charge * 0.75,
  };
}

export { emptyIntent, defendGoalX };
