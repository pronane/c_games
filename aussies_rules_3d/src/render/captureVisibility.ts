/** One observation of the explicitly rendered manual-capture frame. No wall-clock sampling. */
export function captureVisibilityLine(ball: readonly number[], player: readonly number[] | null): string {
  const finite = (p: readonly number[]) => p.length === 3 && p.every(Number.isFinite);
  const inside = (p: readonly number[]) => finite(p) && Math.abs(p[2]) <= 1 && Math.abs(p[0]) <= 0.78 && Math.abs(p[1]) <= 0.78;
  const peak = (p: readonly number[]) => finite(p) ? Math.max(Math.abs(p[0]), Math.abs(p[1])).toFixed(4) : '999';
  return `AB_CAMSTAT frames=1 ball_in=${inside(ball) ? '100.0' : '0.0'} ` +
    `player_in=${player ? inside(player) ? '100.0' : '0.0' : 'na'} ` +
    `ball_max_ndc=${peak(ball)} player_max_ndc=${player ? peak(player) : 'na'}`;
}
