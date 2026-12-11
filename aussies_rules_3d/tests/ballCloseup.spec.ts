import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { ballCloseupPose, ballFrameFraction, CLOSEUP_DISTANCE } from '../src/render/ballCloseup';

/**
 * The close-up leg exists because broadcast framing renders a 175 mm ball at
 * about 1.7 px, which is unreadable evidence. These tests hold the two things
 * that make it worth running: the ball is centred in the frame, and it is big.
 */
describe('ball close-up capture camera (#694)', () => {
  const camera = (pose: ReturnType<typeof ballCloseupPose>) => {
    const cam = new THREE.PerspectiveCamera(46, 16 / 9, 0.05, 1600);
    cam.position.set(...pose.position);
    cam.lookAt(...pose.target);
    cam.updateMatrixWorld(true);
    return cam;
  };

  it('centres the ball in the frame', () => {
    const ball = { x: 12, y: 1.4, z: -30 };
    const pose = ballCloseupPose(ball, 0.7);
    const cam = camera(pose);
    const ndc = new THREE.Vector3(ball.x, ball.y, ball.z).project(cam);
    expect(Math.abs(ndc.x)).toBeLessThan(1e-6);
    expect(Math.abs(ndc.y)).toBeLessThan(1e-6);
    expect(ndc.z).toBeGreaterThan(0);
    expect(ndc.z).toBeLessThan(1);
  });

  it('stands side-on to travel, not behind the ball', () => {
    // Heading along +X: the camera must be off along Z, so the tumble is seen in
    // its own plane rather than foreshortened.
    const ball = { x: 0, y: 1, z: 0 };
    const downfield = camera(ballCloseupPose(ball, 0)).position;
    expect(Math.abs(downfield.x)).toBeLessThan(1e-9);
    expect(Math.abs(downfield.z)).toBeCloseTo(CLOSEUP_DISTANCE, 6);
    // ... and it follows the heading: turn the ball's travel 90 deg, and so does it.
    const crossfield = camera(ballCloseupPose(ball, Math.PI / 2)).position;
    expect(Math.abs(crossfield.x)).toBeCloseTo(CLOSEUP_DISTANCE, 6);
    expect(Math.abs(crossfield.z)).toBeLessThan(1e-9);
  });

  it('makes the ball big enough to judge: at least a tenth of the frame height', () => {
    const pose = ballCloseupPose({ x: 0, y: 0.3, z: 0 }, 1.1);
    expect(ballFrameFraction(pose, 46)).toBeGreaterThan(0.1);
    // Halving the standoff makes it bigger again - by the ratio of the two 3D
    // distances, since the camera is above the ball as well as away from it.
    const closer = ballCloseupPose({ x: 0, y: 0.3, z: 0 }, 1.1, { distance: 1.2 });
    const span = (p: { position: number[]; target: number[] }) =>
      Math.hypot(p.position[0] - p.target[0], p.position[1] - p.target[1], p.position[2] - p.target[2]);
    expect(ballFrameFraction(closer, 46)).toBeCloseTo(
      ballFrameFraction(pose, 46) * (span(pose) / span(closer)), 6,
    );
  });

  it('never puts the camera in the ground, even for a ball at rest', () => {
    const pose = ballCloseupPose({ x: 0, y: 0.15, z: 0 }, 0);
    expect(pose.position[1]).toBeGreaterThan(0.5);
    // A dead ball still has a heading (atan2(0, 0) = 0), and it still frames.
    const ndc = new THREE.Vector3(0, 0.15, 0).project(camera(ballCloseupPose({ x: 0, y: 0.15, z: 0 }, 0)));
    expect(Math.abs(ndc.x)).toBeLessThan(1e-6);
  });
});
