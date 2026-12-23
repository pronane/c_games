/**
 * What a tackle does to the two bodies in it. The tackler gets hold of his man, their pace is
 * shared and dies away, the ball carrier goes to ground and both are out of the play until they
 * are back on their feet.
 */
import type { PlayerState } from '../rules/types';
import { clampInside, isOutOfBounds } from '../rules/field';

/** Seconds from contact until each man is up again. */
export const CARRIER_DOWN_S = 1.8;
export const TACKLER_DOWN_S = 1.4;
/** After that they still ease apart instead of being pushed out of each other at once. */
const EASE_APART_S = 0.6;
/** Metres between them with the arms on, and once the man in front is lying down. */
const GRIP_GAP = 0.5;
const GROUND_GAP = 1.0;
const PACE_DECAY = 3.2;
const TURN_RATE = 9;

interface Tackle {
  tackler: PlayerState; carrier: PlayerState;
  t: number;
  /** Direction from the tackler to the man he has hold of. */
  dirX: number; dirZ: number;
  vx: number; vz: number;
  gap: number;
  carrierYaw: number;
}

/** True when he is driven onto his back: the tackler met him from in front. */
export function fallsBackwards(tackler: PlayerState, carrier: PlayerState): boolean {
  return Math.cos(carrier.facing) * (carrier.x - tackler.x) + Math.sin(carrier.facing) * (carrier.z - tackler.z) < 0;
}

function turnTo(from: number, to: number, step: number): number {
  let d = to - from;
  while (d > Math.PI) d -= 2 * Math.PI;
  while (d < -Math.PI) d += 2 * Math.PI;
  return from + Math.max(-step, Math.min(step, d));
}

export class TackleFalls {
  private tackles: Tackle[] = [];

  start(tackler: PlayerState, carrier: PlayerState): void {
    let dx = carrier.x - tackler.x;
    let dz = carrier.z - tackler.z;
    const gap = Math.hypot(dx, dz);
    if (gap < 0.01) { dx = Math.cos(tackler.facing); dz = Math.sin(tackler.facing); }
    else { dx /= gap; dz /= gap; }
    const yaw = Math.atan2(dz, dx);
    tackler.down = carrier.down = true;
    this.tackles.push({
      tackler, carrier, t: 0, dirX: dx, dirZ: dz, gap,
      vx: carrier.vx * 0.55 + tackler.vx * 0.35, vz: carrier.vz * 0.55 + tackler.vz * 0.35,
      carrierYaw: fallsBackwards(tackler, carrier) ? yaw + Math.PI : yaw,
    });
  }

  /** Forget every tackle, for a restart that puts the players somewhere else. */
  clear(): void {
    for (const k of this.tackles) { k.tackler.down = false; k.carrier.down = false; }
    this.tackles = [];
  }

  /** How far this pair may be pushed apart in one tick, or null when they are not in a tackle. */
  separationCap(a: number, c: number, dt: number): number | null {
    for (const k of this.tackles) {
      if (!(k.tackler.id === a && k.carrier.id === c) && !(k.tackler.id === c && k.carrier.id === a)) continue;
      return k.t < CARRIER_DOWN_S ? 0 : 1.2 * dt;
    }
    return null;
  }

  step(dt: number): void {
    for (const k of this.tackles) {
      k.t += dt;
      if (k.t >= CARRIER_DOWN_S) { k.carrier.down = false; continue; }
      const keep = Math.exp(-PACE_DECAY * dt);
      k.vx = Math.fround(k.vx * keep);
      k.vz = Math.fround(k.vz * keep);
      const c = k.carrier;
      const x = c.x + k.vx * dt;
      const z = c.z + k.vz * dt;
      if (isOutOfBounds(x, z, 0.35)) { k.vx = 0; k.vz = 0; }
      this.place(c, k.vx, k.vz, c.x + k.vx * dt, c.z + k.vz * dt, turnTo(c.facing, k.carrierYaw, TURN_RATE * dt));
      if (k.t >= TACKLER_DOWN_S) { k.tackler.down = false; continue; }
      // Closes to a grip in a tenth of a second or two, then gives ground as his man goes down.
      const want = k.t < 0.35 ? GRIP_GAP : GROUND_GAP;
      k.gap += (want - k.gap) * (1 - Math.exp(-(k.t < 0.35 ? 14 : 5) * dt));
      const p = k.tackler;
      this.place(p, k.vx, k.vz, c.x - k.dirX * k.gap, c.z - k.dirZ * k.gap,
        turnTo(p.facing, Math.atan2(k.dirZ, k.dirX), TURN_RATE * 1.5 * dt));
    }
    this.tackles = this.tackles.filter((k) => k.t < CARRIER_DOWN_S + EASE_APART_S);
  }

  private place(p: PlayerState, vx: number, vz: number, x: number, z: number, facing: number): void {
    const spot = isOutOfBounds(x, z, 0.35) ? clampInside(x, z, 0.5) : { x, z };
    // Single precision, as every other step of a player's movement.
    p.x = Math.fround(spot.x);
    p.z = Math.fround(spot.z);
    p.vx = Math.fround(vx);
    p.vz = Math.fround(vz);
    p.facing = Math.fround(facing);
    p.sprintRamp = 0;
    p.y = 0;
  }
}
