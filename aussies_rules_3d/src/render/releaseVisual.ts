/**
 * Presentation-only ball contact release/catch bridge (#675 / #692).
 *
 * Mirrors `Gaelic_Football_3d/src/release_visual.c` (`GAReleaseVisual`):
 * when the authoritative simulation transitions between held possession and
 * loose flight (kick off the boot, handball off the fist, mark into the
 * chest, or ground scoop into the hand), this helper preserves the rendered
 * contact position on the transition frame and decays the visual delta onto
 * the authoritative ball trajectory over `durationS` (<= 0.14s) without ever
 * mutating `MatchSim` physics state.
 */

export interface Vec3Like {
  x: number;
  y: number;
  z: number;
}

export const RELEASE_VISUAL_DEFAULT_DURATION_S = 0.13;
export const RELEASE_VISUAL_MAX_DISTANCE_M = 1.8;

export class ReleaseVisual {
  private active = false;
  private elapsed = 0;
  private duration = RELEASE_VISUAL_DEFAULT_DURATION_S;
  private offsetX = 0;
  private offsetY = 0;
  private offsetZ = 0;

  get isActive(): boolean {
    return this.active;
  }

  reset(): void {
    this.active = false;
    this.elapsed = 0;
    this.offsetX = 0;
    this.offsetY = 0;
    this.offsetZ = 0;
  }

  start(
    contactWorldPos: Vec3Like,
    simPos: Vec3Like,
    durationS = RELEASE_VISUAL_DEFAULT_DURATION_S,
    maxDistanceM = RELEASE_VISUAL_MAX_DISTANCE_M,
  ): void {
    if (
      !Number.isFinite(contactWorldPos.x) || !Number.isFinite(contactWorldPos.y) || !Number.isFinite(contactWorldPos.z) ||
      !Number.isFinite(simPos.x) || !Number.isFinite(simPos.y) || !Number.isFinite(simPos.z) ||
      !Number.isFinite(durationS) || durationS <= 0 ||
      !Number.isFinite(maxDistanceM) || maxDistanceM <= 0
    ) {
      this.reset();
      return;
    }
    let dx = contactWorldPos.x - simPos.x;
    let dy = contactWorldPos.y - simPos.y;
    let dz = contactWorldPos.z - simPos.z;
    const dist = Math.hypot(dx, dy, dz);
    if (dist < 1e-4) {
      this.reset();
      return;
    }
    if (dist > maxDistanceM) {
      const s = maxDistanceM / dist;
      dx *= s;
      dy *= s;
      dz *= s;
    }
    this.offsetX = dx;
    this.offsetY = dy;
    this.offsetZ = dz;
    this.duration = durationS;
    this.elapsed = 0;
    this.active = true;
  }

  step(dt: number, simPos: Vec3Like): Vec3Like {
    if (!this.active) return { x: simPos.x, y: simPos.y, z: simPos.z };
    this.elapsed += Math.max(0, dt);
    if (this.elapsed >= this.duration) {
      this.reset();
      return { x: simPos.x, y: simPos.y, z: simPos.z };
    }
    const u = this.elapsed / this.duration;
    const rem = (1 - u) * (1 - u) * (1 - u);
    return {
      x: simPos.x + this.offsetX * rem,
      y: simPos.y + this.offsetY * rem,
      z: simPos.z + this.offsetZ * rem,
    };
  }
}
