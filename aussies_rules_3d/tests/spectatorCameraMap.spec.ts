import { describe, it, expect } from 'vitest';
import { PerspectiveCamera, Vector3 } from 'three';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS, FIELD, type MatchState } from '../src/rules/types';
import { attackGoalX } from '../src/rules/field';
import { BroadcastCamera } from '../src/render/camera';
import { contestContext } from '../src/render/contestContext';
import {
  chooseSpectatorContext, createSpectatorCamState, nextSpectatorPref, spectatorAnchor,
  stepSpectatorCamera, FRAMED_CONTEST_RADIUS, FRAMED_DROP_DISTANCE, SPECTATOR_LANE,
} from '../src/render/spectatorCamera';
import {
  createSpectatorCardState, createSpectatorLineState, ovalMapPoint, spectatorPhaseLabel,
  stepSpectatorCard, stepSpectatorLine,
} from '../src/render/spectatorContext';

function freshState(): MatchState {
  const sim = new MatchSim({ ...AFL_SETTINGS, seed: 0x5eed5eed, quarterSeconds: 300, difficulty: 'afl' }, 'afl', 0);
  sim.attract = true;
  sim.start();
  return sim.state;
}

function liveBall(state: MatchState, x: number, z: number): void {
  state.phase = 'live';
  state.ball.x = x; state.ball.z = z; state.ball.y = 1;
  state.ball.vx = 0; state.ball.vz = 0; state.ball.vy = 0;
  state.ball.mode = 'loose'; state.ball.holderId = null;
}

describe('spectator context selection (#1032/#1033)', () => {
  it('maps phases to goal-restart and live play to broadcast-follow', () => {
    const s = freshState();
    liveBall(s, 0, 0);
    expect(chooseSpectatorContext(s)).toBe('broadcast-follow');
    for (const ph of ['centreBallUp', 'ballUp', 'throwIn', 'kickIn', 'scoreCelebration'] as const) {
      s.phase = ph;
      expect(chooseSpectatorContext(s)).toBe('goal-restart');
    }
  });

  it('routes long flight to tactical-wide and goalmouth scrambles to close-contest', () => {
    const s = freshState();
    liveBall(s, 0, 10);
    s.ball.y = 9; s.ball.vx = 6;
    expect(chooseSpectatorContext(s)).toBe('tactical-wide');
    liveBall(s, 0, 10);
    s.ball.vx = 24;
    expect(chooseSpectatorContext(s)).toBe('tactical-wide');
    liveBall(s, FIELD.goalLineX - 9, 5);
    expect(chooseSpectatorContext(s)).toBe('close-contest');
    liveBall(s, 7 - FIELD.goalLineX, -8);
    expect(chooseSpectatorContext(s)).toBe('close-contest');
  });

  it('routes a tight contest cluster to close-contest', () => {
    const s = freshState();
    liveBall(s, 10, 10);
    const onField = s.players.filter((p) => !p.onBench);
    for (let i = 0; i < 3; i++) { onField[i].x = 12 + i; onField[i].z = 11 + i; }
    expect(chooseSpectatorContext(s)).toBe('close-contest');
  });

  it('freeKick inside the 50 is goal-restart; outside stays broadcast-follow', () => {
    const s = freshState();
    s.phase = 'freeKick';
    s.freeKick = {
      team: 0, takerId: 0, x: 40, z: 0, reason: 'mark', fiftyMetres: false,
      markX: 40, markZ: 0, shotClock: 8, isMark: true, isSetShot: true,
    };
    liveBall(s, 40, 0);
    s.phase = 'freeKick';
    expect(chooseSpectatorContext(s)).toBe('goal-restart');
    liveBall(s, -60, 0);
    s.phase = 'freeKick';
    expect(chooseSpectatorContext(s)).toBe('broadcast-follow');
  });

  it('manual prefs cycle auto -> broadcast -> tactical -> close action', () => {
    expect(nextSpectatorPref('auto')).toBe('broadcast');
    expect(nextSpectatorPref('broadcast')).toBe('tactical');
    expect(nextSpectatorPref('tactical')).toBe('close action');
    expect(nextSpectatorPref('close action')).toBe('auto');
    const s = freshState();
    liveBall(s, 0, 0);
    const camA = createSpectatorCamState();
    stepSpectatorCamera(camA, s, 1 / 60, 'tactical');
    expect(camA.context).toBe('tactical-wide');
    const camB = createSpectatorCamState();
    stepSpectatorCamera(camB, s, 1 / 60, 'close action');
    expect(camB.context).toBe('close-contest');
    const camC = createSpectatorCamState();
    stepSpectatorCamera(camC, s, 1 / 60, 'broadcast');
    expect(camC.context).toBe('broadcast-follow');
  });
});

describe('spectator camera safe lane, framing and continuity', () => {
  for (const dt of [1 / 60, 1 / 15]) {
    it(`keeps the ball framed and the contest in shot over a 20s real track at dt=${dt}`, () => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed: 0x5eed5eed, quarterSeconds: 300, difficulty: 'afl' }, 'afl', 0);
      sim.attract = true;
      sim.start();
      const camera = new PerspectiveCamera(38, 16 / 9, 0.5, 1600);
      const rig = new BroadcastCamera(camera);
      const stepsPerFrame = Math.round(dt / (1 / 60));
      let prevPos = new Vector3();
      let prevDir = new Vector3(0, -1, 0);
      let havePrev = false;
      let prevBall: { x: number; z: number } | null = null;
      let contestSeen = 0;
      let contestTotal = 0;
      const frames = Math.round(20 / dt);
      for (let f = 0; f < frames; f++) {
        for (let k = 0; k < stepsPerFrame; k++) sim.update(1 / 60, emptyHumanIntent());
        const st = sim.state;
        rig.updateSpectator(dt, st, 'auto');
        const pos = camera.position;
        // Safe lane: open air over the near lower tier (7 m high at z = 90),
        // in front of the upper tier (z >= 105) and under the roof (y >= 32).
        expect(pos.z).toBeGreaterThanOrEqual(SPECTATOR_LANE.zMin);
        expect(pos.z).toBeLessThanOrEqual(SPECTATOR_LANE.zMax);
        expect(pos.y).toBeGreaterThanOrEqual(16);
        expect(pos.y).toBeLessThan(32);
        expect(Math.abs(pos.x)).toBeLessThanOrEqual(68);
        // Sightline segment stays clear of dugout canopies (|z| in [76,81], y<4) and stands (|z|>95).
        const aim = rig['renderedAim'] as Vector3;
        for (let u = 0; u <= 1.0001; u += 0.02) {
          const z = pos.z + (aim.z - pos.z) * u;
          const y = pos.y + (aim.y - pos.y) * u;
          if (Math.abs(z) >= 76 && Math.abs(z) <= 81) expect(y).toBeGreaterThanOrEqual(4);
          expect(Math.abs(z)).toBeLessThan(95);
        }
        // The ball stays inside the NDC safe box on every frame. The contest joins the picture as
        // the ball nears it, so it is counted, and must be in shot nearly all the time.
        const b = st.ball;
        const anchor = spectatorAnchor(st);
        const ballNdc = new Vector3(b.x, Math.max(b.y, 0.15), b.z).project(camera);
        expect(Number.isFinite(ballNdc.x)).toBe(true);
        expect(Math.abs(ballNdc.x)).toBeLessThanOrEqual(0.8);
        expect(Math.abs(ballNdc.y)).toBeLessThanOrEqual(0.8);
        if (Math.hypot(b.x - anchor.x, b.z - anchor.z) <= FRAMED_DROP_DISTANCE) {
          for (const p of contestContext(st).players) {
            if (Math.hypot(p.x - anchor.x, p.z - anchor.z) > FRAMED_CONTEST_RADIUS) continue;
            const ndc = new Vector3(p.x, 1, p.z).project(camera);
            contestSeen += Math.abs(ndc.x) <= 1 && Math.abs(ndc.y) <= 1 ? 1 : 0;
            contestTotal++;
          }
        }
        // Bounded motion: no hard cuts while the ball is in play.
        const restarted = !!prevBall && Math.hypot(b.x - prevBall.x, b.z - prevBall.z) > 20;
        prevBall = { x: b.x, z: b.z };
        if (havePrev && !restarted) {
          const speed = pos.distanceTo(prevPos) / dt;
          expect(speed).toBeLessThan(60);
          const dir = new Vector3().subVectors(aim, pos).normalize();
          const ang = (prevDir.angleTo(dir) * 180) / Math.PI / dt;
          expect(ang).toBeLessThan(180);
        }
        prevPos = pos.clone();
        prevDir = new Vector3().subVectors(aim, pos).normalize();
        havePrev = true;
      }
      expect(contestTotal).toBeGreaterThan(50);
      expect(contestSeen / contestTotal).toBeGreaterThan(0.98);
      expect(rig.diagnostics.playerExcluded).toBe(false);
      expect(rig.diagnostics.emergencyCorrections).toBe(0);
    }, 60000);
  }

  it('keeps players readable: median at least 44 px tall in a 540-line frame', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 20261030, difficulty: 'afl' }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const cam = createSpectatorCamState();
    const heights: number[] = [];
    for (let tick = 0; tick < 3600; tick++) {
      sim.update(1 / 60, emptyHumanIntent());
      if (tick % 4) continue;
      stepSpectatorCamera(cam, sim.state, 4 / 60);
      const a = spectatorAnchor(sim.state);
      const range = Math.hypot(cam.pos.x - a.x, cam.pos.y - 1, cam.pos.z - a.z);
      const upright = Math.hypot(cam.pos.x - a.x, cam.pos.z - a.z) / range;
      heights.push((1.9 * upright * 540) / (2 * range * Math.tan((cam.fov * Math.PI) / 360)));
    }
    heights.sort((x, y) => x - y);
    // The owner's reference footage has players at about 8 to 12% of the picture.
    expect(heights[Math.floor(heights.length / 2)]).toBeGreaterThan(44);
  });

  it('holds the lens steady in open play and cuts when the ball is taken back to the middle', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 20261030, difficulty: 'afl' }, 'afl', 0);
    sim.attract = true;
    sim.start();
    const cam = createSpectatorCamState();
    const rates: number[] = [];
    for (let tick = 0; tick < 3600; tick++) {
      sim.update(1 / 60, emptyHumanIntent());
      const before = cam.fov;
      stepSpectatorCamera(cam, sim.state, 1 / 60);
      if (tick) rates.push(Math.abs(Math.log(cam.fov / before)) * 60);
    }
    rates.sort((x, y) => x - y);
    // Share of the picture's width gained or lost per second. The old lens was near 0.17 all the time.
    expect(rates[Math.floor(rates.length / 2)]).toBeLessThan(0.06);

    liveBall(sim.state, 60, 0);
    for (let i = 0; i < 120; i++) stepSpectatorCamera(cam, sim.state, 1 / 60);
    const settled = cam.fov;
    liveBall(sim.state, 0, 0);
    stepSpectatorCamera(cam, sim.state, 1 / 60);
    expect(Math.abs(cam.aim.x)).toBeLessThan(8);
    expect(cam.fov).toBeLessThan(settled * 1.5);
  });

  it('planner never mutates match state and sim is tick-identical with/without it', () => {
    const make = () => {
      const sim = new MatchSim({ ...AFL_SETTINGS, seed: 1234, quarterSeconds: 300, difficulty: 'afl' }, 'afl', 0);
      sim.attract = true;
      sim.start();
      return sim;
    };
    const a = make();
    const b = make();
    const cam = createSpectatorCamState();
    for (let tick = 0; tick < 1200; tick++) {
      a.update(1 / 60, emptyHumanIntent());
      const before = JSON.stringify(a.state.ball);
      stepSpectatorCamera(cam, a.state, 1 / 60, 'auto');
      expect(JSON.stringify(a.state.ball)).toBe(before);
      b.update(1 / 60, emptyHumanIntent());
      if (tick % 60 === 59) {
        expect(a.state.ball.x).toBe(b.state.ball.x);
        expect(a.state.ball.z).toBe(b.state.ball.z);
        expect(a.state.scores[0]).toEqual(b.state.scores[0]);
        expect(a.state.scores[1]).toEqual(b.state.scores[1]);
        expect(a.state.phase).toBe(b.state.phase);
      }
    }
  });
});

describe('oval tactical map transform (#1033)', () => {
  it('maps corners/centre/boundaries exactly, camera-independent', () => {
    const W = 220, H = 170, M = 10;
    expect(ovalMapPoint(0, 0, W, H, M)).toEqual({ px: W / 2, py: H / 2 });
    const right = ovalMapPoint(FIELD.boundaryA, 0, W, H, M);
    expect(right.px).toBeCloseTo(W - M, 6);
    expect(right.py).toBeCloseTo(H / 2, 6);
    const left = ovalMapPoint(-FIELD.boundaryA, 0, W, H, M);
    expect(left.px).toBeCloseTo(M, 6);
    const bottom = ovalMapPoint(0, FIELD.boundaryB, W, H, M);
    expect(bottom.py).toBeCloseTo(H - M, 6);
    const top = ovalMapPoint(0, -FIELD.boundaryB, W, H, M);
    expect(top.py).toBeCloseTo(M, 6);
    // Goal lines land inside the box at the commensurate fraction.
    const gl = ovalMapPoint(FIELD.goalLineX, 0, W, H, M);
    expect(gl.px).toBe(W / 2 + (FIELD.goalLineX / FIELD.boundaryA) * (W / 2 - M));
  });

  it('36 on-field players, attack ends, carrier anchor', () => {
    const s = freshState();
    expect(s.players.filter((p) => !p.onBench).length).toBe(36);
    expect(attackGoalX(0, 1)).toBe(FIELD.goalLineX);
    expect(attackGoalX(1, 1)).toBe(-FIELD.goalLineX);
    const carrier = s.players.find((p) => !p.onBench)!;
    carrier.x = 12; carrier.z = -7;
    s.ball.mode = 'held';
    s.ball.holderId = carrier.id;
    const a = spectatorAnchor(s);
    expect(a.x).toBe(carrier.x);
    expect(a.z).toBe(carrier.z);
  });
});

describe('deduped spectator context line (#1032)', () => {
  it('routine tackle/stat events produce no text; goal shows once with decay', () => {
    const s = freshState();
    liveBall(s, 0, 0);
    const ls = createSpectatorLineState('North Harbour', 'Ironbark City');
    for (let i = 0; i < 120; i++) {
      expect(stepSpectatorLine(ls, s, [{ type: 'tackle' }, { type: 'stat' }], 1 / 60)).toBe('');
    }
    expect(stepSpectatorLine(ls, s, [{ type: 'goal', team: 0 }], 1 / 60)).toBe('Goal — NORTH');
    // Still shown inside its window, gone after ~2.5 s of ticks.
    expect(stepSpectatorLine(ls, s, [], 1 / 60)).toBe('Goal — NORTH');
    for (let i = 0; i < 200; i++) stepSpectatorLine(ls, s, [], 1 / 60);
    expect(stepSpectatorLine(ls, s, [], 1 / 60)).toBe('');
  });

  it('phase labels win over events and use AFL terms only', () => {
    const s = freshState();
    const ls = createSpectatorLineState('North Harbour', 'Ironbark City');
    s.phase = 'centreBallUp';
    expect(stepSpectatorLine(ls, s, [{ type: 'goal', team: 1 }], 1 / 60)).toBe('Centre ball-up');
    s.phase = 'throwIn';
    expect(spectatorPhaseLabel(s)).toBe('Boundary throw-in');
    s.phase = 'kickIn';
    expect(spectatorPhaseLabel(s)).toBe('Kick-in');
    s.phase = 'ballUp';
    expect(spectatorPhaseLabel(s)).toBe('Ball-up');
    s.phase = 'freeKick';
    expect(spectatorPhaseLabel(s)).toBe('Free kick');
    s.phase = 'quarterBreak';
    expect(spectatorPhaseLabel(s)).toBe('Quarter break');
    s.phase = 'quarterEnd';
    expect(spectatorPhaseLabel(s)).toBe('Quarter time');
    s.phase = 'matchEnd';
    expect(spectatorPhaseLabel(s)).toBe('Full-time');
    // Mark from a drained event during live play; phase freeKick never says Mark.
    liveBall(s, 0, 0);
    expect(stepSpectatorLine(ls, s, [{ type: 'mark', team: 1 }], 1 / 60)).toBe('Mark');
    s.phase = 'freeKick';
    expect(stepSpectatorLine(ls, s, [], 1 / 60)).toBe('Free kick');
    // Behind line names the scoring team.
    liveBall(s, 0, 0);
    const ls2 = createSpectatorLineState('North Harbour', 'Ironbark City');
    expect(stepSpectatorLine(ls2, s, [{ type: 'behind', team: 1 }], 1 / 60)).toBe('Behind — IRONBARK');
  });
});

describe('spectator lower-third score card (#695)', () => {
  function fakeState(g0: number, b0: number, g1: number, b1: number): MatchState {
    return { scores: [{ goals: g0, behinds: b0 }, { goals: g1, behinds: b1 }] } as unknown as MatchState;
  }

  it('goal event raises a card with team name and score subtitle', () => {
    const cs = createSpectatorCardState('North Harbour', 'Ironbark City');
    const view = stepSpectatorCard(cs, fakeState(1, 2, 0, 1), [{ type: 'goal', team: 0 }], 1 / 60);
    expect(view).toEqual({ badge: 'GOAL', title: 'North Harbour', subtitle: '1.2 (8)', accent: '#7fd0ff' });
  });

  it('behind event raises BEHIND card for team 1; routine events do not', () => {
    const cs = createSpectatorCardState('North Harbour', 'Ironbark City');
    expect(stepSpectatorCard(cs, fakeState(0, 0, 0, 1), [{ type: 'tackle', team: 1 }], 1 / 60)).toBeNull();
    const view = stepSpectatorCard(cs, fakeState(0, 0, 0, 1), [{ type: 'behind', team: 1 }], 1 / 60);
    expect(view?.badge).toBe('BEHIND');
    expect(view?.title).toBe('Ironbark City');
    expect(view?.subtitle).toBe('0.1 (1)');
    expect(view?.accent).toBe('#ffb3b3');
  });

  it('card expires after its ttl and a new score replaces it', () => {
    const cs = createSpectatorCardState('North Harbour', 'Ironbark City');
    stepSpectatorCard(cs, fakeState(1, 0, 0, 0), [{ type: 'goal', team: 0 }], 1 / 60);
    expect(stepSpectatorCard(cs, fakeState(1, 0, 0, 0), [], 3.0)).not.toBeNull();
    expect(stepSpectatorCard(cs, fakeState(1, 0, 0, 0), [], 1.5)).toBeNull();
    const view = stepSpectatorCard(cs, fakeState(1, 0, 2, 0), [{ type: 'goal', team: 1 }], 1 / 60);
    expect(view?.title).toBe('Ironbark City');
    expect(view?.subtitle).toBe('2.0 (12)');
  });
});
