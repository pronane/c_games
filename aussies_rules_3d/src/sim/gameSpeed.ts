/**
 * How fast the match is shown. The simulation always steps 60 times a match second, so the same
 * match is played at any speed: only the clock on the wall changes.
 */
export const GAME_SPEEDS = { normal: 1, fast: 1.25, faster: 1.5 } as const;
export type GameSpeed = keyof typeof GAME_SPEEDS;
/** Real pace looks slow from a camera this high and far away. */
export const DEFAULT_GAME_SPEED: GameSpeed = 'fast';

export function gameSpeed(value: string | null | undefined): number {
  return GAME_SPEEDS[value as GameSpeed] ?? GAME_SPEEDS[DEFAULT_GAME_SPEED];
}
