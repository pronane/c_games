import { emptyHumanIntent, type HumanIntent } from './match';
/** Fixed tick input trace, shared by CI browser capture and simulation tests. */
export function captureIntent(tick: number): HumanIntent {
  const h = emptyHumanIntent();
  const phase = Math.floor(tick / 180) % 6;
  // Straight run, right-angle cut, reversal, stop/dispose, and selection changes.
  const directions = [[1, 0], [0, 1], [-1, 0], [0, 0], [0, -1], [1, 0]];
  [h.moveX, h.moveZ] = directions[phase];
  h.sprint = phase < 3;
  h.kickHeld = phase === 3 && tick % 180 < 30;
  h.kickReleased = phase === 3 && tick % 180 === 30;
  h.handball = tick % 600 === 420;
  h.switchPlayer = tick % 600 === 0;
  h.tackle = tick % 240 === 120;
  return h;
}

/** Isolated acceptance fixtures, never enabled in normal play. */
export const PRESSURE_FIXTURES = ['pressure-kick', 'pressure-handball', 'pressure-tackle', 'pressure-escape'] as const;
export type PressureFixture = typeof PRESSURE_FIXTURES[number];
export function isPressureFixture(value: string): value is PressureFixture {
  return PRESSURE_FIXTURES.includes(value as PressureFixture);
}
export function setupPressureFixture(sim: import('./match').MatchSim, name: PressureFixture): void {
  sim.state.phase = 'live';
  sim.state.freeKick = null;
  const human = sim.state.players.find(p => p.id === sim.controlledId)!;
  const opponent = sim.state.players.find(p => p.team !== human.team && !p.onBench)!;
  const receiver = sim.state.players.find(p => p.team === human.team && p.id !== human.id && !p.onBench)!;
  // Keep the full roster but move uninvolved players away from the fixture.
  for (const p of sim.state.players) {
    p.x = (p.team === human.team ? -50 : 50); p.z = 30 + (p.id % 8) * 2;
    p.vx = 0; p.vz = 0; p.tackleCooldown = 0;
  }
  Object.assign(human, { x: 0, z: 0, facing: 0 });
  Object.assign(receiver, { x: 18, z: 6, facing: 0 });
  Object.assign(opponent, { x: name === 'pressure-tackle' ? 1.8 : 5, z: 0, facing: Math.PI });
  sim.engine.giveBallTo(name === 'pressure-tackle' ? opponent.id : human.id);
}
export function pressureIntent(name: PressureFixture, tick: number): HumanIntent {
  const h = emptyHumanIntent();
  if (name === 'pressure-tackle') h.tackle = tick === 0;
  else if (name === 'pressure-escape') { h.moveZ = -1; h.sprint = true; }
  else {
    h.kickHeld = name === 'pressure-kick' && tick < 12;
    h.kickReleased = name === 'pressure-kick' && tick === 12;
    h.handball = name === 'pressure-handball' && tick === 12;
  }
  return h;
}
