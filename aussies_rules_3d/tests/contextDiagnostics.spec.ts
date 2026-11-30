import { it, expect } from 'vitest';
import { contextDiagnostics } from '../tools/context_diagnostics.mjs';
it('retains context failures by mode/phase/view and exact tick, including celebrations', () => {
  const state = (tick: number, mode: string, visible: number) => ({ tick, mode, phase: 'live', view: 'broadcast', camera: { contextPlayers: 2, contextVisible: visible } });
  const rows = [state(2, 'broadcast', 1), state(4, 'celebration', 0), state(6, 'broadcast', 2), state(8, 'celebration', 0)];
  expect(contextDiagnostics(rows)).toEqual([
    { mode: 'broadcast', phase: 'live', view: 'broadcast', ticks: [2] },
    { mode: 'celebration', phase: 'live', view: 'broadcast', ticks: [4, 8] },
  ]);
});
it('labels legacy mode fields unknown and does not manufacture context failures', () => {
  expect(contextDiagnostics([{ tick: 2, camera: { contextPlayers: 0, contextVisible: 0 } }])).toEqual([]);
  expect(contextDiagnostics([{ tick: 4, camera: { contextPlayers: 1, contextVisible: 0 } }])[0].mode).toBe('unknown');
});
