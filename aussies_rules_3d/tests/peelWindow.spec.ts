import { describe, expect, it } from 'vitest';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { peelWindow } from '../tools/publish_peel.mjs';
import { summarisePeel } from '../tools/peel_report.mjs';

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
  it('takes the frames before and after the contact, asymmetric on purpose', () => {
    const window = peelWindow(frames([10, 12, 14, 16, 18, 20]), 16, 2, 1);
    expect(window.map((f) => f.tick)).toEqual([12, 14, 16, 18]);
    expect(window.map((f) => f.offset)).toEqual([-2, -1, 0, 1]);
  });

  it('clamps at the start rather than inventing frames', () => {
    const window = peelWindow(frames([2, 4, 6, 8]), 4, 3, 1);
    expect(window.map((f) => f.tick)).toEqual([2, 4, 6]);
    // The offsets stay relative to the contact, so slot numbering does not shift.
    expect(window.map((f) => f.offset)).toEqual([-1, 0, 1]);
  });

  it('clamps at the end', () => {
    const window = peelWindow(frames([2, 4, 6, 8]), 8, 3, 3);
    expect(window.map((f) => f.tick)).toEqual([2, 4, 6, 8]);
    expect(window.map((f) => f.offset)).toEqual([-3, -2, -1, 0]);
  });

  it('returns nothing when the contact is not one of the captured frames', () => {
    expect(peelWindow(frames([2, 4, 6]), 5, 2, 1)).toEqual([]);
  });

  it('zero/zero is the contact frame alone, and a negative count is a bug not a window', () => {
    expect(peelWindow(frames([2, 4, 6]), 4, 0, 0).map((f) => f.index)).toEqual(['001']);
    expect(() => peelWindow(frames([2, 4]), 4, -1, 1)).toThrow();
  });

  it('strides, so a fixed annotation budget can buy distance instead of density', () => {
    const ticks = Array.from({ length: 20 }, (_, i) => i * 2);
    const window = peelWindow(frames(ticks), 20, 2, 8, 3);
    // contact at tick 20 (index 10); -2, +1, +4, +7 frames out.
    expect(window.map((f) => f.tick)).toEqual([16, 22, 28, 34]);
    expect(window.map((f) => f.offset)).toEqual([-2, 1, 4, 7]);
  });

  it('rejects a stride of zero rather than publishing one frame four times', () => {
    expect(() => peelWindow(frames([2, 4, 6]), 4, 1, 1, 0)).toThrow();
  });

  it('finds the window in a real capture leg, from its own state files', async () => {
    // Two frames of descent, the contact, and a rebound - the shape the leg publishes.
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
    const report = summarisePeel(dir, 0.3);
    // Falling on ticks 20 and 22, rising from 24: the bounce is between 22 and 24.
    expect(report.contact?.tick).toBe(24);
    expect(peelWindow(report.framesTable, report.contact!.tick, 2, 1).map((f) => f.index))
      .toEqual(['000', '001', '002', '003']);
    fs.rmSync(dir, { recursive: true, force: true });
  });
});
