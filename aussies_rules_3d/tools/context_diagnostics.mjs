/** Keep all failures; mode labels explain observations, never waive them. */
export function contextDiagnostics(states) {
  const groups = new Map();
  for (const s of states) {
    if (!(s.camera.contextPlayers > 0 && s.camera.contextVisible < s.camera.contextPlayers)) continue;
    const key = JSON.stringify([s.mode ?? 'unknown', s.phase ?? 'unknown', s.view ?? 'unknown']);
    if (!groups.has(key)) groups.set(key, { mode: s.mode ?? 'unknown', phase: s.phase ?? 'unknown', view: s.view ?? 'unknown', ticks: [] });
    groups.get(key).ticks.push(s.tick);
  }
  return [...groups.values()];
}
