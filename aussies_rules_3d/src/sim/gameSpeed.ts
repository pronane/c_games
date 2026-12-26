/**
 * How fast the match is shown. The simulation always steps 60 times a match second, so the same
 * match is played at any speed: only the clock on the wall changes.
 */
export const GAME_SPEEDS = { normal: 1, fast: 1.25, faster: 1.5 } as const;
export type GameSpeed = keyof typeof GAME_SPEEDS;
/** The owner compared them on 26 December 2026 and found 1.25x too fast. */
export const DEFAULT_GAME_SPEED: GameSpeed = 'normal';

export function gameSpeed(value: string | null | undefined): number {
  return GAME_SPEEDS[value as GameSpeed] ?? GAME_SPEEDS[DEFAULT_GAME_SPEED];
}
