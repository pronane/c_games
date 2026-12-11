/**
 * Aussie mirror of shared/sports_core fixed-step policy (#822).
 * Constants and the accumulator match sports_contracts.h / sports_sim_frame().
 * The written rules are shared/sports_core/FIXED_STEP.md.
 */
import type { MatchState } from '../rules/types';

export const SPORTS_FIXED_HZ = 60;
export const SPORTS_FIXED_DT = 1 / 60;
export const SPORTS_MAX_CATCHUP_STEPS = 4;
export const SPORTS_CONFORMANCE_TICKS = 60 * SPORTS_FIXED_HZ;

export const SPORTS_SCHED_30 = 0;
export const SPORTS_SCHED_60 = 1;
export const SPORTS_SCHED_120 = 2;
export const SPORTS_SCHED_UNCAPPED = 3;
export const SPORTS_SCHED_JITTER = 4;
export const SPORTS_SCHED_COUNT = 5;

export const SPORTS_SCHEDULE_NAMES = ['30fps', '60fps', '120fps', 'uncapped', 'jitter'] as const;

export interface SportsStepReport {
  steps: number;
  droppedSteps: number;
  droppedSeconds: number;
  paused: boolean;
  accumulator: number;
}

function emptyReport(accumulator: number, paused: boolean): SportsStepReport {
  return { steps: 0, droppedSteps: 0, droppedSeconds: 0, paused, accumulator };
}

/** One render frame. Pause discards `frameDt` and leaves the accumulator unchanged. */
export function sportsSimFrame(accumulator: number, frameDt: number, paused: boolean): SportsStepReport {
  if (!Number.isFinite(accumulator) || accumulator < 0) {
    return emptyReport(Number.isFinite(accumulator) ? accumulator : 0, paused);
  }
  if (paused) return emptyReport(accumulator, true);
  if (!Number.isFinite(frameDt) || frameDt <= 0) return emptyReport(accumulator, false);

  let acc = accumulator + frameDt;
  let steps = 0;
  let dropped = 0;
  while (acc + 1e-6 >= SPORTS_FIXED_DT && steps < SPORTS_MAX_CATCHUP_STEPS) {
    acc -= SPORTS_FIXED_DT;
    if (acc < 0) acc = 0;
    steps++;
  }
  while (acc + 1e-6 >= SPORTS_FIXED_DT) {
    acc -= SPORTS_FIXED_DT;
    if (acc < 0) acc = 0;
    dropped++;
  }
  return {
    steps,
    droppedSteps: dropped,
    droppedSeconds: dropped * SPORTS_FIXED_DT,
    paused: false,
    accumulator: acc,
  };
}

export function sportsSimOverloadLine(report: SportsStepReport): string | null {
  if (report.droppedSteps <= 0) return null;
  return `sports_sim: dropped ${report.droppedSteps} ticks (${report.droppedSeconds.toFixed(3)} s) after ${report.steps} catch-up steps at ${SPORTS_FIXED_HZ} Hz`;
}

function pushTicks(out: number[], tickMultiple: number): void {
  let dt = 0;
  for (let i = 0; i < tickMultiple; i++) dt += SPORTS_FIXED_DT;
  out.push(dt);
}

/** Frame deltas that cover `ticks` sim steps without dropping time. */
export function sportsFrameSchedule(id: number, ticks = SPORTS_CONFORMANCE_TICKS): number[] {
  const out: number[] = [];
  if (id === SPORTS_SCHED_60) {
    for (let i = 0; i < ticks; i++) pushTicks(out, 1);
    return out;
  }
  if (id === SPORTS_SCHED_30) {
    for (let i = 0; i < ticks; i += 2) pushTicks(out, 2);
    return out;
  }
  if (id === SPORTS_SCHED_120) {
    const half = SPORTS_FIXED_DT * 0.5;
    for (let i = 0; i < ticks; i++) out.push(half, half);
    return out;
  }
  if (id === SPORTS_SCHED_UNCAPPED) {
    const pattern = [4, 1, 2, 3, 2, 1, 3];
    const sum = 16;
    for (let cycle = 0; cycle < ticks / sum; cycle++) {
      for (const multiple of pattern) pushTicks(out, multiple);
    }
    return out;
  }
  if (id === SPORTS_SCHED_JITTER) {
    const jitter = [0.001, 0.0005, 0.0015, 0.0008];
    for (let i = 0; i < ticks / 2; i++) {
      const j = jitter[i % jitter.length];
      out.push(SPORTS_FIXED_DT + j, SPORTS_FIXED_DT - j);
    }
    return out;
  }
  return out;
}

/** FNV-1a over the authoritative match snapshot. Event text is included. */
export function hashMatchState(state: MatchState): number {
  const text = JSON.stringify({
    phase: state.phase,
    clock: state.clock,
    scores: state.scores,
    ball: state.ball,
    players: state.players,
    freeKick: state.freeKick,
    restartX: state.restartX,
    restartZ: state.restartZ,
    nominatedRucks: state.nominatedRucks,
    rotations: state.rotations,
    winner: state.winner,
    setShotDeadline: state.setShotDeadline,
    events: state.events,
  });
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) {
    h ^= text.charCodeAt(i);
    h = Math.imul(h, 0x01000193);
  }
  return h >>> 0;
}
