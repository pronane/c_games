/** Controller units: metres, seconds, radians. Presentation consumes this heading. */
export function angleDelta(to: number, from: number): number {
  return Math.atan2(Math.sin(to - from), Math.cos(to - from));
}
export function stepLocomotion(
  p: { vx: number; vz: number; facing: number }, mx: number, mz: number,
  maxSpeed: number, dt: number
): void {
  const mag = Math.hypot(mx, mz);
  const speed = Math.hypot(p.vx, p.vz);
  const heading = mag > 0.05 ? Math.atan2(mz, mx) : p.facing;
  const error = angleDelta(heading, p.facing);
  let turnLimit = (speed > 3 ? 2.8 : 7) * dt;
  // At a run the body does not swing far off the way it is still travelling: the feet have to catch up first.
  const drift = speed > 3 ? angleDelta(p.facing, Math.atan2(p.vz, p.vx)) : 0;
  if (drift * error > 0 && Math.abs(drift) > MAX_DRIFT) turnLimit *= 0.5;
  p.facing += Math.max(-turnLimit, Math.min(turnLimit, error));
  // Brake before reversing: a forward run cannot accelerate through a 180° pivot.
  const alignment = Math.max(0, Math.cos(angleDelta(heading, p.facing)));
  const targetSpeed = mag > 0.05 ? maxSpeed * Math.min(1, mag) * alignment * alignment : 0;
  const tx = Math.cos(p.facing) * targetSpeed;
  const tz = Math.sin(p.facing) * targetSpeed;
  const dx = tx - p.vx, dz = tz - p.vz;
  const distance = Math.hypot(dx, dz);
  const acceleration = targetSpeed < speed ? 12 : 7;
  const step = Math.min(1, acceleration * dt / Math.max(distance, 1e-8));
  p.vx += dx * step;
  p.vz += dz * step;
}

/** Radians between where a running man faces and where he is going before his turn waits for his feet. */
const MAX_DRIFT = 0.8;

/** Shipped squad asset (gaelic_player.glb) local forward axis (+Z in glTF). */
export const MODEL_FORWARD = [0, 0, 1] as const;

/**
 * Shipped squad asset forward convention; shared by creation and frame updates.
 * Rotating +Z around +Y by (-facing + Math.PI / 2) yields (+cos(facing), 0, +sin(facing)).
 */
export function playerModelYaw(facing: number): number { return -facing + Math.PI / 2; }
