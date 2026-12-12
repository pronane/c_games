/**
 * The ball close-up capture camera (#694).
 *
 * Broadcast framing puts the ball at one or two pixels: at an 85 m camera, a
 * 175 mm ball subtends about 1.7 px of a 720-line frame. That is the honest
 * reason the ball's silhouette and spin cannot be reviewed from the match
 * capture - not that the renderer is wrong, but that the ball is sub-pixel where
 * the camera lives.
 *
 * So the review evidence needs a second, deliberate view: the same simulation,
 * same physics, same mesh, with the camera 2.4 m from the ball and side-on to its
 * travel, where the ball is roughly a tenth of the frame height and an oval
 * tumbling is actually a thing you can look at.
 *
 * This module is pure geometry so the pose can be tested without a renderer: the
 * test places a camera from the pose and projects the ball back, which is the
 * only claim that matters - that the ball is centred and large enough to see.
 */

export interface CloseupBall {
  x: number;
  y: number;
  z: number;
}

export interface CloseupPose {
  /** Camera position, world metres. */
  position: [number, number, number];
  /** The point the camera looks at: the ball's centre. */
  target: [number, number, number];
}

export interface CloseupOptions {
  /** Distance from the ball, metres. */
  distance?: number;
  /** Camera height above the ball's centre, metres. */
  rise?: number;
}

/** 2.4 m away and 0.6 m up: ~100 px of ball in a 720-line frame at 46 deg. */
export const CLOSEUP_DISTANCE = 2.4;
export const CLOSEUP_RISE = 0.6;

/**
 * Where to put the camera to look at `ball` side-on to a ball travelling along
 * `heading` (radians, `atan2(vz, vx)`).
 *
 * Side-on rather than behind: a Sherrin's long axis tumbles in the plane of
 * travel, so a camera on that plane sees the silhouette change from a point to
 * its full 280 mm and back. Behind the ball, the same tumble is foreshortened
 * into almost nothing.
 */
export function ballCloseupPose(ball: CloseupBall, heading: number, options: CloseupOptions = {}): CloseupPose {
  const distance = options.distance ?? CLOSEUP_DISTANCE;
  const rise = options.rise ?? CLOSEUP_RISE;
  // Perpendicular to travel, in the ground plane. +cos/+sin is forward, so this
  // is its left-hand normal; which side does not matter, being deterministic does.
  const nx = -Math.sin(heading);
  const nz = Math.cos(heading);
  return {
    position: [ball.x + nx * distance, Math.max(ball.y, 0.12) + rise, ball.z + nz * distance],
    target: [ball.x, ball.y, ball.z],
  };
}

/**
 * How much of the frame height the ball's long axis spans, 0..1, for a pose and
 * a field of view. Used by the test to keep the close-up from silently becoming
 * another sub-pixel view.
 */
export function ballFrameFraction(pose: CloseupPose, fovDegrees: number, longAxisMetres = 0.28): number {
  const dx = pose.position[0] - pose.target[0];
  const dy = pose.position[1] - pose.target[1];
  const dz = pose.position[2] - pose.target[2];
  const distance = Math.hypot(dx, dy, dz);
  const visibleHeight = 2 * distance * Math.tan((fovDegrees * Math.PI) / 360);
  return longAxisMetres / visibleHeight;
}
