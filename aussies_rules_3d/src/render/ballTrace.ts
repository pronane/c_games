import * as THREE from 'three';

/**
 * A dotted trail of where the ball has been (#694).
 *
 * The peel is a 12-degree deflection on a ball doing 5 m/s. Four frames can show
 * *which* of them is the bounce, but not what the bounce did: over the 0.3 s the
 * capture window covers, the peel moves the ball about 4 cm, which is under a pixel at
 * preview resolution. A trail turns that into something you can see, because the path
 * is the one thing the deflection changes - a straight line becomes a line with a kink
 * at the floor.
 *
 * Two pieces:
 *
 * - `BallTraceHistory` is the arithmetic: which sampled positions are worth keeping.
 *   No three.js, so it is testable without a renderer.
 * - `BallTrace` is the drawing: one `THREE.Points` whose buffer is reused every frame.
 *
 * Capture-only. Nothing in normal play turns it on: it is a review instrument, like the
 * close-up camera, not a feature of the game's look.
 */
export class BallTraceHistory {
  private readonly data: number[] = [];
  private lastX = Number.NaN;
  private lastY = Number.NaN;
  private lastZ = Number.NaN;
  private count = 0;

  /**
   * @param capacity   dots kept, oldest dropped first
   * @param minSpacing metres between dots - below this a sample is the same dot twice
   */
  constructor(readonly capacity = 120, readonly minSpacing = 0.03) {
    if (!Number.isInteger(capacity) || capacity < 2) throw new Error('capacity must be at least 2');
    if (!(minSpacing >= 0)) throw new Error('minSpacing must be non-negative');
  }

  /** Returns true when the sample became a dot. */
  push(x: number, y: number, z: number): boolean {
    if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z)) return false;
    const moved = Math.hypot(x - this.lastX, y - this.lastY, z - this.lastZ);
    if (this.count > 0 && !(moved >= this.minSpacing)) return false;
    this.lastX = x; this.lastY = y; this.lastZ = z;
    if (this.count === this.capacity) {
      this.data.splice(0, 3);
      this.count--;
    }
    this.data.push(x, y, z);
    this.count++;
    return true;
  }

  get length(): number { return this.count; }

  /** Oldest first, flat xyz. */
  points(): number[] { return this.data.slice(); }

  clear(): void {
    this.data.length = 0;
    this.count = 0;
    this.lastX = Number.NaN; this.lastY = Number.NaN; this.lastZ = Number.NaN;
  }
}

export interface BallTraceOptions {
  color?: number;
  /** Dot diameter in metres; the ball is 0.28 m long, so 0.09 reads as a dot of path. */
  size?: number;
  capacity?: number;
  minSpacing?: number;
}

export class BallTrace {
  readonly points: THREE.Points<THREE.BufferGeometry, THREE.PointsMaterial>;
  private readonly history: BallTraceHistory;
  private readonly positions: Float32Array;

  constructor(scene: THREE.Scene, options: BallTraceOptions = {}) {
    this.history = new BallTraceHistory(options.capacity ?? 120, options.minSpacing ?? 0.03);
    this.positions = new Float32Array(this.history.capacity * 3);
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.BufferAttribute(this.positions, 3));
    geometry.setDrawRange(0, 0);
    const material = new THREE.PointsMaterial({
      // Magenta, because the field already has white lines and the trail has to read as
      // something drawn over the game rather than as marking on the grass. The first
      // capture ran cyan at 5 cm and the dots washed out to specks at preview size.
      color: options.color ?? 0xff2bd1,
      size: options.size ?? 0.09,
      // Lit lighting and tone mapping both flatten a saturated overlay colour; an
      // instrument drawn to be read is not part of the scene being lit.
      toneMapped: false,
      sizeAttenuation: true,
      // Dots behind the ball or the turf stay behind it: a trail drawn through the
      // ground would read as a path on the grass rather than a path through the air.
      depthTest: true,
      depthWrite: false,
      transparent: true,
      opacity: 1,
    });
    this.points = new THREE.Points(geometry, material);
    this.points.frustumCulled = false;
    this.points.renderOrder = 2;
    scene.add(this.points);
  }

  /** Call once per rendered frame with the ball's drawn position. */
  push(position: { x: number; y: number; z: number }): boolean {
    const accepted = this.history.push(position.x, position.y, position.z);
    if (!accepted) return false;
    const pts = this.history.points();
    this.positions.set(pts, 0);
    const attribute = this.points.geometry.getAttribute('position') as THREE.BufferAttribute;
    attribute.needsUpdate = true;
    this.points.geometry.setDrawRange(0, this.history.length);
    this.points.geometry.computeBoundingSphere();
    return true;
  }

  clear(): void {
    this.history.clear();
    this.points.geometry.setDrawRange(0, 0);
  }

  get length(): number { return this.history.length; }

  dispose(): void {
    this.points.removeFromParent();
    this.points.geometry.dispose();
    this.points.material.dispose();
  }
}
