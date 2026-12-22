/**
 * Canonical per-SIM-TICK trace formatting for Aussie Rules 3D (#1030).
 *
 * Every recorded line is emitted once per 60 Hz `sim.update()` call, NEVER once per
 * captured frame. Consequently SHA-256 of the joined `.trace.jsonl` bytes and
 * `.events.jsonl` bytes are invariant to `--record-fps`, `ticksPerFrame`, and wall
 * rendering speed.
 *
 * Imports only erased TypeScript types (zero runtime THREE/DOM imports).
 */
import type { MatchEvent, MatchState } from '../rules/types';
import { fnv1a32 } from './config';

export const TRACE_HASH_SCOPE_NOTE =
  'simTraceSha256 = sha256 of UTF-8 (.trace.jsonl lines + "\\n", 1 line per 60Hz sim tick after sim.update). ' +
  'Each line records tick, simTime (tick/60 s), quarter, clockRemainingMs, phase, goals[2], behinds[2], ' +
  'ball position in mm (ballMmm), ballMode, holder playerId (-1 if none), onField player count, and fieldHash ' +
  '(FNV-1a-32 over all state.players sorted by id: id,onBench,x,z,y,vx,vz,facing in milli-units plus ball position/velocity). ' +
  'eventTraceSha256 = sha256 of UTF-8 (.events.jsonl lines + "\\n") folding the MatchEvent[] array RETURNED by ' +
  'MatchSim.update() on each tick (never state.events directly, since update() drains the engine queue).';

function mm(v: number): number {
  return Math.round(v * 1000);
}

/** FNV-1a 32-bit canonical digest of full squad/ball/clock-relevant positions for one sim tick. */
export function aussieStateFieldHash(state: MatchState): number {
  const players = state.players
    .slice()
    .sort((a, b) => a.id - b.id)
    .map(p => `${p.id}:${p.onBench ? 1 : 0}:${mm(p.x)},${mm(p.z)},${mm(p.y)}:${mm(p.vx)},${mm(p.vz)},${Math.round(p.facing * 1e6)}`)
    .join('|');
  const b = state.ball;
  const summary = `b:${mm(b.x)},${mm(b.y)},${mm(b.z)},${mm(b.vx)},${mm(b.vy)},${mm(b.vz)}:${b.mode}:${b.holderId ?? -1}`;
  return fnv1a32(`${summary}#${players}`);
}

/** One JSON line (without trailing newline) for sim tick `tick` (1-based). */
export function formatAussieTickLine(tick: number, state: MatchState): string {
  const c = state.clock;
  const b = state.ball;
  let onField = 0;
  for (const p of state.players) if (!p.onBench) onField++;
  return (
    `{"tick":${tick},"simTime":${(tick / 60).toFixed(6)},"quarter":${c.quarter},` +
    `"clockRemainingMs":${mm(c.secondsRemaining)},"phase":${JSON.stringify(state.phase)},` +
    `"goals":[${state.scores[0].goals},${state.scores[1].goals}],` +
    `"behinds":[${state.scores[0].behinds},${state.scores[1].behinds}],` +
    `"ballMmm":[${mm(b.x)},${mm(b.y)},${mm(b.z)}],"ballMode":${JSON.stringify(b.mode)},` +
    `"holder":${b.holderId ?? -1},"onField":${onField},"fieldHash":${aussieStateFieldHash(state)}}`
  );
}

/** One JSON line (without trailing newline) for a MatchEvent returned by `sim.update()` on `tick`. */
export function formatAussieEventLine(
  tick: number,
  event: MatchEvent,
  goals: readonly [number, number],
  behinds: readonly [number, number]
): string {
  const pos =
    typeof event.x === 'number' && typeof event.z === 'number'
      ? `[${mm(event.x)},${mm(event.z)}]`
      : 'null';
  return (
    `{"tick":${tick},"simTime":${(tick / 60).toFixed(6)},"event":${JSON.stringify(event.type)},` +
    `"team":${typeof event.team === 'number' ? event.team : -1},` +
    `"playerId":${typeof event.playerId === 'number' ? event.playerId : -1},` +
    `"points":${typeof event.points === 'number' ? event.points : 0},` +
    `"posMmm":${pos},"goals":[${goals[0]},${goals[1]}],"behinds":[${behinds[0]},${behinds[1]}]}`
  );
}
