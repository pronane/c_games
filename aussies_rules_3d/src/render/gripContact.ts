/**
 * Presentation-only grip, the TypeScript twin of shared/sports_core/grip_contact.h.
 *
 * The held Sherrin used to be drawn on the hand bone, so the palm and fingers
 * sat inside the leather. This seats the ball on the palm using the drawn
 * ball's short radius and clamps finger curl so a joint cannot pass through it.
 * It does not change the simulated ball.
 */

export const GRIP_CONTACT_TOLERANCE_M = 0.004;
export const GRIP_CONTACT_MAX_CURL_SCALE = 1.45;

/** Drawn short radius: ball.glb half-extent 0.44 × ballRender.json scale 0.19. */
export const AUSSIE_BALL_CONTACT_RADIUS = 0.44 * 0.19;
export const AUSSIE_GRIP_CLEARANCE = 0.012;
/** The hand bone sits inside the palm mesh. Keep the leather off that bone. */
export const AUSSIE_PALM_DEPTH = 0.02;

function len3(x: number, y: number, z: number): number {
  return Math.hypot(x, y, z);
}

export function gripContactMinDistance(ball: readonly number[], joints: readonly number[], n: number): number {
  let best = 1e9;
  for (let i = 0; i < n; i++) {
    const d = len3(joints[i * 3] - ball[0], joints[i * 3 + 1] - ball[1], joints[i * 3 + 2] - ball[2]);
    if (d < best) best = d;
  }
  return n > 0 ? best : -1;
}

export function gripContactPlaceBall(
  ball: number[],
  radius: number,
  clearance: number,
  palm: readonly number[],
  normal: readonly number[],
  joints: readonly number[] | null,
  n: number,
  keepSeed: boolean,
): number {
  if (!(radius > 0) || !Number.isFinite(radius)) return -1;
  if (!(clearance >= 0) || !Number.isFinite(clearance)) clearance = 0;
  const minR = radius + clearance;
  if (keepSeed && joints && n > 0) {
    const already = gripContactMinDistance(ball, joints, n);
    if (already >= minR - 1e-4) return already;
  }
  let nx = normal[0] ?? 0;
  let ny = normal[1] ?? 0;
  let nz = normal[2] ?? 1;
  let nlen = len3(nx, ny, nz);
  if (nlen < 1e-5) { nx = 0; ny = 0; nz = 1; nlen = 1; }
  nx /= nlen; ny /= nlen; nz /= nlen;
  let bx = palm[0] + nx * minR;
  let by = palm[1] + ny * minR;
  let bz = palm[2] + nz * minR;
  if (keepSeed && ball.every(Number.isFinite)) {
    const along = (ball[0] - palm[0]) * nx + (ball[1] - palm[1]) * ny + (ball[2] - palm[2]) * nz;
    if (along >= minR - 1e-4) { bx = ball[0]; by = ball[1]; bz = ball[2]; }
  }
  for (let iter = 0; iter < 8; iter++) {
    let best = 1e9;
    let jx = bx, jy = by, jz = bz;
    let have = false;
    for (let i = 0; joints && i < n; i++) {
      const d = len3(joints[i * 3] - bx, joints[i * 3 + 1] - by, joints[i * 3 + 2] - bz);
      if (d < best) { best = d; jx = joints[i * 3]; jy = joints[i * 3 + 1]; jz = joints[i * 3 + 2]; have = true; }
    }
    if (!have || best >= minR - 1e-5) break;
    let dx = bx - jx, dy = by - jy, dz = bz - jz;
    let dlen = len3(dx, dy, dz);
    const push = minR - best + 0.001;
    if (dlen < 1e-5) { dx = nx; dy = ny; dz = nz; dlen = 1; }
    bx += dx / dlen * push;
    by += dy / dlen * push;
    bz += dz / dlen * push;
    dx = bx - palm[0]; dy = by - palm[1]; dz = bz - palm[2];
    dlen = len3(dx, dy, dz);
    if (dlen < minR) {
      if (dlen < 1e-5) { dx = nx; dy = ny; dz = nz; dlen = 1; }
      bx = palm[0] + dx / dlen * minR;
      by = palm[1] + dy / dlen * minR;
      bz = palm[2] + dz / dlen * minR;
    }
  }
  ball[0] = bx; ball[1] = by; ball[2] = bz;
  if (!joints || n <= 0) return minR;
  return gripContactMinDistance(ball, joints, n);
}

export function gripContactClampCurl(
  ball: readonly number[],
  radius: number,
  clearance: number,
  joints: number[],
  nFingers: number,
  maxScale = GRIP_CONTACT_MAX_CURL_SCALE,
): number {
  if (!(radius > 0) || nFingers <= 0) return -1;
  if (!(clearance >= 0) || !Number.isFinite(clearance)) clearance = 0;
  if (!(maxScale >= 1) || !Number.isFinite(maxScale)) maxScale = GRIP_CONTACT_MAX_CURL_SCALE;
  const minR = radius + clearance;
  for (let f = 0; f < nFingers; f++) {
    const j0 = f * 9;
    const len01 = len3(joints[j0 + 3] - joints[j0], joints[j0 + 4] - joints[j0 + 1], joints[j0 + 5] - joints[j0 + 2]);
    const len12 = len3(joints[j0 + 6] - joints[j0 + 3], joints[j0 + 7] - joints[j0 + 4], joints[j0 + 8] - joints[j0 + 5]);
    for (let k = 0; k < 3; k++) {
      const j = j0 + k * 3;
      let dx = joints[j] - ball[0], dy = joints[j + 1] - ball[1], dz = joints[j + 2] - ball[2];
      let d = len3(dx, dy, dz);
      if (d < minR) {
        if (d < 1e-5) { dx = 0; dy = 1; dz = 0; d = 1; }
        joints[j] = ball[0] + dx / d * minR;
        joints[j + 1] = ball[1] + dy / d * minR;
        joints[j + 2] = ball[2] + dz / d * minR;
      }
    }
    const capMid = (from: number, to: number, cap: number) => {
      let dx = joints[to] - joints[from];
      let dy = joints[to + 1] - joints[from + 1];
      let dz = joints[to + 2] - joints[from + 2];
      const d = len3(dx, dy, dz);
      if (!(cap > 1e-5) || d <= cap) return;
      const sx = joints[from] + dx / d * cap;
      const sy = joints[from + 1] + dy / d * cap;
      const sz = joints[from + 2] + dz / d * cap;
      if (len3(sx - ball[0], sy - ball[1], sz - ball[2]) >= minR - 1e-4) {
        joints[to] = sx; joints[to + 1] = sy; joints[to + 2] = sz;
      }
    };
    if (len01 > 1e-5) capMid(j0, j0 + 3, len01 * maxScale);
    if (len12 > 1e-5) capMid(j0 + 3, j0 + 6, len12 * maxScale);
  }
  return gripContactMinDistance(ball, joints, nFingers * 3);
}

export function gripContactSolve(
  ball: number[],
  radius: number,
  clearance: number,
  palm: readonly number[],
  normal: readonly number[],
  joints: number[] | null,
  nFingers: number,
  keepSeed: boolean,
): number {
  if (nFingers > 0 && joints) gripContactClampCurl(ball, radius, clearance, joints, nFingers);
  return gripContactPlaceBall(ball, radius, clearance, palm, normal, joints, nFingers * 3, keepSeed);
}
