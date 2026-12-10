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
  // When velocity is already opposite facing, turn faster to catch up and avoid
  // prolonged backwards slide with a forward-run clip (issue #674).
  const velAngle = speed > 0.5 ? Math.atan2(p.vz, p.vx) : heading;
  const velError = angleDelta(velAngle, p.facing);
  const backwards = Math.abs(velError) > Math.PI / 2;
  const turnLimit = (speed > 3 ? 2.8 : 7) * dt * (backwards ? 2.0 : 1.0);
  p.facing += Math.max(-turnLimit, Math.min(turnLimit, error));
  // Brake before reversing: a forward run cannot accelerate through a 180° pivot.
  const alignment = Math.max(0, Math.cos(angleDelta(heading, p.facing)));
  const targetSpeed = mag > 0.05 ? maxSpeed * Math.min(1, mag) * alignment * alignment : 0;
  const tx = Math.cos(p.facing) * targetSpeed;
  const tz = Math.sin(p.facing) * targetSpeed;
  const dx = tx - p.vx, dz = tz - p.vz;
  const distance = Math.hypot(dx, dz);
  const acceleration = targetSpeed < speed ? (backwards ? 20 : 12) : 7;
  const step = Math.min(1, acceleration * dt / Math.max(distance, 1e-8));
  p.vx += dx * step;
  p.vz += dz * step;
  // Clamp residual backwards drift: if velocity is still >90° off facing at
  // low speed, snap to facing to prevent forward clip on backwards slide.
  const newSpeed = Math.hypot(p.vx, p.vz);
  if (newSpeed > 0.5) {
    const newVelAngle = Math.atan2(p.vz, p.vx);
    const newDelta = Math.abs(angleDelta(newVelAngle, p.facing));
    if (newDelta > Math.PI / 2) {
      const dot = p.vx * Math.cos(p.facing) + p.vz * Math.sin(p.facing);
      if (dot < 0) {
        p.vx *= 0.5;
        p.vz *= 0.5;
      }
    }
  }
}

/** Shipped squad asset (gaelic_player.glb) local forward axis (+Z in glTF). */
export const MODEL_FORWARD = [0, 0, 1] as const;

/**
 * Shipped squad asset forward convention; shared by creation and frame updates.
 * Rotating +Z around +Y by (-facing + Math.PI / 2) yields (+cos(facing), 0, +sin(facing)).
 */
export function playerModelYaw(facing: number): number { return -facing + Math.PI / 2; }
