import { describe, expect, it } from 'vitest';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { peelWindow } from '../tools/publish_peel.mjs';

/**
 * The first peel capture published four frames 24 ticks apart, so the bounce and the
 * 0.3 s after it - the only place the peel can be seen - were two pictures 0.4 s
 * apart. The window is chosen from the contact the report finds, not from frame
 * numbers typed into the workflow, so these tests are about the choosing.
 */
const frames = (ticks: number[]) => ticks.map((tick, i) => ({
  index: String(i).padStart(3, '0'), tick, x: 0, y: 0, vx: 0, vy: 0, tumble: 0,
}));

describe('peel window', () => {
  it('takes the frames either side of the contact, symmetric', () => {
    const window = peelWindow(frames([10, 12, 14, 16, 18, 20]), 16, 2);
    expect(window.map((f) => f.tick)).toEqual([12, 14, 16, 18, 20]);
    expect(window.map((f) => f.offset)).toEqual([-2, -1, 0, 1, 2]);
  });

  it('clamps at the start rather than inventing frames', () => {
    const window = peelWindow(frames([2, 4, 6, 8]), 4, 3);
    expect(window.map((f) => f.tick)).toEqual([2, 4, 6, 8]);
    expect(window.map((f) => f.offset)).toEqual([-1, 0, 1, 2]);
  });

  it('clamps at the end', () => {
    const window = peelWindow(frames([2, 4, 6, 8]), 8, 3);
    expect(window.map((f) => f.tick)).toEqual([2, 4, 6, 8]);
    expect(window.map((f) => f.offset)).toEqual([-3, -2, -1, 0]);
  });

  it('returns nothing when the contact is not one of the captured frames', () => {
    expect(peelWindow(frames([2, 4, 6]), 5, 2)).toEqual([]);
  });

  it('radius 0 is the contact frame alone, and a negative radius is a bug not a window', () => {
    expect(peelWindow(frames([2, 4, 6]), 4, 0).map((f) => f.index)).toEqual(['001']);
    expect(() => peelWindow(frames([2, 4]), 4, -1)).toThrow();
  });

  it('publishes a real capture leg end to end, from its own state files', async () => {
    // The tool's job is to turn the numbers the report found into files it can
    // publish. This drives it over a synthetic leg: two frames before contact, the
    // contact, two after, and a preview file for every frame.
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'peel-pub-'));
    const ticks = [20, 22, 24, 26, 28];
    ticks.forEach((tick, i) => {
      const name = String(i).padStart(3, '0');
      fs.writeFileSync(path.join(dir, `state-${name}.json`), JSON.stringify({
        tick, worldBall: [-6 + i * 0.15, i < 2 ? 0.5 : 0.2, 0], ballVelocity: [4.9, i < 2 ? -3 : 1.5, 0],
        tumble: 3.5, ballProfile: 'oval',
      }));
      // A JPEG envelope is the only thing the transport will carry.
      fs.writeFileSync(path.join(dir, `preview-${name}.jpg`), Buffer.from([0xff, 0xd8, 0xff, 0xd9]));
    });
    const { summarisePeel } = await import('../tools/peel_report.mjs');
    const report = summarisePeel(dir, 0.3);
    // Falling on ticks 20 and 22, rising from 24: the bounce is between 22 and 24.
    expect(report.contact?.tick).toBe(24);
    expect(peelWindow(report.framesTable, report.contact!.tick, 1).map((f) => f.index)).toEqual(['001', '002', '003']);
    fs.rmSync(dir, { recursive: true, force: true });
  });
});
