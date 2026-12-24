/**
 * #1007 slice 2 — family B/C/D telemetry producers for
 * `shared/acceptance/schema/telemetry.schema.json`.
 *
 * The scenario runner joins these records into each fixture's
 * `<id>.telemetry.jsonl`; `shared/acceptance/validate.mjs` checks every line
 * against the schema. Design rules (the shared/acceptance README):
 *
 *   - Missing evidence is never a pass: every field the headless sim cannot
 *     observe is listed in `missing`, never faked or defaulted.
 *   - Provenance is exact: the records carry the authoritative tick and the
 *     authoritative state only (positions/velocities from the MatchSim state),
 *     so a later render-side producer can join its pose evidence by
 *     (tick, playerId) without changing the record shape.
 */
import { attackDir, attackerAt } from '../src/rules/field';
import type { MatchState, MatchEvent, PlayerState } from '../src/rules/types';

// ---------------------------------------------------------------- family B

/** TeamShapeRecord (schema `definitions.TeamShapeRecord`). */
export interface TeamShapeRecord {
  record: 'teamShape';
  tick: number;
  minTeammateSeparation: number | null;
  clusterCount: number | null;
  clusterDurationTicks: number | null;
  roleOccupancy: Record<string, number> | null;
  goalSideCoverage: number | null;
  supportLaneCount: number | null;
  movementOwnersPerPlayer: Record<string, number> | null;
  transitionPhase: string | null;
  missing: string[];
}

/**
 * A congregation: connected components of on-field players where neighbours
 * are within CLUSTER_LINK_M metres. Only components of at least
 * CLUSTER_MIN_SIZE players count as clusters (pairs and lone players are
 * normal spacing, not swarming).
 */
export const CLUSTER_LINK_M = 6;
export const CLUSTER_MIN_SIZE = 4;

/** Support-lane geometry: teammates between SUPPORT_MIN_M and SUPPORT_MAX_M. */
export const SUPPORT_MIN_M = 5;
export const SUPPORT_MAX_M = 30;
/** An opponent within this distance of the holder→teammate segment blocks it. */
export const SUPPORT_BLOCK_M = 2.5;

/**
 * Tracks how long the largest congregation has persisted, across samples.
 * The runner owns one instance per fixture run (two runs must produce
 * identical records; the tracker is deterministic and stateless between
 * runs).
 */
export class ClusterTracker {
  private lastSignature = '';
  private durationTicks = 0;
  private lastTick = 0;

  /** Returns the duration in ticks the current largest congregation (>= CLUSTER_MIN_SIZE) has persisted. */
  duration(state: MatchState, tick: number): number {
    const big = clusters(state).filter((g) => g.length >= CLUSTER_MIN_SIZE);
    const largest = big.reduce((a, g) => (g.length > a.length ? g : a), [] as number[]);
    const signature = largest.slice().sort((a, b) => a - b).join(',');
    if (signature !== '' && signature === this.lastSignature) {
      this.durationTicks += Math.max(0, tick - this.lastTick);
    } else {
      this.durationTicks = 0;
    }
    this.lastSignature = signature;
    this.lastTick = tick;
    return this.durationTicks;
  }
}

function onField(state: MatchState): PlayerState[] {
  return state.players.filter((p) => !p.onBench);
}

/** Connected components of on-field players at CLUSTER_LINK_M adjacency. */
export function clusters(state: MatchState): number[][] {
  const ps = onField(state);
  const parent = ps.map((_, i) => i);
  const find = (i: number): number => (parent[i] === i ? i : (parent[i] = find(parent[i])));
  for (let i = 0; i < ps.length; i++) {
    for (let j = i + 1; j < ps.length; j++) {
      const d = Math.hypot(ps[i].x - ps[j].x, ps[i].z - ps[j].z);
      if (d <= CLUSTER_LINK_M) parent[find(i)] = find(j);
    }
  }
  const groups = new Map<number, number[]>();
  for (let i = 0; i < ps.length; i++) {
    const root = find(i);
    const g = groups.get(root) ?? [];
    g.push(ps[i].id);
    groups.set(root, g);
  }
  return [...groups.values()];
}

/** Min pairwise distance between on-field teammates, both teams; null if none. */
export function minTeammateSeparation(state: MatchState): number | null {
  let best: number | null = null;
  for (const team of [0, 1] as const) {
    const mates = onField(state).filter((p) => p.team === team);
    for (let i = 0; i < mates.length; i++) {
      for (let j = i + 1; j < mates.length; j++) {
        const d = Math.hypot(mates[i].x - mates[j].x, mates[i].z - mates[j].z);
        if (best === null || d < best) best = d;
      }
    }
  }
  return best;
}

/**
 * Fraction of the defending team's on-field outfielders between the ball and
 * their own goal (the x axis is goal-to-goal; `state.ends` says who defends which).
 * The defending team is the one not holding the ball (loose: the team whose
 * goal the ball is nearer).
 */
export function goalSideCoverage(state: MatchState): number | null {
  const holder = state.players.find((p) => p.id === state.ball.holderId);
  const defendTeam: 0 | 1 = holder ? (holder.team === 0 ? 1 : 0) : attackerAt(state.ball.x, state.ends) === 0 ? 1 : 0;
  const outfield = onField(state).filter((p) => p.team === defendTeam);
  if (outfield.length === 0) return null;
  // Goal-side: between the ball and the defended goal.
  let goalSide = 0;
  for (const p of outfield) {
    const between = (state.ball.x - p.x) * attackDir(defendTeam, state.ends) >= 0;
    if (between) goalSide++;
  }
  return goalSide / outfield.length;
}

/**
 * Count of the holder's teammates with an unobstructed support lane: between
 * SUPPORT_MIN_M and SUPPORT_MAX_M of the holder and no opponent within
 * SUPPORT_BLOCK_M of the straight holder→teammate segment.
 */
export function supportLaneCount(state: MatchState): number | null {
  const holder = state.players.find((p) => p.id === state.ball.holderId);
  if (!holder) return null;
  const mates = onField(state).filter((p) => p.team === holder.team && p.id !== holder.id);
  const opps = onField(state).filter((p) => p.team !== holder.team);
  let lanes = 0;
  for (const m of mates) {
    const d = Math.hypot(m.x - holder.x, m.z - holder.z);
    if (d < SUPPORT_MIN_M || d > SUPPORT_MAX_M) continue;
    const ux = (m.x - holder.x) / d;
    const uz = (m.z - holder.z) / d;
    let blocked = false;
    for (const o of opps) {
      const t = Math.max(0, Math.min(d, (o.x - holder.x) * ux + (o.z - holder.z) * uz));
      const px = holder.x + ux * t;
      const pz = holder.z + uz * t;
      if (Math.hypot(o.x - px, o.z - pz) <= SUPPORT_BLOCK_M) {
        blocked = true;
        break;
      }
    }
    if (!blocked) lanes++;
  }
  return lanes;
}

/** Role occupancy: the share of on-field players in each role. */
export function roleOccupancy(state: MatchState): Record<string, number> {
  const ps = onField(state);
  const counts: Record<string, number> = {};
  for (const p of ps) counts[p.role] = (counts[p.role] ?? 0) + 1;
  for (const k of Object.keys(counts)) counts[k] = counts[k] / ps.length;
  return counts;
}

/**
 * The tactical transition phase, classified deterministically from the
 * authoritative state: dead (not in play), loose (no holder), transition
 * (the holder was acquired within the last TRANSITION_WINDOW_TICKS ticks)
 * and established otherwise.
 */
export const TRANSITION_WINDOW_TICKS = 30;
export function transitionPhase(state: MatchState, holderSinceTick: number | null, tick: number): string {
  if (state.phase !== 'live') return 'dead';
  if (state.ball.holderId === null || state.ball.holderId === undefined) return 'loose';
  if (holderSinceTick === null || tick - holderSinceTick < TRANSITION_WINDOW_TICKS) return 'transition';
  return 'established';
}

/**
 * Build a TeamShapeRecord. `holderSinceTick` is the tick the current holder
 * acquired the ball (null when unknown or no holder), maintained by the
 * runner from the authoritative event stream.
 */
export function teamShapeAt(
  state: MatchState,
  tick: number,
  tracker: ClusterTracker,
  holderSinceTick: number | null,
): TeamShapeRecord {
  return {
    record: 'teamShape',
    tick,
    minTeammateSeparation: round3(minTeammateSeparation(state)),
    clusterCount: clusters(state).filter((g) => g.length >= CLUSTER_MIN_SIZE).length,
    clusterDurationTicks: tracker.duration(state, tick),
    roleOccupancy: roleOccupancy(state),
    goalSideCoverage: round3(goalSideCoverage(state)),
    supportLaneCount: supportLaneCount(state),
    // #948 owns movement-ownership attribution; not observable here yet.
    movementOwnersPerPlayer: null,
    transitionPhase: transitionPhase(state, holderSinceTick, tick),
    missing: ['movementOwnersPerPlayer'],
  };
}

// ---------------------------------------------------------------- family C/D

/** MotionContactRecord (schema `definitions.MotionContactRecord`). */
export interface MotionContactRecord {
  record: 'motionContact';
  tick: number;
  playerId: number;
  actionPhase: string | null;
  rootDisplacementErrorMetres: number | null;
  footSlipMetres: number | null;
  plantedFootDurationTicks: number | null;
  kneeInversionDeg: number | null;
  jointLimitViolations: number | null;
  groundPenetrationMetres: number | null;
  contactEventTick: number | null;
  contactFrameErrorTicks: number | null;
  socketGapMetres: number | null;
  postContactSeparationMetres: number | null;
  ballSpeedMetresPerSec: number | null;
  spinRevsPerSec: number | null;
  missing: string[];
}

/**
 * Gait classification from the authoritative speed, aligned with the #924
 * gait bands (m/s ceilings at the band edges; run/sprint overlap 5.5–9.5 is
 * classified `run`, the sprint band's unique tail is `sprint`).
 */
export function classifyGait(speed: number): 'idle' | 'walk' | 'run' | 'sprint' {
  if (speed < 1.5) return 'idle';
  if (speed < 4.5) return 'walk';
  if (speed < 9.5) return 'run';
  return 'sprint';
}

/** Event types that carry a physical contact frame (the event-stream join). */
export const CONTACT_EVENT_TYPES = new Set(['tackle', 'mark', 'bump']);

/**
 * Build a MotionContactRecord for one player at one sample tick. Render-side
 * pose evidence (the #758 family) is listed in `missing`; the headless sim
 * never claims it.
 */
export function motionContactAt(
  state: MatchState,
  tick: number,
  player: PlayerState,
  contactTicksForPlayer: number[],
): MotionContactRecord {
  const nearest = nearestContact(contactTicksForPlayer, tick);
  return {
    record: 'motionContact',
    tick,
    playerId: player.id,
    actionPhase: classifyGait(Math.hypot(player.vx, player.vy, player.vz)),
    rootDisplacementErrorMetres: null,
    footSlipMetres: null,
    plantedFootDurationTicks: null,
    kneeInversionDeg: null,
    jointLimitViolations: null,
    groundPenetrationMetres: null,
    contactEventTick: nearest,
    contactFrameErrorTicks: nearest === null ? null : Math.abs(nearest - tick),
    socketGapMetres: null,
    postContactSeparationMetres: null,
    ballSpeedMetresPerSec: round3(Math.hypot(state.ball.vx, state.ball.vy, state.ball.vz)),
    // The sim's `spin` unit is undocumented in the shared model; not claimed.
    spinRevsPerSec: null,
    missing: [
      'rootDisplacementErrorMetres',
      'footSlipMetres',
      'plantedFootDurationTicks',
      'kneeInversionDeg',
      'jointLimitViolations',
      'groundPenetrationMetres',
      'socketGapMetres',
      'postContactSeparationMetres',
      'spinRevsPerSec',
    ],
  };
}

function nearestContact(ticks: number[], tick: number): number | null {
  let best: number | null = null;
  for (const t of ticks) {
    if (Math.abs(t - tick) <= 6 && (best === null || Math.abs(t - tick) < Math.abs(best - tick))) best = t;
  }
  return best;
}

/** The contact ticks per player id, from the authoritative event stream. */
export function contactTicksByPlayer(events: (MatchEvent & { tick: number })[]): Map<number, number[]> {
  const map = new Map<number, number[]>();
  for (const e of events) {
    if (!CONTACT_EVENT_TYPES.has(e.type) || typeof e.playerId !== 'number') continue;
    const list = map.get(e.playerId) ?? [];
    list.push(e.tick);
    map.set(e.playerId, list);
  }
  return map;
}

function round3(v: number | null): number | null {
  return v === null ? null : Math.round(v * 1000) / 1000;
}

/** The record family also re-exported for the runner's typing. */
export type AcceptanceTelemetryRecord = TeamShapeRecord | MotionContactRecord;

// The MatchEvent shape carries the tick the runner attaches; the helpers
// above accept the widened event shape without importing the runner.
export type { MatchEvent };
