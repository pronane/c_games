/**
 * #1007 slice 2 — unit contracts for the family B/C/D telemetry producers
 * (`tools/acceptance_telemetry.ts`). The records must satisfy
 * `shared/acceptance/schema/telemetry.schema.json`: required fields present,
 * no additional properties, and `missing` naming every field the headless sim
 * cannot observe (missing evidence is never a pass).
 */
import { describe, expect, it } from 'vitest';
import {
  CLUSTER_MIN_SIZE,
  ClusterTracker,
  classifyGait,
  clusters,
  contactTicksByPlayer,
  goalSideCoverage,
  minTeammateSeparation,
  motionContactAt,
  supportLaneCount,
  teamShapeAt,
} from '../tools/acceptance_telemetry';
import type { MatchState, PlayerState } from '../src/rules/types';

function player(id: number, team: 0 | 1, x: number, z: number, role = 'midfielder', speed = 0): PlayerState {
  return {
    id,
    team,
    number: id,
    name: `p${id}`,
    role: role as PlayerState['role'],
    stats: {} as PlayerState['stats'],
    distanceRun: 0,
    stamina: 1,
    sprintRamp: 0,
    tackleCooldown: 0,
    x,
    z,
    y: 0,
    vx: speed,
    vy: 0,
    vz: 0,
    facing: 0,
    onBench: false,
  } as PlayerState;
}

function state(players: PlayerState[], holderId: number | null, ballX = 0, phase = 'live'): MatchState {
  return { ends: 1,
    players,
    ball: { x: ballX, y: 0.3, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, holderId },
    phase,
  } as unknown as MatchState;
}

describe('classifyGait (#924 band edges)', () => {
  it('classifies the band edges', () => {
    expect(classifyGait(0)).toBe('idle');
    expect(classifyGait(1.49)).toBe('idle');
    expect(classifyGait(1.5)).toBe('walk');
    expect(classifyGait(4.49)).toBe('walk');
    expect(classifyGait(4.5)).toBe('run');
    expect(classifyGait(9.49)).toBe('run');
    expect(classifyGait(9.5)).toBe('sprint');
    expect(classifyGait(10.5)).toBe('sprint');
  });
});

describe('family B metrics', () => {
  it('counts congregations of >= CLUSTER_MIN_SIZE and ignores pairs', () => {
    // 4 players in a knot at (0,0), 2 in a pair elsewhere, 2 spread.
    const s = state(
      [
        player(1, 0, 0, 0), player(2, 0, 2, 0), player(3, 1, 0, 2), player(4, 1, 2, 2),
        player(5, 0, 40, 0), player(6, 1, 41, 1),
        player(7, 0, -40, 0), player(8, 1, 40, 40),
      ],
      1,
    );
    const groups = clusters(s);
    expect(groups.some((g) => g.length >= CLUSTER_MIN_SIZE)).toBe(true);
    const big = groups.filter((g) => g.length >= CLUSTER_MIN_SIZE);
    expect(big).toHaveLength(1);
    expect(big[0].sort((a, b) => a - b)).toEqual([1, 2, 3, 4]);
  });

  it('tracks how long the largest congregation persists', () => {
    const tracker = new ClusterTracker();
    const knot = (x: number) =>
      state([player(1, 0, x, 0), player(2, 0, x + 2, 0), player(3, 1, x, 2), player(4, 1, x + 2, 2), player(5, 0, 60, 0), player(6, 0, 62, 0), player(7, 1, -60, 0), player(8, 1, -62, 0)], 1);
    expect(tracker.duration(knot(0), 30)).toBe(0); // first sighting
    expect(tracker.duration(knot(0), 60)).toBe(30); // same knot: +30
    expect(tracker.duration(knot(0), 90)).toBe(60); // same knot: +30
    expect(tracker.duration(knot(50), 120)).toBe(90); // same players, moved: still one congregation
    // Membership change (player 5 joins the knot, player 4 out) resets the clock.
    const reformed = state(
      [player(1, 0, 0, 0), player(2, 0, 2, 0), player(3, 1, 0, 2), player(5, 1, 2, 2),
       player(4, 0, 60, 0), player(6, 0, 62, 0), player(7, 1, -60, 0), player(8, 1, -62, 0)],
      1,
    );
    expect(tracker.duration(reformed, 150)).toBe(0);
  });

  it('computes min teammate separation and goal-side coverage', () => {
    const s = state(
      [player(1, 0, -30, 0), player(2, 0, -32, 0), player(3, 1, 30, 0), player(4, 1, 40, 5)],
      1, // away holds, at x=0
      0,
    );
    expect(minTeammateSeparation(s)).toBeCloseTo(2, 6);
    // Defending team is home (team 0, goal at -x): both home players at -30/-32
    // are between the ball (x=0) and their goal => coverage 1.
    expect(goalSideCoverage(s)).toBeCloseTo(1, 6);
  });

  it('counts unobstructed support lanes only', () => {
    // Holder at origin (team 0). Mate A at (12,0) open, mate B at (12,10)
    // with an opponent sitting on the segment, mate C at (2,0) too close.
    const s = state(
      [
        player(1, 0, 0, 0),
        player(2, 0, 12, 0),
        player(3, 0, 12, 10),
        player(4, 0, 2, 0),
        player(5, 1, 6, 5), // blocks the lane to player 3
      ],
      1,
    );
    expect(supportLaneCount(s)).toBe(1);
    expect(supportLaneCount(state([player(1, 0, 0, 0)], 1))).toBe(0);
    expect(supportLaneCount(state([player(1, 0, 0, 0)], null))).toBeNull();
  });

  it('teamShapeAt carries required fields, honest missing and a phase', () => {
    const s = state([player(1, 0, 0, 0), player(2, 0, 3, 0), player(3, 1, 10, 0), player(4, 1, 13, 0)], 1);
    const rec = teamShapeAt(s, 30, new ClusterTracker(), 24);
    expect(rec.record).toBe('teamShape');
    expect(rec.tick).toBe(30);
    expect(rec.missing).toContain('movementOwnersPerPlayer');
    expect(rec.movementOwnersPerPlayer).toBeNull();
    expect(rec.transitionPhase).toBe('transition'); // acquired at 24, now 30
    expect(rec.roleOccupancy).not.toBeNull();
    // schema: additionalProperties false -> exact key set
    expect(Object.keys(rec).sort()).toEqual(
      [
        'clusterCount', 'clusterDurationTicks', 'goalSideCoverage', 'minTeammateSeparation',
        'missing', 'movementOwnersPerPlayer', 'record', 'roleOccupancy', 'supportLaneCount',
        'tick', 'transitionPhase',
      ].sort(),
    );
    const established = teamShapeAt(s, 300, new ClusterTracker(), 10);
    expect(established.transitionPhase).toBe('established');
    expect(teamShapeAt(state([player(1, 0, 0, 0)], null), 0, new ClusterTracker(), null).transitionPhase).toBe('loose');
    expect(teamShapeAt(state([player(1, 0, 0, 0)], 1, 0, 'ballUp'), 0, new ClusterTracker(), null).transitionPhase).toBe('dead');
  });
});

describe('family C/D records', () => {
  it('joins contact events by (tick, playerId) and lists render-side fields in missing', () => {
    const p = player(7, 0, 10, 0, 'midfielder', 7);
    const s = state([p, player(1, 1, 12, 0)], 7);
    const rec = motionContactAt(s, 60, p, [57, 70, 100]);
    expect(rec.record).toBe('motionContact');
    expect(rec.actionPhase).toBe('run');
    expect(rec.contactEventTick).toBe(57); // nearest within +/-6
    expect(rec.contactFrameErrorTicks).toBe(3);
    expect(rec.ballSpeedMetresPerSec).not.toBeNull();
    for (const field of ['footSlipMetres', 'rootDisplacementErrorMetres', 'spinRevsPerSec', 'socketGapMetres']) {
      expect(rec.missing).toContain(field);
      expect((rec as unknown as Record<string, unknown>)[field]).toBeNull();
    }
    expect(Object.keys(rec).sort()).toEqual(
      [
        'actionPhase', 'ballSpeedMetresPerSec', 'contactEventTick', 'contactFrameErrorTicks',
        'footSlipMetres', 'groundPenetrationMetres', 'jointLimitViolations', 'kneeInversionDeg',
        'missing', 'plantedFootDurationTicks', 'playerId',
        'postContactSeparationMetres', 'record', 'rootDisplacementErrorMetres',
        'socketGapMetres', 'spinRevsPerSec', 'tick',
      ].sort(),
    );
  });

  it('collects contact ticks from the authoritative event stream', () => {
    const map = contactTicksByPlayer([
      { tick: 10, type: 'tackle', playerId: 3 },
      { tick: 20, type: 'goal', playerId: 3 },
      { tick: 30, type: 'mark', playerId: 4 },
    ]);
    expect(map.get(3)).toEqual([10]);
    expect(map.get(4)).toEqual([30]);
    expect(map.get(5)).toBeUndefined();
  });
});
