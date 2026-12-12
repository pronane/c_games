import { describe, expect, it } from 'vitest';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

/**
 * The outcome reporter exists so a capture leg that dies early is not silent: its
 * recording.json and console log are only in an artifact, and an artifact download
 * is not reachable from every reviewing environment. These tests hold the two
 * claims that matter - a complete leg says so quietly, and an incomplete one names
 * its exit reason.
 */
const script = path.join(__dirname, '..', 'tools', 'capture_outcome.mjs');

function leg(files: Record<string, unknown>) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'capture-'));
  fs.mkdirSync(path.join(dir, 'ball'), { recursive: true });
  const target = path.join(dir, 'ball');
  for (const [name, body] of Object.entries(files)) {
    fs.writeFileSync(path.join(target, name), typeof body === 'string' ? body : JSON.stringify(body, null, 2));
  }
  return target;
}

const run = (dir: string) => execFileSync('node', [script, dir], { encoding: 'utf8' });

describe('capture outcome annotations', () => {
  it('reports a complete leg as a notice with its frame count', () => {
    const dir = leg({ 'recording.json': { complete: true, exitReason: 'complete', expectedFrames: 24, frames: new Array(24).fill({}) } });
    const out = run(dir);
    expect(out).toContain('::notice title=CAPTURE_OUTCOME_ball::');
    expect(out).toContain('"frames":24');
    expect(out).not.toContain('CAPTURE_LOG_ball');
    fs.rmSync(path.dirname(dir), { recursive: true, force: true });
  });

  it('names the exit reason and quotes the console when a leg dies early', () => {
    const dir = leg({
      'recording.json': { complete: false, exitReason: 'capture scenario failed: Scripted match did not become ready', expectedFrames: 24, frames: [{}] },
      'console.log': 'AB_BOOT world\ncapture scenario failed: Scripted match did not become ready',
    });
    const out = run(dir);
    expect(out).toContain('::warning title=CAPTURE_OUTCOME_ball::');
    expect(out).toContain('Scripted match did not become ready');
    expect(out).toContain('"frames":1');
    expect(out).toContain('::warning title=CAPTURE_LOG_ball::');
    fs.rmSync(path.dirname(dir), { recursive: true, force: true });
  });

  it('keeps a runaway log inside the annotation limit', () => {
    const dir = leg({
      'recording.json': { complete: false, exitReason: 'deadline', expectedFrames: 24, frames: [] },
      'console.log': 'x'.repeat(20000),
    });
    const out = run(dir);
    for (const line of out.split('\n').filter(Boolean)) expect(line.length).toBeLessThan(4000);
    fs.rmSync(path.dirname(dir), { recursive: true, force: true });
  });

  it('says a missing leg is missing rather than failing the job', () => {
    expect(run('/nonexistent/leg')).toContain('::warning title=CAPTURE_OUTCOME_leg::capture directory missing');
  });
});
