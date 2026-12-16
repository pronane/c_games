import { describe, expect, it } from 'vitest';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { readPointBounce, summarisePeel } from '../tools/peel_report.mjs';

/**
 * The peel report exists so a captured deflection can be told apart from a bounce
 * (#694). It reads the capture's own state files, so these tests use state files.
 */
const POINT_BOUNCE = readPointBounce(path.join(__dirname, '..', '..', 'shared', 'sports_core', 'params', 'ball_aussie_oval.txt'));

function leg(states: object[]) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'peel-'));
  states.forEach((state, i) => fs.writeFileSync(path.join(dir, `state-${String(i * 6).padStart(3, '0')}.json`), JSON.stringify(state)));
  return dir;
}

const state = (tick: number, y: number, vy: number, vx: number, tumble: number) => ({
  tick, worldBall: [-6, y, 0], ballVelocity: [vx, vy, 0], tumble, ballProfile: 'oval',
});

describe('peel report', () => {
  it('reads the profile the capture ran with', () => {
    expect(POINT_BOUNCE).toBeCloseTo(0.3, 6);
    expect(() => readPointBounce('/nonexistent')).toThrow();
  });

  it('finds the contact frame and applies the model formula to it', () => {
    const dir = leg([
      state(30, 0.60, -2.0, 5.0, 0.70),
      state(36, 0.30, -1.5, 5.0, 0.78),   // last frame before contact
      state(42, 0.09, 1.2, 5.2, 0.80),    // contact: vy has turned upward
      state(48, 0.30, 0.9, 5.2, 0.82),
    ]);
    const report = summarisePeel(dir, POINT_BOUNCE);
    expect(report.profile).toBe('oval');
    expect(report.contact).toMatchObject({ tick: 42, vyBefore: -1.5, vyAfter: 1.2, tumbleAtContact: 0.78 });
    // phi = point_bounce * sin(2 * tumble), from the last frame before contact.
    expect(report.contact!.peelRadians).toBeCloseTo(0.3 * Math.sin(2 * 0.78), 4);
    expect(report.frames).toBe(4);
    fs.rmSync(dir, { recursive: true, force: true });
  });

  it('says so rather than inventing a contact when the ball never lands', () => {
    const dir = leg([state(30, 1.6, -1.5, 5, 0.78), state(36, 1.4, -1.6, 5, 0.79)]);
    expect(summarisePeel(dir, POINT_BOUNCE).contact).toBeNull();
    fs.rmSync(dir, { recursive: true, force: true });
  });

  it('refuses a directory with nothing in it', () => {
    const dir = leg([]);
    expect(() => summarisePeel(dir, POINT_BOUNCE)).toThrow();
    fs.rmSync(dir, { recursive: true, force: true });
  });
});
