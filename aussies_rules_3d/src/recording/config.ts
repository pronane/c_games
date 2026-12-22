/**
 * Pure recording configuration validation (#1030). No THREE or DOM imports.
 *
 * Equivalent semantics with the C `--record-match` commands:
 *  - `seconds` and `ticks` are mutually exclusive; default duration is 60 s if neither is given.
 *  - Capture fps must be a positive integer that divides 60 exactly so ticksPerFrame = 60/fps is an integer.
 *  - Dimensions must be positive EVEN integers (libx264 yuv420p chroma subsampling requires 2-pixel alignment).
 *  - Simulation runs at 60 Hz (`simHz: 60`); each captured frame covers `ticksPerFrame = 60/fps` sim ticks.
 *  - Safety ceilings (`maxTicks`, `maxWallSeconds`) are configurable and enforced by the recorder.
 */

import { utf8Encode } from './sha256';

export const AUSSIE_CAMERA_VIEWS = ['broadcast', 'wing', 'behind', 'aerial', 'tactical'] as const;
export type AussieCameraView = (typeof AUSSIE_CAMERA_VIEWS)[number];

export interface AussieRecordConfig {
  seed: number;
  fps: number;
  width: number;
  height: number;
  targetTicks: number;
  cameraView: AussieCameraView;
  maxTicks: number;
  maxWallSeconds: number;
}

export interface AussieRecordConfigInput {
  seed?: unknown;
  fps?: unknown;
  width?: unknown;
  height?: unknown;
  seconds?: unknown;
  ticks?: unknown;
  targetTicks?: unknown;
  cameraView?: unknown;
  maxTicks?: unknown;
  maxWallSeconds?: unknown;
}

export type ConfigResult =
  | { ok: true; config: AussieRecordConfig }
  | { ok: false; errors: string[] };

export const DEFAULT_SEED = 20261030;
export const DEFAULT_MAX_TICKS = 10_800_000;
export const DEFAULT_MAX_WALL_SECONDS = 21600;

function strictInt(v: unknown): number | null {
  if (typeof v === 'number') return Number.isInteger(v) ? v : null;
  if (typeof v !== 'string' || v.trim() === '' || !/^-?\d+$/.test(v)) return null;
  const n = Number(v);
  return Number.isSafeInteger(n) ? n : null;
}

function strictPositiveNum(v: unknown): number | null {
  let n: number;
  if (typeof v === 'number') n = v;
  else if (typeof v === 'string' && /^\d+(\.\d+)?$/.test(v)) n = Number(v);
  else return null;
  return Number.isFinite(n) && n > 0 ? n : null;
}

export function buildRecordConfig(input: AussieRecordConfigInput = {}): ConfigResult {
  const errors: string[] = [];

  const seed = input.seed === undefined ? DEFAULT_SEED : strictInt(input.seed);
  if (seed === null || seed < 0 || seed > 0xffffffff) {
    errors.push(`seed must be an integer in [0, 4294967295] (got ${JSON.stringify(input.seed)})`);
  }

  const fps = input.fps === undefined ? 15 : strictInt(input.fps);
  if (fps === null || fps < 1 || fps > 60 || 60 % fps !== 0) {
    errors.push(`fps must be a positive integer dividing 60 (1,2,3,4,5,6,10,12,15,20,30,60); got ${JSON.stringify(input.fps)}`);
  }

  const width = input.width === undefined ? 1280 : strictInt(input.width);
  const height = input.height === undefined ? 720 : strictInt(input.height);
  if (width === null || width < 64 || width > 7680 || width % 2 !== 0) {
    errors.push(`width must be a positive even integer in [64, 7680] (got ${JSON.stringify(input.width)})`);
  }
  if (height === null || height < 64 || height > 4320 || height % 2 !== 0) {
    errors.push(`height must be a positive even integer in [64, 4320] (got ${JSON.stringify(input.height)})`);
  }

  const hasSeconds = input.seconds !== undefined && input.seconds !== null;
  const hasTicks = (input.ticks !== undefined && input.ticks !== null) ||
                   (input.targetTicks !== undefined && input.targetTicks !== null);
  if (hasSeconds && hasTicks) {
    errors.push('use either seconds (--record-seconds) OR ticks (--record-ticks), not both');
  }
  let targetTicks: number | null = null;
  if (input.targetTicks !== undefined && input.targetTicks !== null) {
    targetTicks = strictInt(input.targetTicks);
    if (targetTicks === null || targetTicks < 1) errors.push('targetTicks must be a positive integer');
  } else if (hasTicks) {
    targetTicks = strictInt(input.ticks);
    if (targetTicks === null || targetTicks < 1) errors.push('ticks (--record-ticks) must be a positive integer');
  } else {
    const secs = hasSeconds ? strictPositiveNum(input.seconds) : 60;
    if (secs === null) errors.push(`seconds (--record-seconds) must be a positive finite number (got ${JSON.stringify(input.seconds)})`);
    else {
      targetTicks = Math.round(secs * 60);
      if (targetTicks < 1) errors.push('seconds duration rounds to 0 sim ticks');
    }
  }

  const maxTicks = input.maxTicks === undefined ? DEFAULT_MAX_TICKS : strictInt(input.maxTicks);
  if (maxTicks === null || maxTicks < 1) errors.push('maxTicks must be a positive integer');
  if (targetTicks !== null && maxTicks !== null && targetTicks > maxTicks) {
    errors.push(`requested ${targetTicks} sim ticks exceeds maxTicks safety ceiling ${maxTicks}`);
  }

  const maxWallSeconds = input.maxWallSeconds === undefined
    ? DEFAULT_MAX_WALL_SECONDS
    : strictPositiveNum(input.maxWallSeconds);
  if (maxWallSeconds === null) errors.push('maxWallSeconds must be > 0');

  const cameraView = input.cameraView === undefined ? 'broadcast' : input.cameraView;
  if (typeof cameraView !== 'string' || !(AUSSIE_CAMERA_VIEWS as readonly string[]).includes(cameraView)) {
    errors.push(`cameraView must be one of ${AUSSIE_CAMERA_VIEWS.join(', ')} (got ${JSON.stringify(input.cameraView)})`);
  }

  if (errors.length > 0 || seed === null || fps === null || width === null || height === null ||
      targetTicks === null || maxTicks === null || maxWallSeconds === null || typeof cameraView !== 'string') {
    return { ok: false, errors };
  }
  return {
    ok: true,
    config: {
      seed, fps, width, height, targetTicks,
      cameraView: cameraView as AussieCameraView,
      maxTicks, maxWallSeconds,
    },
  };
}

/** FNV-1a 32-bit over UTF-8 of a canonical string (used for per-tick field hash). */
export function fnv1a32(text: string): number {
  const bytes = utf8Encode(text);
  let h = 0x811c9dc5 >>> 0;
  for (let i = 0; i < bytes.length; i++) {
    h = Math.imul((h ^ bytes[i]) >>> 0, 0x01000193) >>> 0;
  }
  return h >>> 0;
}
