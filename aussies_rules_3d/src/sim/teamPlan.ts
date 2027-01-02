import { predictDrop } from './ball';
import { attackDir, attackGoalX, clampInside, defendGoalX, inFrontOfGoals } from '../rules/field';
import { slotOf, type Ends, type MatchState, type PlayerState } from '../rules/types';

export type Difficulty = 'rookie' | 'club' | 'afl';

export type TeamJobKind =
  | 'contest'
  | 'short'
  | 'outlet'
  | 'lead'
  | 'mark'
  | 'cover'
  | 'stage'
  | 'shape';

export interface JobUtility {
  space: number;
  pressure: number;
  role: number;
  fatigue: number;
  total: number;
}

export interface TeamJob {
  kind: TeamJobKind;
  x: number;
  z: number;
  utility?: JobUtility;
  targetId?: number;
}

export interface SpacingTelemetry {
  playersWithin5mOfBall: number;
  playersWithin10mOfBall: number;
  meanNearestNeighbourMetres: number;
  teamLongitudinalSpreadMetres: [number, number];
  teamLateralSpreadMetres: [number, number];
}

export interface TeamPlanDiagnostics {
  replans: number;
  roleChanges: number;
  turnovers: number;
  meanUtility: number;
  intentCounts: Record<TeamJobKind, number>;
  lastSpacing: SpacingTelemetry | null;
}

function emptyIntentCounts(): Record<TeamJobKind, number> {
  return {
    contest: 0,
    short: 0,
    outlet: 0,
    lead: 0,
    mark: 0,
    cover: 0,
    stage: 0,
    shape: 0,
  };
}

function round2(n: number): number {
  return Math.round(n * 100) / 100;
}

/** A defender keeps the man he has unless another is this much better placed for him. */
const KEEP_HIS_MAN_METRES = 12;
/** How much each metre nearer goal makes a man worth picking up. */
const DANGER_WEIGHT = 0.4;
/** Midfielders and wingers who run back for a man nobody has: how many, how near goal he is, and how far they will come, metres. */
const HELP_BACK = 2;
const HELP_BACK_INSIDE = 50;
const HELP_BACK_FROM = 20;
/** A man this near the ball has company already. */
const HELP_BACK_CLEAR = 15;

/** A ball dropping this near his own goal brings a third defender across: the 50 m arc and a little over, metres. */
const HELP_METRES = 60;

/** Where else a receiver may lead, up and across the ground from the spot he is wanted at. */
const LEAD_OPTIONS = [[0, 0], [9, 0], [-9, 0], [0, 9], [0, -9], [7, 7], [7, -7], [-7, 7], [-7, -7]] as const;
/** More room than this is no extra use to him. */
const OPEN_ENOUGH_METRES = 12;

/** With the ball this far off a defender starts to drop away from his man, to see both. */
const LOOSE_FROM_METRES = 45;
const LOOSE_AT_MOST = 2;

/** Where a man is marked from: a step or two goal-side of where he is about to be, more while the ball is far away. */
export function markingSpot(target: PlayerState, difficulty: Difficulty, ends: Ends, ball?: { x: number; z: number }): { x: number; z: number } {
  const off = ball ? Math.hypot(ball.x - target.x, ball.z - target.z) - LOOSE_FROM_METRES : 0;
  const cushion = (difficulty === 'afl' ? 2.3 : difficulty === 'club' ? 2.5 : 3.0) + Math.min(LOOSE_AT_MOST, Math.max(0, off * 0.15));
  const ahead = difficulty === 'afl' ? 0.4 : difficulty === 'club' ? 0.25 : 0;
  const x = target.x + target.vx * ahead;
  const z = target.z + target.vz * ahead;
  const gx = defendGoalX(target.team === 0 ? 1 : 0, ends) - x;
  const length = Math.hypot(gx, z) || 1;
  return clampInside(x + (gx / length) * cushion, z - (z / length) * cushion, 4);
}

/** Persistent, utility-scored Perception -> Intent -> Execution assignments (no RNG consumption). */
export class TeamPlan {
  private remaining = 0;
  private holder: number | null = null;
  private lastPossessingTeam: number | null = null;
  private phase = '';
  private ruckUp = false;
  private roster = '';
  private difficulty: Difficulty = 'afl';
  readonly diagnostics: TeamPlanDiagnostics = {
    replans: 0,
    roleChanges: 0,
    turnovers: 0,
    meanUtility: 0,
    intentCounts: emptyIntentCounts(),
    lastSpacing: null,
  };
  jobs = new Map<number, TeamJob>();

  update(state: MatchState, dt: number, difficulty: Difficulty = 'afl'): Map<number, TeamJob> {
    this.remaining -= dt;
    // From the whistle until a hand gets to the ball, everyone but the ruckmen waits around the drop.
    const ruckUp = state.nominatedRucks[0] !== null || state.nominatedRucks[1] !== null;
    const roster = state.players.filter((p) => !p.onBench).map((p) => p.id).join(',');
    if (
      this.remaining > 0 &&
      this.holder === state.ball.holderId &&
      this.phase === state.phase &&
      this.ruckUp === ruckUp &&
      this.roster === roster &&
      this.difficulty === difficulty
    ) {
      return this.jobs;
    }

    const b = state.ball;
    const carrier = state.players.find((p) => p.id === b.holderId && b.mode === 'held') ?? null;
    const possessingTeam = carrier ? carrier.team : null;
    if (
      this.lastPossessingTeam !== null &&
      possessingTeam !== null &&
      this.lastPossessingTeam !== possessingTeam
    ) {
      this.diagnostics.turnovers++;
    }
    if (possessingTeam !== null) this.lastPossessingTeam = possessingTeam;

    this.phase = state.phase;
    this.ruckUp = ruckUp;
    this.roster = roster;
    this.difficulty = difficulty;
    this.diagnostics.replans++;
    const previous = this.jobs;
    this.remaining = difficulty === 'afl' ? 0.55 : difficulty === 'club' ? 0.8 : 1.05;
    this.holder = state.ball.holderId;
    this.jobs = new Map();

    // --------------------------------------------------------- 1. Perception
    const landing = ruckUp ? { x: state.restartX, z: state.restartZ } : b.mode === 'loose' && (b.y > 2 || b.vy > 2) ? predictDrop(b) : b;
    const anchor = clampInside(landing.x, landing.z, 4);
    const activePlayers = state.players.filter((p) => !p.onBench && !p.down);

    const spaceAt = (x: number, z: number, team: 0 | 1): number => {
      let best = 30;
      for (const o of activePlayers) {
        if (o.team === team) continue;
        const d = Math.hypot(o.x - x, o.z - z);
        if (d < best) best = d;
      }
      return best;
    };

    /** The opening nearest where the plan wants a receiver, so he leads away from his man and not to a fixed spot. */
    const opening = (spot: { x: number; z: number }, team: 0 | 1): { x: number; z: number } => {
      if (difficulty === 'rookie') return spot;
      let best = spot;
      let bestScore = -Infinity;
      for (const [dx, dz] of LEAD_OPTIONS) {
        const at = clampInside(inFrontOfGoals(spot.x + attackDir(team, state.ends) * dx, 6), spot.z + dz, 9);
        const score = Math.min(OPEN_ENOUGH_METRES, spaceAt(at.x, at.z, team)) - Math.hypot(at.x - spot.x, at.z - spot.z) * 0.2;
        if (score > bestScore) { bestScore = score; best = at; }
      }
      return best;
    };

    // --------------------------------------------- 2. Intent & Utility Score
    for (const team of [0, 1] as const) {
      const dir = attackDir(team, state.ends);
      const defendGoal = defendGoalX(team, state.ends);
      const attackGoal = attackGoalX(team, state.ends);
      const players = activePlayers
        .filter((p) => p.team === team && p.id !== carrier?.id)
        .sort(
          (a, c) =>
            Math.hypot(a.x - anchor.x, a.z - anchor.z) -
              Math.hypot(c.x - anchor.x, c.z - anchor.z) || a.id - c.id
        );

      for (const p of players) {
        this.jobs.set(p.id, {
          kind: 'shape',
          x: p.x,
          z: p.z,
          utility: {
            space: round2(spaceAt(p.x, p.z, team) / 30),
            pressure: 0,
            role: 0.5,
            fatigue: round2(p.stamina),
            total: round2(0.5 * p.stamina),
          },
        });
      }

      // Restarts retain role homes, not inherited contest/receiving pressure.
      // A set kick is not one of them: the taker's side leads, the other mans up.
      const setKick = state.phase === 'freeKick' && carrier !== null;
      if ((state.phase !== 'live' && !setKick) || ruckUp) {
        if (state.phase === 'ballUp' || state.phase === 'throwIn' || (ruckUp && state.phase === 'live')) {
          const length = Math.hypot(anchor.x, anchor.z) || 1;
          const ix = length > 1 ? -anchor.x / length : 1;
          const iz = length > 1 ? -anchor.z / length : 0;
          const side = attackDir(team, state.ends);
          players.filter((p) => !state.nominatedRucks.includes(p.id)).slice(0, 2).forEach((p, rank) => {
            const lateral = side * (rank === 0 ? 2.5 : 4);
            const spot = clampInside(
              anchor.x + ix * (4 + rank * 5) - iz * lateral,
              anchor.z + iz * (4 + rank * 5) + ix * lateral,
              3
            );
            this.jobs.set(p.id, {
              kind: 'stage',
              x: spot.x,
              z: spot.z,
              utility: { space: 0.5, pressure: 0.9, role: 0.9, fatigue: round2(p.stamina), total: 0.85 },
            });
          });
        }
        continue;
      }

      const attack = carrier?.team === team;
      const assigned = new Set<number>();

      // --- 2a. Contest assignment (capped pack: <= 2 chasers per team) ---
      if (setKick && !attack && players.length > 0) {
        // One man stands the mark, 5 m goal-side; nobody else crowds the kicker.
        const onMark = players[0];
        const spot = clampInside(inFrontOfGoals(anchor.x - dir * 5, 1), anchor.z, 3);
        assigned.add(onMark.id);
        this.jobs.set(onMark.id, {
          kind: 'stage',
          x: spot.x,
          z: spot.z,
          utility: { space: 0, pressure: 0.9, role: 0.9, fatigue: round2(onMark.stamina), total: 0.85 },
        });
      } else if (!attack) {
        const ballDistFromOwnGoal = Math.abs(anchor.x - defendGoal);
        // A third man comes across to a ball dropping inside his own 50.
        const helpInFifty = !carrier && difficulty !== 'rookie' && ballDistFromOwnGoal < HELP_METRES;
        const contestQuota = helpInFifty ? 3 : !carrier ? 2 : difficulty === 'rookie' ? 1 : 2;
        const scoredContest = players
          .map((p) => {
            const dBall = Math.hypot(p.x - anchor.x, p.z - anchor.z);
            const pressureScore = Math.max(0, 1 - dBall / 80);
            const roleFit =
              dBall < 15
                ? 0.25
                : p.role === 'midfielder' || p.role === 'ruck'
                  ? 0.25
                  : p.role === 'fullback' && ballDistFromOwnGoal > 59
                    ? -0.85
                    : p.role === 'keyDefender' && ballDistFromOwnGoal > 74
                      ? -0.45
                      : 0.08;
            const fatigue = p.stamina * 0.12;
            // A man just up from a tackle leaves the next contest to a team-mate.
            const winded = p.tackleCooldown > 0.6 ? -0.6 : 0;
            const total = pressureScore * 1.4 + roleFit + fatigue + winded;
            return { p, total, utility: { space: 0, pressure: round2(pressureScore), role: round2(roleFit), fatigue: round2(p.stamina), total: round2(total) } };
          })
          .sort((a, c) => c.total - a.total || a.p.id - c.p.id);

        for (const item of scoredContest.slice(0, contestQuota)) {
          assigned.add(item.p.id);
          this.jobs.set(item.p.id, {
            kind: 'contest',
            x: anchor.x,
            z: anchor.z,
            utility: item.utility,
          });
        }
      }

      // --- 2b. Attacking / loose-ball receiving lanes (short + wide switch outlet + leads) ---
      if (!carrier || attack) {
        const side = anchor.z > 0 ? -1 : 1;
        const shortSpot = clampInside(
          inFrontOfGoals(anchor.x + dir * (attack ? 11 : 6)),
          anchor.z + side * (attack ? 13 : 10),
          8
        );
        const outletSpot = clampInside(
          inFrontOfGoals(anchor.x + dir * (attack ? 22 : 16)),
          anchor.z - side * (attack ? 24 : 18),
          8
        );
        const pickReceiver = (wanted: { x: number; z: number }, kind: 'short' | 'outlet') => {
          const spot = opening(wanted, team);
          const candidates = players.filter((p) => !assigned.has(p.id));
          if (candidates.length === 0) return;
          const ranked = candidates
            .map((p) => {
              const dSpot = Math.hypot(p.x - spot.x, p.z - spot.z);
              const space = spaceAt(spot.x, spot.z, team) / 30;
              const roleFit =
                p.role === 'midfielder' || p.role === 'halfForward' || p.role === 'halfBack'
                  ? 0.35
                  : p.role === 'fullback'
                    ? -0.55
                    : 0.1;
              const distScore = Math.max(0, 1 - dSpot / 70);
              const total = distScore * 0.9 + space * 0.45 + roleFit + p.stamina * 0.15;
              return {
                p,
                utility: {
                  space: round2(space),
                  pressure: round2(distScore),
                  role: round2(roleFit),
                  fatigue: round2(p.stamina),
                  total: round2(total),
                },
              };
            })
            .sort((a, c) => c.utility.total - a.utility.total || a.p.id - c.p.id);
          const pick = ranked[0];
          assigned.add(pick.p.id);
          this.jobs.set(pick.p.id, {
            kind,
            x: spot.x,
            z: spot.z,
            utility: pick.utility,
          });
        };
        pickReceiver(shortSpot, 'short');
        pickReceiver(outletSpot, 'outlet');

        // Staggered forward leads when actually in possession (never collapse to z = 0).
        if (attack && difficulty !== 'rookie') {
          const leadQuota = difficulty === 'afl' ? 2 : 1;
          const forwards = players.filter(
            (p) =>
              !assigned.has(p.id) &&
              (p.role === 'keyForward' || p.role === 'fullForward' || p.role === 'halfForward')
          );
          // Correct clamping toward attacking goal regardless of team direction:
          const clampForwardX = (rawX: number, minGoalDist: number) =>
            dir === 1
              ? Math.min(attackGoal - minGoalDist, rawX)
              : Math.max(attackGoal + minGoalDist, rawX);
          const leadTargets = [
            clampInside(clampForwardX(Math.max(anchor.x * dir, 26) * dir + dir * 26, 16), side * 18, 9),
            clampInside(clampForwardX(Math.max(anchor.x * dir, 30) * dir + dir * 32, 14), -side * 22, 9),
          ];
          leadTargets.slice(0, leadQuota).forEach((wanted, idx) => {
            const spot = opening(wanted, team);
            const avail = forwards.filter((p) => !assigned.has(p.id));
            if (avail.length === 0) return;
            const ranked = avail
              .map((p) => {
                const d = Math.hypot(p.x - spot.x, p.z - spot.z);
                const sp = spaceAt(spot.x, spot.z, team) / 30;
                const total = Math.max(0, 1 - d / 65) + sp * 0.6 + p.stamina * 0.2;
                return { p, sp, total };
              })
              .sort((a, c) => c.total - a.total || a.p.id - c.p.id);
            const chosen = ranked[0];
            assigned.add(chosen.p.id);
            this.jobs.set(chosen.p.id, {
              kind: 'lead',
              x: spot.x,
              z: spot.z,
              utility: {
                space: round2(chosen.sp),
                pressure: 0.25,
                role: 0.8,
                fatigue: round2(chosen.p.stamina),
                total: round2(chosen.total),
              },
            });
            void idx;
          });
        }
      }

      // --- 2c. Defensive structure: goal-side 1-on-1 marking + corridor cover ---
      // They stay with him while the ball is loose too, and only leave him to go and win it.
      const defending = carrier ? !attack : this.lastPossessingTeam !== null && this.lastPossessingTeam !== team;
      if (defending) {
        const markRange = difficulty === 'afl' ? 84 : difficulty === 'club' ? 71 : 55;
        const opponents = activePlayers.filter(
          (p) => p.team !== team && p.id !== carrier?.id && Math.abs(p.x - defendGoal) < markRange
        );
        const defenders = players.filter(
          (p) => !assigned.has(p.id) && ['fullback', 'keyDefender', 'halfBack'].includes(p.role)
        );
        // Best pairs first, over the whole back line: the man he has, then the nearest, then the most dangerous.
        const pairs = defenders
          .flatMap((defender) => opponents.map((target) => {
            const spot = markingSpot(target, difficulty, state.ends, b);
            const kept = previous.get(defender.id)?.targetId === target.id ? KEEP_HIS_MAN_METRES : 0;
            return { defender, target, spot, cost: Math.hypot(spot.x - defender.x, spot.z - defender.z)
              + Math.abs(target.x - defendGoal) * DANGER_WEIGHT - kept };
          }))
          .sort((a, c) => a.cost - c.cost || a.defender.id - c.defender.id || a.target.id - c.target.id);
        const taken = new Set<number>();
        for (const { defender, target, spot } of pairs) {
          if (taken.has(target.id) || assigned.has(defender.id)) continue;
          taken.add(target.id);
          assigned.add(defender.id);
          this.jobs.set(defender.id, {
            kind: 'mark',
            x: spot.x,
            z: spot.z,
            targetId: target.id,
            utility: {
              space: round2(spaceAt(spot.x, spot.z, team) / 30),
              pressure: 0.75,
              role: 0.9,
              fatigue: round2(defender.stamina),
              total: round2(0.85 + defender.stamina * 0.15),
            },
          });
        }
      }

      // Forwards inside 50 whom the back line has not got to: the nearest of the others runs back with them.
      if (defending && difficulty !== 'rookie') {
        const marked = new Set([...this.jobs.values()].map((job) => job.targetId));
        const free = activePlayers
          .filter((p) => p.team !== team && p.id !== carrier?.id && !marked.has(p.id) && Math.abs(p.x - defendGoal) < HELP_BACK_INSIDE
            && Math.hypot(p.x - anchor.x, p.z - anchor.z) > HELP_BACK_CLEAR)
          .sort((a, c) => Math.abs(a.x - defendGoal) - Math.abs(c.x - defendGoal) || a.id - c.id);
        let left = HELP_BACK;
        for (const target of free) {
          if (left === 0) break;
          const spot = markingSpot(target, difficulty, state.ends, b);
          let helper: PlayerState | null = null;
          let nearest = HELP_BACK_FROM;
          for (const p of players) {
            if (assigned.has(p.id)) continue;
            // He stays with the man he ran back for, or goes back to his own job: he does not swap.
            const had = previous.get(p.id)?.targetId;
            if (had !== undefined && had !== target.id) continue;
            const d = Math.hypot(spot.x - p.x, spot.z - p.z) - (had === target.id ? KEEP_HIS_MAN_METRES : 0);
            if (d < nearest) { nearest = d; helper = p; }
          }
          if (!helper) continue;
          left--;
          assigned.add(helper.id);
          this.jobs.set(helper.id, {
            kind: 'mark',
            x: spot.x,
            z: spot.z,
            targetId: target.id,
            utility: {
              space: round2(spaceAt(spot.x, spot.z, team) / 30),
              pressure: 0.75,
              role: 0.6,
              fatigue: round2(helper.stamina),
              total: round2(0.7 + helper.stamina * 0.15),
            },
          });
        }
      }

      // Any unassigned deep defender holds staggered defensive-50 cover instead of drifting forward.
      for (const p of players) {
        if (assigned.has(p.id)) continue;
        if (p.role === 'fullback' || p.role === 'keyDefender') {
          const slot = slotOf(p);
          const coverX =
            p.role === 'fullback'
              ? defendGoal + dir * (attack ? 34 : 15)
              : defendGoal + dir * (attack ? 50 : 28);
          const coverZ = p.role === 'fullback' ? 0 : slot === 1 ? -15 : 15;
          const spot = clampInside(coverX, coverZ, 5);
          assigned.add(p.id);
          this.jobs.set(p.id, {
            kind: 'cover',
            x: spot.x,
            z: spot.z,
            utility: {
              space: round2(spaceAt(spot.x, spot.z, team) / 30),
              pressure: 0.15,
              role: 0.85,
              fatigue: round2(p.stamina),
              total: round2(0.65 + p.stamina * 0.2),
            },
          });
        }
      }
    }

    const counts = emptyIntentCounts();
    let utilSum = 0;
    let utilN = 0;
    for (const [id, job] of this.jobs) {
      counts[job.kind]++;
      if (job.utility) {
        utilSum += job.utility.total;
        utilN++;
      }
      if (previous.get(id)?.kind !== job.kind) this.diagnostics.roleChanges++;
    }
    this.diagnostics.intentCounts = counts;
    this.diagnostics.meanUtility = utilN > 0 ? round2(utilSum / utilN) : 0;
    this.diagnostics.lastSpacing = measureSpacing(state);
    return this.jobs;
  }
}

/** Read-only spacing & anti-swarming telemetry for acceptance harnesses (#693 / #698). */
export function measureSpacing(state: MatchState): SpacingTelemetry {
  const active = state.players.filter((p) => !p.onBench);
  const bx = state.ball.x;
  const bz = state.ball.z;
  let within5 = 0;
  let within10 = 0;
  let nnSum = 0;
  const minX: [number, number] = [Infinity, Infinity];
  const maxX: [number, number] = [-Infinity, -Infinity];
  const minZ: [number, number] = [Infinity, Infinity];
  const maxZ: [number, number] = [-Infinity, -Infinity];

  for (const p of active) {
    const db = Math.hypot(p.x - bx, p.z - bz);
    if (db <= 5.0) within5++;
    if (db <= 10.0) within10++;
    if (p.x < minX[p.team]) minX[p.team] = p.x;
    if (p.x > maxX[p.team]) maxX[p.team] = p.x;
    if (p.z < minZ[p.team]) minZ[p.team] = p.z;
    if (p.z > maxZ[p.team]) maxZ[p.team] = p.z;
    let best = Infinity;
    for (const q of active) {
      if (q.id === p.id) continue;
      const d = Math.hypot(p.x - q.x, p.z - q.z);
      if (d < best) best = d;
    }
    if (Number.isFinite(best)) nnSum += best;
  }

  return {
    playersWithin5mOfBall: within5,
    playersWithin10mOfBall: within10,
    meanNearestNeighbourMetres: active.length > 0 ? round2(nnSum / active.length) : 0,
    teamLongitudinalSpreadMetres: [
      Number.isFinite(minX[0]) ? round2(maxX[0] - minX[0]) : 0,
      Number.isFinite(minX[1]) ? round2(maxX[1] - minX[1]) : 0,
    ],
    teamLateralSpreadMetres: [
      Number.isFinite(minZ[0]) ? round2(maxZ[0] - minZ[0]) : 0,
      Number.isFinite(minZ[1]) ? round2(maxZ[1] - minZ[1]) : 0,
    ],
  };
}
