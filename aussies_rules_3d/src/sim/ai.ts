/**
 * Team AI — Perception -> Intent -> Execution with role-aware full-oval shape,
 * utility-scored support leads, goal-side marking and difficulty-scaled tactics.
 */
import { markingSpot, type Difficulty, type TeamJob } from './teamPlan';
import { type Ends, MatchState, PlayerState, TeamId, slotOf } from '../rules/types';
import type { TacticalDecisionObservation, TacticalDecisionObserver } from '../rules/types';
import { attackDir, attackGoalX, clampInside, defendGoalX, inFrontOfGoals, insideAttackArc, metresInside } from '../rules/field';
import { decideGoalLineDefence } from './goalLine';
import { MAX_SHOT_METRES, goalChance, goalWindow, kickSpread } from './shot';
// #831 shared learned tactical scorer (TS port of shared/sports_core/ai_intent_ml.c).
// Rule mode (default) never consults it — legacy behaviour is bit-identical.
import { aiMlActive, AiFeatCtx, scoreRegistered } from './ai_intent_ml';

export type { Difficulty };

export interface AiIntent {
  moveX: number;
  moveZ: number;
  sprint: boolean;
  wantKick: boolean;
  wantHandball: boolean;
  wantTackle: boolean;
  wantBounce: boolean;
  /** Aim direction for kicks (towards a target). */
  aimX: number;
  aimZ: number;
  /** 0..1 power. */
  power: number;
  /** The kick is a shot at goal. */
  shot?: boolean;
  /** Gives up the set kick and runs on. */
  playOn?: boolean;
}

export function emptyIntent(): AiIntent {
  return {
    moveX: 0, moveZ: 0, sprint: false,
    wantKick: false, wantHandball: false, wantTackle: false, wantBounce: false,
    aimX: 1, aimZ: 0, power: 0.6,
  };
}

function observeDecision(
  ctx: AiContext,
  p: PlayerState,
  intent: AiIntent,
  observation: TacticalDecisionObservation,
): AiIntent {
  // Observers receive a snapshot, never the mutable authoritative intent.
  ctx.decisionObserver?.(p.id, { ...intent }, observation);
  return intent;
}

const DIFF: Record<Difficulty, { reaction: number; accuracy: number; pressure: number; speed: number }> = {
  rookie: { reaction: 0.55, accuracy: 0.72, pressure: 0.5, speed: 0.93 },
  club: { reaction: 0.78, accuracy: 0.84, pressure: 0.8, speed: 0.98 },
  afl: { reaction: 0.95, accuracy: 0.92, pressure: 1.0, speed: 1.0 },
};

/** Pause over a set shot, a mark or free kick up the ground, and an open-play gather. */
const SET_SHOT_ROUTINE_S = 2.4;
const MARK_SETTLE_S = 4;
/** With nobody this close (metres) he plays on from a mark after a look up. */
const PLAY_ON_SPACE = 4;
const PLAY_ON_GLANCE_S = 3.5;
const GATHER_SETTLE_S = 1.35;
/** Beyond this a pass is a hopeful bomb. */
const MAX_PASS_METRES = 52;
/** Goal chance worth a set or hurried shot, and worth stopping an open run for. */
const SHOT_CHANCE_TAKE = 0.32;
const SHOT_CHANCE_OPEN = 0.40;
/** After this many metres with the ball a runner looks to get rid of it, more keenly with each step. */
const LOOK_UP_METRES = 9.5;
const LOOK_UP_RATE = 0.4;
/** A marker this far from his spot runs flat out to it, metres. */
const SPRINT_TO_MAN = 4;
/** No more than this many of one side this close to the ball. */
const CROWD_A_SIDE = 3;
/** Fewer still round a team-mate who has it: he needs room, and someone to give it to. */
const CROWD_ROUND_OWN_MAN = 2;
const CROWD_METRES = 6;
/** A set shot is struck up to this far behind the mark. */
const SET_SHOT_SHORT = 3;

/** A midfielder keeps this far to his own goal's side of the spot, so he and his opposite number do not share it. */
const OWN_SIDE_METRES = 3;

/** Full-oval, line-structured home slot for each player (team-mirrored). */
export function homePosition(
  p: PlayerState,
  ballX: number,
  ballZ: number,
  phase: string,
  ends: Ends
): { x: number; z: number } {
  const dir = attackDir(p.team, ends);
  const slot = slotOf(p);

  if (phase === 'centreBallUp') {
    const centreSlot = (() => {
      switch (slot) {
        case 0: return { x: -dir * 80, z: 0 };
        case 1: return { x: -dir * 72, z: dir * -13 };
        case 2: return { x: -dir * 72, z: dir * 13 };
        case 3: return { x: -dir * 60, z: dir * -26 };
        case 4: return { x: -dir * 60, z: 0 };
        case 5: return { x: -dir * 60, z: dir * 26 };
        case 6: return { x: 0, z: dir * -28 };
        case 7: return { x: 0, z: dir * 28 };
        case 8: return { x: -dir * 10, z: dir * -8 };
        case 9: return { x: -dir * 10, z: dir * 8 };
        case 10: return { x: -dir * 3, z: 0 };
        case 11: return { x: dir * 12, z: 0 };
        case 12: return { x: dir * 60, z: dir * -26 };
        case 13: return { x: dir * 60, z: 0 };
        case 14: return { x: dir * 60, z: dir * 26 };
        case 15: return { x: dir * 72, z: dir * -13 };
        case 16: return { x: dir * 72, z: dir * 13 };
        case 17: return { x: dir * 80, z: 0 };
        default: return { x: dir * ((slot % 3) - 1) * 14, z: dir * ((slot % 2) * 2 - 1) * 20 };
      }
    })();
    return clampInside(centreSlot.x, centreSlot.z, 6);
  }

  let x = 0;
  let z = 0;
  if (p.role === 'fullback') {
    x = -dir * 80 + ballX * 0.18;
    if (dir * x > -32) x = -dir * 32;
    z = Math.max(-12, Math.min(12, ballZ * 0.14));
  } else if (p.role === 'keyDefender') {
    const side = slot % 2 === 1 ? -1 : 1;
    x = -dir * 67 + ballX * 0.27;
    if (dir * x > -10) x = -dir * 10;
    z = dir * side * 16 + ballZ * 0.22;
  } else if (p.role === 'halfBack') {
    const lane = slot === 3 ? -32 : slot === 4 ? 0 : 32;
    x = -dir * 39 + ballX * 0.38;
    z = dir * lane + ballZ * 0.24;
  } else if (p.role === 'ruck') {
    // He follows the ball around the ground, to be at the next ball-up.
    x = ballX * 0.85 - dir * 5;
    z = ballZ * 0.7;
  } else if (p.role === 'midfielder') {
    if (slot === 6 || slot === 7) {
      x = ballX * 0.52 - dir * OWN_SIDE_METRES;
      z = dir * (slot === 6 ? -36 : 36) + ballZ * 0.22;
    } else if (slot === 8 || slot === 9 || slot === 11) {
      const xOff = slot === 8 ? -10 : slot === 9 ? 10 : 0;
      const zOff = slot === 8 ? -14 : slot === 9 ? 14 : 0;
      x = ballX * 0.62 + dir * (xOff - OWN_SIDE_METRES);
      z = dir * zOff + ballZ * 0.32;
    } else {
      x = ballX * 0.55 + dir * ((slot % 3) - 1) * 12;
      z = dir * ((slot % 2) * 2 - 1) * 18 + ballZ * 0.25;
    }
  } else if (p.role === 'halfForward') {
    const lane = slot === 12 ? -32 : slot === 13 ? 0 : 32;
    x = dir * 35 + ballX * 0.38;
    z = dir * lane + ballZ * 0.24;
  } else if (p.role === 'keyForward') {
    const side = slot % 2 === 1 ? -1 : 1;
    x = dir * 63 + ballX * 0.27;
    if (dir * x < 10) x = dir * 10;
    z = dir * side * 16 + ballZ * 0.22;
  } else {
    // fullForward
    x = dir * 80 + ballX * 0.18;
    if (dir * x < 32) x = dir * 32;
    z = Math.max(-12, Math.min(12, ballZ * 0.14));
  }

  return clampInside(inFrontOfGoals(x), z, 6);
}

export interface AiContext {
  state: MatchState;
  jobs?: Map<number, TeamJob>;
  difficulty: Difficulty;
  /** Team currently possessing (or null). */
  possessingTeam: TeamId | null;
  carrierId: number | null;
  /** Seconds since the ball became live at the current stoppage. */
  liveTime: number;
  /** Seconds the carrier has had the ball in hand. */
  heldTime?: number;
  /** Metres he has run with it since he took it or last bounced it. */
  runMetres?: number;
  /** Seeded RNG for deterministic sims. */
  rng: () => number;
  /** Optional #1007 observer; never read by decision logic or RNG. */
  decisionObserver?: TacticalDecisionObserver;
}

/** Would he have a shot from where he kicks it, a stride or two behind this mark? */
export function takesSetShot(p: PlayerState, s: MatchState, difficulty: Difficulty): boolean {
  const fk = s.freeKick;
  if (!fk?.isSetShot || fk.takerId !== p.id) return false;
  if (s.clock.siren) return true;
  if (!insideAttackArc(fk.markX, fk.markZ, p.team, s.ends)) return false;
  const window = goalWindow(fk.markX, fk.markZ, p.team, s.ends);
  return window.dist < MAX_SHOT_METRES - SET_SHOT_SHORT
    && goalChance(window.half * (window.dist / (window.dist + SET_SHOT_SHORT)), kickSpread(p, difficulty, { setShot: true, pressured: false })) >= SHOT_CHANCE_TAKE;
}

/** Decide what one AI player does this frame. */
export function aiIntentFor(p: PlayerState, ctx: AiContext): AiIntent {
  const intent = emptyIntent();
  const s = ctx.state;
  const b = s.ball;
  const diff = DIFF[ctx.difficulty];
  const dir = attackDir(p.team, ctx.state.ends);

  if (p.onBench) return intent;

  const toBallX = b.x - p.x;
  const toBallZ = b.z - p.z;
  const distBall = Math.hypot(toBallX, toBallZ);

  // ------------------------------------------------------------- carrier
  if (ctx.carrierId === p.id && b.mode === 'held') {
    const goalX = attackGoalX(p.team, ctx.state.ends);
    const distGoal = Math.hypot(goalX - p.x, 0 - p.z);
    const pressured = isPressured(p, ctx);

    if (s.phase === 'kickIn') {
      intent.wantKick = true;
      intent.power = 0.75;
      const selected = bestKickTarget(p, ctx);
      const target = selected ?? { x: dir * 30, z: (p.number % 2 ? 1 : -1) * 40 };
      aim(intent, p, target.x, target.z);
      return observeDecision(ctx, p, intent, {
        intent: 'kick_in', reason: 'authoritative kick-in disposal decision', owner: 'carrier',
        targetStatus: 'observed', target: { x: target.x, z: target.z },
        targetPlayerId: selected?.player.id,
        assignmentStatus: selected ? 'observed' : 'not_applicable',
      });
    }

    const heldTime = ctx.heldTime ?? ctx.liveTime;
    const standing = s.phase === 'freeKick';
    // A mark near goal but too wide or too far for a shot is played like any other.
    const liningUp = standing && takesSetShot(p, s, ctx.difficulty);
    const settled = heldTime > (standing ? liningUp ? SET_SHOT_ROUTINE_S : MARK_SETTLE_S : GATHER_SETTLE_S);

    // The oval runs on behind the goal line; nobody can score from back there.
    const inFront = (goalX - p.x) * dir > 1;
    // Shoot on the chance of a goal, not merely on being inside 50. A poor angle
    // or a long shot under pressure is worked to a better spot instead.
    // After the siren there is nothing else to do with it.
    const lastKick = standing && !!s.clock.siren;
    if (inFront && (lastKick || (insideAttackArc(p.x, p.z, p.team, s.ends) && distGoal < MAX_SHOT_METRES)) && (!standing || settled)) {
      const window = goalWindow(p.x, p.z, p.team, s.ends);
      const chance = goalChance(window.half, kickSpread(p, ctx.difficulty, { setShot: standing, pressured }));
      if (lastKick || chance >= (standing || pressured ? SHOT_CHANCE_TAKE : SHOT_CHANCE_OPEN)) {
        intent.wantKick = true;
        intent.power = Math.min(1, 0.55 + distGoal / 70);
        intent.shot = true;
        intent.aimX = window.dirX;
        intent.aimZ = window.dirZ;
        return observeDecision(ctx, p, intent, {
          intent: 'shot', reason: 'authoritative set/open-play shot decision', owner: 'carrier',
          targetStatus: 'observed', target: { x: goalX, z: 0 }, assignmentStatus: 'not_applicable',
        });
      }
    }

    // In space he plays on at once and carries it; a crowded mark is taken from the spot, after a breath.
    if (standing && !liningUp && heldTime > PLAY_ON_GLANCE_S && !isPressured(p, ctx, PLAY_ON_SPACE)) {
      const gap = bestRunGap(p, ctx);
      intent.playOn = true;
      intent.moveX = gap.x;
      intent.moveZ = gap.z;
      intent.sprint = true;
      return observeDecision(ctx, p, intent, {
        intent: 'carrier_advance', reason: 'authoritative play-on from a mark in space',
        owner: 'carrier', targetStatus: 'direction_only', aim: { x: gap.x, z: gap.z },
        assignmentStatus: 'not_applicable',
      });
    }
    if (standing && !settled) {
      return observeDecision(ctx, p, intent, {
        intent: 'set_kick_routine', reason: 'authoritative pause before a set kick', owner: 'carrier',
        targetStatus: 'not_applicable', assignmentStatus: 'not_applicable',
      });
    }

    const handballRate = ctx.difficulty === 'afl' ? 0.068 : ctx.difficulty === 'club' ? 0.09 : 0.04;
    if (pressured && ctx.rng() < handballRate * diff.reaction) {
      const mate = bestHandballTarget(p, ctx);
      if (mate) {
        intent.wantHandball = true;
        aim(intent, p, mate.x, mate.z);
        return observeDecision(ctx, p, intent, {
          intent: 'handball', reason: 'authoritative pressured handball decision', owner: 'carrier',
          targetStatus: 'observed', target: { x: mate.x, z: mate.z },
          targetPlayerId: mate.player.id, assignmentStatus: 'observed',
        });
      }
    }

    // run into open space (auto-bounce handled by the sim)
    const carryOn = (): AiIntent => {
      const gap = bestRunGap(p, ctx);
      intent.moveX = gap.x;
      intent.moveZ = gap.z;
      // Flat out with someone after him or open grass ahead.
      intent.sprint = isPressured(p, ctx, 12) || heldTime < 2.5;
      return observeDecision(ctx, p, intent, {
        intent: 'carrier_advance', reason: 'authoritative open-space run direction; no destination recorded',
        owner: 'carrier', targetStatus: 'direction_only', aim: { x: gap.x, z: gap.z },
        assignmentStatus: 'not_applicable',
      });
    };

    // In space he carries it; a man on him hurries the kick.
    // Few run far enough to have to bounce it: the further he goes, the more he looks for a man.
    const far = Math.min(1, Math.max(0, (ctx.runMetres ?? 0) - LOOK_UP_METRES) / 3);
    const kickRate = standing ? 1 : (pressured ? 0.031 : 0) + 0.003 * diff.reaction + LOOK_UP_RATE * far;
    if ((settled || pressured) && ctx.liveTime > 0.45 && ctx.rng() < kickRate) {
      const target = bestKickTarget(p, ctx);
      // Inside 50 with nobody better placed: run on at goal while there is room, and have a shot when there is not.
      const alone = !target && inFront && insideAttackArc(p.x, p.z, p.team, s.ends) && ctx.difficulty !== 'rookie';
      if (alone && (standing || pressured)) {
        const window = goalWindow(p.x, p.z, p.team, s.ends);
        intent.wantKick = true;
        intent.power = Math.min(1, 0.55 + distGoal / 70);
        intent.shot = true;
        intent.aimX = window.dirX;
        intent.aimZ = window.dirZ;
        return observeDecision(ctx, p, intent, {
          intent: 'shot', reason: 'authoritative shot with nobody better placed', owner: 'carrier',
          targetStatus: 'observed', target: { x: goalX, z: 0 }, assignmentStatus: 'not_applicable',
        });
      }
      if (alone) return carryOn();
      intent.wantKick = true;
      const fallback = { x: p.x + dir * 40, z: p.z * 0.4 };
      const destination = target ? leadPoint(p, target.player) : fallback;
      const reach = Math.hypot(destination.x - p.x, destination.z - p.z);
      intent.power = kickPowerFor(reach);
      aim(intent, p, destination.x, destination.z);
      return observeDecision(ctx, p, intent, {
        intent: 'kick', reason: 'authoritative timed disposal decision', owner: 'carrier',
        targetStatus: 'observed', target: { x: destination.x, z: destination.z },
        targetPlayerId: target?.player.id,
        assignmentStatus: target ? 'observed' : 'not_applicable',
      });
    }

    return carryOn();
  }

  // --------------------------------------------------------- ball contest
  const loose = b.mode === 'loose';
  const ballSpeed = Math.hypot(b.vx, b.vz);
  const restingLoose = loose && ballSpeed < 1.4;
  const job = ctx.jobs?.get(p.id);
  const mayChase = job ? job.kind === 'contest' : teammatesCloserToBall(p, ctx) < 2;
  const chaseThis =
    mayChase &&
    ((loose && (distBall < 9 || b.y > 2 || job?.kind === 'contest')) ||
      restingLoose ||
      (ctx.possessingTeam !== null && ctx.possessingTeam !== p.team && distBall < 6.5) ||
      (ctx.carrierId !== null && isNearestChaser(p, ctx)));

  if (chaseThis) {
    // Run to where a rolling ball will be when he gets there, not at its tail.
    const lead = loose && distBall > 6 ? Math.min(1.2, distBall / 9) * diff.reaction : 0.28 * diff.reaction;
    const aerial = loose && b.y > 2 && job?.kind === 'contest';
    intent.moveX = normalize(aerial ? job.x - p.x : toBallX + b.vx * lead);
    intent.moveZ = normalize(aerial ? job.z - p.z : toBallZ + b.vz * lead);
    intent.sprint = distBall > 6;
    if (distBall < 1.6 && ctx.possessingTeam !== null && ctx.possessingTeam !== p.team) {
      intent.wantTackle = true;
    }
    const chaseTarget = aerial
      ? { x: job!.x, z: job!.z }
      : { x: b.x + b.vx * lead, z: b.z + b.vz * lead };
    return observeDecision(ctx, p, intent, {
      intent: intent.wantTackle ? 'tackle' : 'contest',
      reason: aerial ? 'authoritative aerial contest job' : 'authoritative predicted-ball chase',
      owner: 'chaser', targetStatus: 'observed', target: chaseTarget,
      assignmentStatus: 'not_applicable',
    });
  }

  // ------------------------------------------------ out of the crowd
  // A few of a side round the ball is enough: the next man gets out to where he can be used.
  if (s.phase === 'live' && distBall < CROWD_METRES && teammatesCloserToBall(p, ctx) >= (ctx.possessingTeam === p.team ? CROWD_ROUND_OWN_MAN : CROWD_A_SIDE)) {
    const d = distBall || 1;
    intent.moveX = -toBallX / d;
    intent.moveZ = -toBallZ / d;
    return observeDecision(ctx, p, intent, {
      intent: 'spread', reason: 'authoritative: enough of his side are at the ball already', owner: 'formation',
      targetStatus: 'direction_only', aim: { x: intent.moveX, z: intent.moveZ }, assignmentStatus: 'not_applicable',
    });
  }

  // -------------------------------------- TeamPlan tactical assignments
  if (
    job &&
    (job.kind === 'short' ||
      job.kind === 'outlet' ||
      job.kind === 'lead' ||
      job.kind === 'mark' ||
      job.kind === 'cover' ||
      job.kind === 'stage')
  ) {
    // A marker follows the man himself, not where he was when the job was given.
    const man = job.kind === 'mark' ? s.players.find((q) => q.id === job.targetId && !q.onBench) : undefined;
    const at = man ? markingSpot(man, ctx.difficulty, s.ends, b) : job;
    const spot = clampInside(at.x, at.z, man ? 4 : 6);
    const d = Math.hypot(spot.x - p.x, spot.z - p.z);
    if (d > 1.5) {
      intent.moveX = normalize(spot.x - p.x);
      intent.moveZ = normalize(spot.z - p.z);
      intent.sprint = d > (man ? SPRINT_TO_MAN : job.kind === 'lead' || job.kind === 'outlet' ? 8 : 11);
    }
    const marked = job.kind === 'mark' && job.targetId !== undefined;
    return observeDecision(ctx, p, intent, {
      intent: job.kind,
      reason: d > 1.5 ? 'authoritative utility-scored team job' : 'team job inside 1.5 m arrival tolerance',
      owner: job.kind === 'short' || job.kind === 'outlet' || job.kind === 'lead'
        ? 'support'
        : job.kind === 'mark' ? 'marking' : job.kind === 'stage' ? 'restart' : 'formation',
      targetStatus: 'observed', target: { x: spot.x, z: spot.z },
      targetPlayerId: marked ? job.targetId : undefined,
      assignmentStatus: job.kind === 'mark' ? marked ? 'observed' : 'unavailable' : 'not_applicable',
    });
  }

  // ------------------------------------------------ AFL goal-line spoil / guard
  if (p.role === 'fullback' && b.mode === 'loose') {
    const gl = decideGoalLineDefence(p, b, s.ends, { underPressure: isPressured(p, ctx) });
    if (gl.willIntercept) {
      intent.moveX = normalize(gl.targetX - p.x);
      intent.moveZ = normalize(gl.targetZ - p.z);
      intent.sprint = true;
      return observeDecision(ctx, p, intent, {
        intent: 'goal_line_defence', reason: 'authoritative goal-line interception decision',
        owner: 'other_ai', targetStatus: 'observed', target: { x: gl.targetX, z: gl.targetZ },
        assignmentStatus: 'not_applicable',
      });
    }
  }

  // ---------------------------------- goal-side marking fallback (no TeamPlan)
  if (
    !ctx.jobs &&
    ctx.possessingTeam !== null &&
    ctx.possessingTeam !== p.team &&
    (p.role === 'fullback' || p.role === 'keyDefender' || p.role === 'halfBack')
  ) {
    const ownGoalX = defendGoalX(p.team, ctx.state.ends);
    const defenders = s.players
      .filter(
        (q) =>
          q.team === p.team &&
          !q.onBench &&
          (q.role === 'fullback' || q.role === 'keyDefender' || q.role === 'halfBack')
      )
      .sort((a, b2) => a.id - b2.id);
    const attackers = s.players.filter(
      (q) => q.team !== p.team && !q.onBench && q.id !== ctx.carrierId
    );
    const taken = new Set<number>();
    let mark: PlayerState | null = null;
    for (const d of defenders) {
      let best: PlayerState | null = null;
      let bd = 26 * 26;
      for (const a of attackers) {
        if (taken.has(a.id)) continue;
        if (Math.abs(a.x - ownGoalX) > 55) continue;
        const dd = (a.x - d.x) ** 2 + (a.z - d.z) ** 2;
        if (dd < bd) {
          bd = dd;
          best = a;
        }
      }
      if (best) taken.add(best.id);
      if (d.id === p.id) {
        mark = best;
        break;
      }
    }
    if (mark) {
      const gx = ownGoalX - mark.x;
      const gz = -mark.z;
      const gl = Math.hypot(gx, gz) || 1;
      const tx = mark.x + (gx / gl) * 1.8;
      const tz = mark.z + (gz / gl) * 1.8;
      const dd = Math.hypot(tx - p.x, tz - p.z);
      intent.moveX = normalize(tx - p.x);
      intent.moveZ = normalize(tz - p.z);
      intent.sprint = dd > 6;
      return observeDecision(ctx, p, intent, {
        intent: 'mark', reason: 'authoritative goal-side marking fallback', owner: 'marking',
        targetStatus: 'observed', target: { x: tx, z: tz }, targetPlayerId: mark.id,
        assignmentStatus: 'observed',
      });
    }
  }

  // ------------------------------------------------------------- shape up
  const home = homePosition(p, b.x, b.z, s.phase, s.ends);
  const hx = home.x - p.x;
  const hz = home.z - p.z;
  const d = Math.hypot(hx, hz);
  if (d > 2.2) {
    intent.moveX = normalize(hx);
    intent.moveZ = normalize(hz);
    intent.sprint = d > 16;
  }

  return observeDecision(ctx, p, intent, {
    intent: 'shape', reason: d > 2.2 ? 'authoritative role-home shape command' : 'role home inside 2.2 m arrival tolerance',
    owner: 'formation', targetStatus: 'observed', target: { x: home.x, z: home.z },
    assignmentStatus: 'not_applicable',
  });
}

/** How many teammates are closer to the ball than this player — caps the pack. */
function teammatesCloserToBall(p: PlayerState, ctx: AiContext): number {
  const b = ctx.state.ball;
  const d = (b.x - p.x) ** 2 + (b.z - p.z) ** 2;
  let n = 0;
  for (const q of ctx.state.players) {
    if (q.team !== p.team || q.id === p.id || q.onBench || q.down) continue;
    if ((b.x - q.x) ** 2 + (b.z - q.z) ** 2 < d) n++;
  }
  return n;
}

function isPressured(p: PlayerState, ctx: AiContext, within = 3.2): boolean {
  for (const q of ctx.state.players) {
    if (q.team === p.team || q.onBench || q.down) continue;
    if (Math.hypot(q.x - p.x, q.z - p.z) < within) return true;
  }
  return false;
}

function isNearestChaser(p: PlayerState, ctx: AiContext): boolean {
  const b = ctx.state.ball;
  let best = Infinity;
  let mine = Infinity;
  for (const q of ctx.state.players) {
    if (q.onBench || q.down) continue;
    const d = (q.x - b.x) ** 2 + (q.z - b.z) ** 2;
    if (d < best) best = d;
    if (q.team === p.team && d < mine) mine = d;
  }
  return mine <= best * 1.05;
}

/** #831 sport profile: map a candidate receiver to the shared scorer's context. */
function kickTargetFeatCtx(q: PlayerState, ctx: AiContext): AiFeatCtx {
  const b = ctx.state.ball;
  const distBall = Math.hypot(q.x - b.x, q.z - b.z);
  let nearestTeam = 1e9;
  for (const o of ctx.state.players) {
    if (o.id === q.id || o.onBench) continue;
    const d = Math.hypot(o.x - q.x, o.z - q.z);
    if (d < nearestTeam) nearestTeam = d;
  }
  if (!Number.isFinite(nearestTeam) || nearestTeam > 1e8) nearestTeam = 8;
  const roleMap: Record<string, number> = {
    fullForward: 0, keyForward: 0, halfForward: 0,
    midfielder: 1,
    fullback: 2, keyDefender: 2, halfBack: 2,
    ruck: 3,
  };
  return {
    stamina01: q.stamina,
    distBall,
    nearestTeam,
    role: roleMap[q.role] ?? 1,
    teamInPossession: ctx.possessingTeam === null ? -1 : ctx.possessingTeam,
    relX: b.x - q.x,
    relZ: b.z - q.z,
  };
}

/** Power that drops a kick at chest height `metres` away (launchKick, shared ball model). */
export function kickPowerFor(metres: number): number {
  return Math.max(0.05, Math.min(1, (metres - 9) / 62));
}

/** He does not aim a pass closer to the boundary than this, metres: over the line is a free kick. */
const BOUNDARY_SENSE = 11;
const LINE_RISK_METRES = 20;
const LINE_RISK_WEIGHT = 0.5;
/** Inside 50 he passes only to a man who sees this much more of the goals than he does. */
const BETTER_SHOT = 1.4;

/** Where a receiver will be when a kick from `p` comes down. */
function leadPoint(p: PlayerState, q: PlayerState): { x: number; z: number } {
  const flight = 0.56 + 2.45 * kickPowerFor(Math.hypot(q.x - p.x, q.z - p.z));
  // Leads slow and turn, so trust three quarters of the run.
  return clampInside(inFrontOfGoals(q.x + q.vx * flight * 0.75, 2), q.z + q.vz * flight * 0.75, BOUNDARY_SENSE);
}

/** Best forward/switch target to kick to: leads, space, support-lane bonus, and scoring value. */
export function bestKickTarget(
  p: PlayerState,
  ctx: AiContext
): { x: number; z: number; player: PlayerState } | null {
  const dir = attackDir(p.team, ctx.state.ends);
  const goalX = attackGoalX(p.team, ctx.state.ends);
  const allowSwitch = ctx.difficulty === 'afl';
  const minForward = allowSwitch ? -12 : -4;
  // #831: in learned/hybrid mode the shared scorer ranks candidates
  // (suitability = max(uSHORT, uLEAD) — receiver support quality); rule mode
  // (default, or no model registered) keeps the legacy scalar exactly.
  const scorerActive = aiMlActive();
  const insideFifty = ctx.difficulty !== 'rookie' && insideAttackArc(p.x, p.z, p.team, ctx.state.ends);
  let best: { x: number; z: number; player: PlayerState; score: number } | null = null;
  for (const q of ctx.state.players) {
    if (q.team !== p.team || q.id === p.id || q.onBench || q.down) continue;
    const dx = q.x - p.x;
    if (dx * dir < minForward) continue;
    const dist = Math.hypot(dx, q.z - p.z);
    if (dist < 8 || dist > MAX_PASS_METRES) continue;
    if ((goalX - q.x) * dir < 2) continue; // standing behind the goals
    let score: number;
    if (scorerActive) {
      const u = scoreRegistered(kickTargetFeatCtx(q, ctx));
      score = Math.max(u[2], u[4]); // SHORT, LEAD
    } else {
      const dGoal = Math.hypot(goalX - q.x, q.z * 0.7);
      if (insideFifty && goalWindow(q.x, q.z, q.team, ctx.state.ends).half < goalWindow(p.x, p.z, p.team, ctx.state.ends).half * BETTER_SHOT) continue;
      let minOpp = 20;
      let pressure = 0;
      for (const o of ctx.state.players) {
        if (o.team === p.team || o.onBench || o.down) continue;
        const od = Math.hypot(o.x - q.x, o.z - q.z);
        if (od < minOpp) minOpp = od;
        pressure += Math.max(0, 8 - od);
      }
      const qJob = ctx.jobs?.get(q.id)?.kind;
      const laneBonus =
        ctx.difficulty === 'rookie'
          ? 0
          : qJob === 'lead' || qJob === 'outlet'
            ? 3.8
            : qJob === 'short'
              ? 2.2
              : 0;
      // Rookie ignores wide switch options and space bonuses.
      const switchPenalty = dx * dir < 0 && minOpp < 12 ? -8 : 0;
      const pressureWeight = ctx.difficulty === 'afl' ? 0.75 : ctx.difficulty === 'club' ? 0.55 : 0.3;
      score =
        -dGoal * 0.15 -
        // A longer kick sprays further and hangs longer for the defence.
        Math.max(0, dist - 22) * 0.14 -
        pressure * pressureWeight +
        laneBonus +
        switchPenalty -
        // Missed, a kick to a man on the boundary rolls out and is a free kick to the others.
        Math.max(0, LINE_RISK_METRES - metresInside(q.x, q.z)) * LINE_RISK_WEIGHT +
        ctx.rng() * (ctx.difficulty === 'rookie' ? 4.0 : 1.8);
    }
    if (!best || score > best.score) {
      const leadX = q.x + q.vx * 0.25 + dir * 2.5;
      const leadZ = q.z + q.vz * 0.25;
      best = { x: leadX, z: leadZ, player: q, score };
    }
  }
  return best ? { x: best.x, z: best.z, player: best.player } : null;
}

function bestHandballTarget(p: PlayerState, ctx: AiContext): { x: number; z: number; player: PlayerState } | null {
  let best: { x: number; z: number; player: PlayerState; score: number } | null = null;
  for (const q of ctx.state.players) {
    if (q.team !== p.team || q.id === p.id || q.onBench || q.down) continue;
    const d = Math.hypot(q.x - p.x, q.z - p.z);
    if (d < 4 || d > 24) continue;
    let minOpp = 15;
    for (const o of ctx.state.players) {
      if (o.team === p.team || o.onBench || o.down) continue;
      const od = Math.hypot(o.x - q.x, o.z - q.z);
      if (od < minOpp) minOpp = od;
    }
    const qJob = ctx.jobs?.get(q.id)?.kind;
    const jobBonus = qJob === 'short' || qJob === 'outlet' ? 5 : 0;
    const score = minOpp * 1.8 + jobBonus - d * 0.35;
    if (!best || score > best.score) best = { x: q.x + q.vx * 0.2, z: q.z + q.vz * 0.2, player: q, score };
  }
  return best ? { x: best.x, z: best.z, player: best.player } : null;
}

/** Run direction that opens the best kicking lane. */
function bestRunGap(p: PlayerState, ctx: AiContext): { x: number; z: number } {
  const dir = attackDir(p.team, ctx.state.ends);
  let bestX: number = dir;
  let bestZ = -p.z * 0.02;
  let bestScore = -Infinity;
  const speed = Math.hypot(p.vx, p.vz);
  for (let a = -1.1; a <= 1.1; a += 0.28) {
    const dx = Math.cos(a) * dir;
    const dz = Math.sin(a);
    let pressure = 0;
    for (const o of ctx.state.players) {
      if (o.team === p.team || o.onBench || o.down) continue;
      const px = p.x + dx * 6 - o.x;
      const pz = p.z + dz * 6 - o.z;
      pressure += Math.max(0, 7 - Math.hypot(px, pz));
    }
    const forward = dx * dir * 3;
    // Hold the line he is running: changing his mind every tick costs him his pace.
    const hold = speed > 1.5 ? ((dx * p.vx + dz * p.vz) / speed) * 7 : 0;
    // Nor does he run himself over the boundary.
    const wide = Math.max(0, Math.abs(p.z + dz * 10) - 58) * 0.25;
    const score = forward + hold - wide - pressure * 1.35 + ctx.rng() * 0.6;
    if (score > bestScore) {
      bestScore = score;
      bestX = dx;
      bestZ = dz;
    }
  }
  return { x: bestX, z: bestZ };
}

function normalize(v: number): number {
  return Math.max(-1, Math.min(1, v));
}

function aim(intent: AiIntent, p: PlayerState, x: number, z: number): void {
  const dx = x - p.x;
  const dz = z - p.z;
  const d = Math.hypot(dx, dz) || 1;
  intent.aimX = dx / d;
  intent.aimZ = dz / d;
}
