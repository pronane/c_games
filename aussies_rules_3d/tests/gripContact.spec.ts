import { describe, expect, it } from 'vitest';
import {
  AUSSIE_BALL_CONTACT_RADIUS,
  AUSSIE_GRIP_CLEARANCE,
  AUSSIE_PALM_DEPTH,
  GRIP_CONTACT_TOLERANCE_M,
  gripContactMinDistance,
  gripContactPlaceBall,
  gripContactSolve,
} from '../src/render/gripContact';

/* gaelic_player.glb clip "catch" at 0.70, ball at the old wrist-midpoint hold.
 * Same sample as shared/sports_core/tests/grip_contact_tests.c. */
const catchPalm = [0, -0.015, -0.03];
const catchNormal = [0, 0, 1];
const catchJoints = [
  0.13099, 0.04527, 0.03506, 0.12329, 0.05834, 0.05925,
  0.10836, 0.06577, 0.07897, 0.13730, 0.01766, 0.04166,
  0.13195, 0.02840, 0.07741, 0.11519, 0.03392, 0.10149,
  0.13777, -0.00465, 0.04106, 0.13205, -0.00018, 0.07333,
  0.11945, 0.00192, 0.09741, 0.13128, -0.02717, 0.03739,
  0.12541, -0.03050, 0.05965, 0.11733, -0.03263, 0.07472,
  0.12554, 0.02371, -0.03322, 0.10847, 0.04822, -0.01655,
  0.08591, 0.07456, 0.00390, -0.08334, 0.03774, 0.10072,
  -0.06480, 0.04680, 0.12046, -0.04184, 0.05175, 0.13122,
  -0.08853, 0.01034, 0.10896, -0.06983, 0.01620, 0.14118,
  -0.04485, 0.01769, 0.15745, -0.09103, -0.01183, 0.10829,
  -0.07057, -0.01181, 0.13427, -0.04814, -0.01358, 0.14967,
  -0.08855, -0.03455, 0.10190, -0.07362, -0.03748, 0.11950,
  -0.05927, -0.03944, 0.12882, -0.10877, 0.01914, 0.03620,
  -0.08670, 0.04507, 0.03937, -0.05389, 0.06590, 0.04990,
];

describe('grip contact', () => {
  it('opens catch-clip fingers that start inside the ball', () => {
    const ball = [0, 0, 0];
    const joints = catchJoints.slice();
    const before = gripContactMinDistance(ball, joints, 30) - 0.11;
    expect(before).toBeLessThan(-GRIP_CONTACT_TOLERANCE_M);
    const after = gripContactSolve(ball, 0.11, 0.012, catchPalm, catchNormal, joints, 10, true);
    expect(after).toBeGreaterThanOrEqual(0.11 + 0.012 - GRIP_CONTACT_TOLERANCE_M);
  });

  it('seats a hand-centred ball one radius off the palm', () => {
    const palm = [1, 1.05, 2];
    const ball = palm.slice();
    const clearance = AUSSIE_GRIP_CLEARANCE + AUSSIE_PALM_DEPTH;
    const dist = gripContactPlaceBall(ball, AUSSIE_BALL_CONTACT_RADIUS, clearance, palm, [0, 0, 1], null, 0, false);
    expect(dist).toBeCloseTo(AUSSIE_BALL_CONTACT_RADIUS + clearance, 5);
    expect(ball[2] - palm[2]).toBeGreaterThan(AUSSIE_BALL_CONTACT_RADIUS);
  });
});
