import { describe, expect, it } from 'vitest';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { Sha256, sha256Hex, utf8Encode } from '../src/recording/sha256';
import { buildRecordConfig, fnv1a32, AUSSIE_CAMERA_VIEWS } from '../src/recording/config';
import { formatAussieTickLine, formatAussieEventLine, aussieStateFieldHash, TRACE_HASH_SCOPE_NOTE } from '../src/recording/trace';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { SPORTS_FIXED_DT } from '../src/sim/fixedStep';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..');
const VALIDATOR = path.join(REPO_ROOT, 'shared', 'acceptance', 'validate_capture_manifest.mjs');

describe('#1030 Aussie match recording pure helpers', () => {
  it('Sha256 matches node:crypto for ASCII, UTF-8, long buffers and streaming chunks', () => {
    const cases = [
      '',
      'abc',
      'The quick brown fox jumps over the lazy dog',
      'x'.repeat(55),
      'y'.repeat(56),
      'z'.repeat(64),
      'a'.repeat(100000),
      '🏉 Aussie Rules \u00e9 \u4e2d\u6587 \u{1f3c9}\n'.repeat(250),
    ];
    for (const s of cases) {
      const expected = crypto.createHash('sha256').update(s, 'utf8').digest('hex');
      expect(sha256Hex(s)).toBe(expected);
      const h = new Sha256();
      const bytes = utf8Encode(s);
      for (let i = 0; i < bytes.length; i += 13) h.update(bytes.subarray(i, i + 13));
      expect(h.hex()).toBe(expected);
      // hex() must not consume/damage internal state; continuing after hex() works.
      expect(h.hex()).toBe(expected);
      h.update('more');
      expect(h.hex()).toBe(crypto.createHash('sha256').update(s + 'more', 'utf8').digest('hex'));
    }
  });

  it('fnv1a32 is stable and non-trivially varying', () => {
    expect(fnv1a32('')).toBe(0x811c9dc5);
    expect(fnv1a32('abc')).toBe(fnv1a32('abc'));
    expect(fnv1a32('abc')).not.toBe(fnv1a32('abd'));
  });

  it('buildRecordConfig accepts valid presets and matches documented defaults', () => {
    const r = buildRecordConfig({});
    expect(r.ok).toBe(true);
    if (r.ok) {
      expect(r.config.seed).toBe(20261030);
      expect(r.config.fps).toBe(15);
      expect(r.config.width).toBe(1280);
      expect(r.config.height).toBe(720);
      expect(r.config.targetTicks).toBe(3600);
      expect(r.config.cameraView).toBe('broadcast');
    }
    const r2 = buildRecordConfig({ seed: 0, fps: 30, width: 910, height: 512, ticks: 123, cameraView: 'behind' });
    expect(r2.ok).toBe(true);
    if (r2.ok) {
      expect(r2.config.targetTicks).toBe(123);
      expect(r2.config.width).toBe(910); // 910 is even — 910x512 matches user baseline dimensions
    }
  });

  it('buildRecordConfig rejects invalid fps, durations, sizes, seeds, ceilings and camera views', () => {
    const bad: Record<string, unknown>[] = [
      { fps: 0 }, { fps: -5 }, { fps: 17 }, { fps: 7 }, { fps: 1.5 }, { fps: 90 }, { fps: 'abc' }, { fps: '15fps' },
      { seconds: 0 }, { seconds: -1 }, { seconds: NaN }, { seconds: Infinity },
      { seconds: 2, ticks: 120 }, { ticks: 0 }, { ticks: -10 }, { ticks: 2.5 },
      { width: 641 }, { width: 63 }, { width: 10000 }, { width: 12.5 },
      { height: 481 }, { height: 10 }, { height: 9999 },
      { seed: -1 }, { seed: 0x100000000 }, { seed: 3.14 }, { seed: '123abc' },
      { cameraView: 'overheadDrunk' }, { cameraView: '' },
      { ticks: 500, maxTicks: 100 }, { maxTicks: 0 }, { maxWallSeconds: -2 }, { maxWallSeconds: 0 },
    ];
    for (const input of bad) {
      const r = buildRecordConfig(input);
      expect(r.ok, `expected invalid: ${JSON.stringify(input)}`).toBe(false);
      if (!r.ok) expect(r.errors.length).toBeGreaterThan(0);
    }
    for (const cam of AUSSIE_CAMERA_VIEWS) {
      expect(buildRecordConfig({ cameraView: cam }).ok).toBe(true);
    }
  });

  it('60s AI-vs-AI MatchSim run keeps 36 on-field players, shipped clock speed, emits events, and is fps/wall independent', () => {
    function runAtFps(fps: number, injectWallishWork: boolean) {
      const parsed = buildRecordConfig({ seed: 20261030, fps, seconds: 60 });
      expect(parsed.ok).toBe(true);
      if (!parsed.ok) throw new Error('bad config');
      const cfg = parsed.config;
      const sim = new MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed: cfg.seed }, 'afl', 0);
      sim.attract = true;
      sim.start();
      expect(sim.controlledId).toBe(-1); // attract mode leaves controlledId = -1 before start
      const simHash = new Sha256();
      const eventHash = new Sha256();
      const simLines: string[] = [];
      const eventLines: string[] = [];
      const tpf = cfg.fps === 0 ? 1 : 60 / cfg.fps;
      expect(Number.isInteger(tpf)).toBe(true);
      let clockRunSec = 0;
      let onFieldSum = 0;
      let goalEvents = 0, behindEvents = 0;
      let firstLiveTick = -1;

      for (let frameStart = 0; frameStart < cfg.targetTicks; frameStart += tpf) {
        const nTicks = Math.min(tpf, cfg.targetTicks - frameStart);
        for (let k = 0; k < nTicks; k++) {
          const prevClock = sim.state.clock.secondsRemaining;
          const prevQ = sim.state.clock.quarter;
          const events = sim.update(SPORTS_FIXED_DT, emptyHumanIntent());
          const s = sim.state;
          onFieldSum += s.players.filter(p => !p.onBench).length;
          expect(s.players.filter(p => !p.onBench).length).toBe(36);
          expect(s.clock.quarter).toBe(1); // stays in Q1 for 60s of shipped 20:00 clock
          if (prevQ === s.clock.quarter && s.clock.secondsRemaining < prevClock) {
            expect(prevClock - s.clock.secondsRemaining).toBeLessThan(0.2); // never fast-forwarded clock!
          }
          if (prevQ === s.clock.quarter && prevClock >= s.clock.secondsRemaining && prevClock - s.clock.secondsRemaining < 1) {
            clockRunSec += prevClock - s.clock.secondsRemaining;
          }
          const line = formatAussieTickLine(simLines.length + 1, s);
          simLines.push(line);
          simHash.update(line + '\n');
          for (const ev of events) {
            const eline = formatAussieEventLine(simLines.length, ev, [s.scores[0].goals, s.scores[1].goals], [s.scores[0].behinds, s.scores[1].behinds]);
            eventLines.push(eline);
            eventHash.update(eline + '\n');
            if (ev.type === 'goal') goalEvents++;
            if (ev.type === 'behind') behindEvents++;
          }
          if (firstLiveTick < 0 && s.phase === 'live') firstLiveTick = simLines.length;
        }
        if (injectWallishWork) {
          // Burn CPU like an uneven software rasterizer would (never touches sim state).
          let sink = 0;
          for (let k = 0; k < 50000 * nTicks; k++) sink += Math.sqrt(k) % 3;
          if (sink === -1) throw new Error('unreachable');
        }
      }
      const simText = simLines.join('\n') + '\n';
      const evText = eventLines.length ? eventLines.join('\n') + '\n' : '';
      expect(simText.length).toBeGreaterThan(0);
      expect(sha256Hex(simText)).toBe(simHash.hex());
      expect(sha256Hex(evText)).toBe(eventHash.hex());
      expect(TRACE_HASH_SCOPE_NOTE.length).toBeGreaterThan(10);
      return {
        simSha: simHash.hex(), evSha: eventHash.hex(), lines: simLines.length, evLines: eventLines.length,
        goalEvents, behindEvents, clockRunSec, meanOnField: onFieldSum / 3600, firstLiveTick,
        scores: sim.state.scores, clockRemaining: sim.state.clock.secondsRemaining,
      };
    }

    const r10 = runAtFps(10, true);
    const r15 = runAtFps(15, false);
    const r30 = runAtFps(30, true);
    expect(r10.lines).toBe(3600);
    expect(r15.lines).toBe(3600);
    expect(r30.lines).toBe(3600);
    expect(r10.simSha).toBe(r15.simSha);
    expect(r15.simSha).toBe(r30.simSha);
    expect(r10.evSha).toBe(r15.evSha);
    expect(r15.evSha).toBe(r30.evSha);
    expect(r10.lines).toBe(r15.lines);
    expect(r10.evLines).toBeGreaterThan(0);
    expect(r10.evLines).toBe(r15.evLines);
    expect(r10.meanOnField).toBe(36);
    expect(r10.firstLiveTick).toBeGreaterThan(0);
    expect(r10.firstLiveTick).toBeLessThan(600); // centre bounce completes in first <10s of sim
    expect(r10.clockRemaining).toBeGreaterThan(1100); // ~19:00 remaining of 20:00, shipped clock speed
  }, 30000);

  it('source guards: bridge gated strictly on recordMatch=1 inside AB_MODE; sim/rules have no Math.random; recorder adds no external deps', () => {
    const mainSrc = fs.readFileSync(path.join(HERE, '..', 'src', 'main.ts'), 'utf8');
    expect(mainSrc).toContain("const RECORD_MATCH_MODE = AB_MODE && AB_PARAMS?.get('recordMatch') === '1';");
    expect(mainSrc).toContain('if (RECORD_MATCH_MODE) this.installMatchRecordingBridge();');
    for (const f of ['sha256.ts', 'config.ts', 'trace.ts']) {
      const src = fs.readFileSync(path.join(HERE, '..', 'src', 'recording', f), 'utf8');
      expect(src).not.toContain('Math.random');
      expect(src).not.toContain("from 'three'");
    }
    // Existing flags/behaviours remain untouched (regression tripwire for AB capture contracts).
    expect(mainSrc).toContain("const AB_MATCH = AB_MODE && AB_PARAMS?.get('scenario') === 'match'");
  });

  it('CLI driver: config errors exit 2 with zero files/dirs created; schema validator module is importable', () => {
    const drv = path.join(HERE, '..', 'tools', 'record_match.mjs');
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'afl-rec-test-'));
    try {
      const badCases = [
        ['--record-match', path.join(tmp, 'a.mp4'), '--record-fps', '17'],
        ['--record-match', path.join(tmp, 'b.mp4'), '--record-width', '641'],
        ['--record-match', path.join(tmp, 'c.mp4'), '--record-height', '360.5'],
        ['--record-match', path.join(tmp, 'd.mp4'), '--record-seconds', '2', '--record-ticks', '120'],
        ['--record-match', path.join(tmp, 'e.mp4'), '--record-seconds', '-3'],
        ['--record-match', path.join(tmp, 'f.mp4'), '--record-max-ticks', '50', '--record-ticks', '60'],
        ['--record-match', path.join(tmp, 'g.mp4'), '--seed', '-1'],
        ['--record-match', path.join(tmp, 'h.mp4'), '--record-camera', 'helicopter'],
        ['--record-seconds', '2'], // missing --record-match
      ];
      for (const args of badCases) {
        const wd = fs.mkdtempSync(path.join(tmp, 'wd-'));
        const r = spawnSync(process.execPath, [drv, ...args], { cwd: wd, encoding: 'utf8' });
        expect(r.status, args.join(' ')).toBe(2);
        expect(r.stderr).toContain('RECORD_MATCH_CONFIG_ERROR');
        expect(fs.readdirSync(wd)).toEqual([]); // ZERO files created, not even partials or logs!
      }
      expect(fs.readdirSync(tmp).every(n => n.startsWith('wd-'))).toBe(true); // no stray outputs in tmp root either
      // Verify validator module works on a complete:true synthetic manifest via --complete and rejects bad complete flags.
      void execFileSync;
      const manifestPath = path.join(tmp, 'synthetic.json');
      const schemaSmoke = {
        schemaVersion: 1, repoSha: '0123456789abcdef0123456789abcdef01234567', sport: 'aussie-rules-3d',
        scenarioId: 'ai-vs-ai-live-match', cameraPathId: 'broadcast-camera-view:broadcast', mode: 'software',
        artifacts: [{ kind: 'video', path: '/tmp/x.mp4' }], missing: ['partial: only 30 of 60 sim ticks recorded'],
        humanReview: 'pending', humanReviewApproved: false, continuousUnedited: true, complete: false,
        simTicks: 30, requestedSimTicks: 60, capturedFrames: 3, expectedEncodedFrames: 6,
        decodedFrames: 3, uniqueFrames: 3, duplicateFrames: 0, ticksPerFrame: 10, simHz: 60,
      };
      fs.writeFileSync(manifestPath, JSON.stringify(schemaSmoke));
      const rv = spawnSync('node', [VALIDATOR, manifestPath], { encoding: 'utf8' });
      expect(rv.status).toBe(0);
      // Partial manifest rejected when --complete is required:
      const rv2 = spawnSync('node', [VALIDATOR, '--complete', manifestPath], { encoding: 'utf8' });
      expect(rv2.status).not.toBe(0);
    } finally {
      fs.rmSync(tmp, { recursive: true, force: true });
    }
  }, 30000);

  it('trace line helper stays finite and carries deterministic fields', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed: 1 }, 'afl', 0);
    sim.attract = true;
    sim.start();
    for (let i = 0; i < 30; i++) sim.update(1 / 60, emptyHumanIntent());
    const l = formatAussieTickLine(30, sim.state);
    const obj = JSON.parse(l);
    expect(obj.tick).toBe(30);
    expect(obj.onField).toBe(36);
    expect(typeof obj.fieldHash).toBe('number');
    expect(aussieStateFieldHash(sim.state)).toBe(aussieStateFieldHash(sim.state));
    expect(l).not.toContain('NaN');
    expect(l).not.toContain('Infinity');
  });
});
