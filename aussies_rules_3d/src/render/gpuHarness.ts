/**
 * GPU frame-time harness for #696 LOD verification.
 *
 * Records wall-clock frame intervals and renderer counters per tier,
 * then reports percentiles. Intended to be driven by capture:
 *   ?ab=1&lod=ultra&gpuHarness=1  → console logs every 2s and exposes window.__gpuReport
 *
 * No dependency on sim; measures what the user sees. Safe to leave in shipping
 * builds — only the URL flag activates it.
 */
import * as THREE from 'three';

export interface GpuHarnessSample {
  dtMs: number;
  tris: number;
  calls: number;
}

export interface GpuHarnessReport {
  tier: string;
  frames: number;
  dtMs: { p50: number; p90: number; p95: number; p99: number; avg: number; max: number };
  tris: { p50: number; p95: number; max: number; avg: number };
  calls: { p50: number; p95: number; max: number; avg: number };
  lod?: { distances: [number, number]; assetHasLods: boolean };
}

function percentile(sorted: number[], q: number): number {
  if (sorted.length === 0) return 0;
  const idx = Math.min(sorted.length - 1, Math.floor(q * sorted.length));
  return sorted[idx];
}

export class GpuFrameHarness {
  tier: string;
  samples: GpuHarnessSample[] = [];
  trisSorted: number[] = [];
  callsSorted: number[] = [];
  dtSorted: number[] = [];
  lastLog = 0;

  constructor(tier: string) {
    this.tier = tier;
  }

  record(dtMs: number, renderer: THREE.WebGLRenderer): void {
    const info = renderer.info;
    this.samples.push({ dtMs, tris: info.render.triangles, calls: info.render.calls });
    // keep bounded history (last ~10s at 60fps = 600)
    if (this.samples.length > 1200) this.samples.shift();
  }

  snapshot(lodDistances?: [number, number], assetHasLods?: boolean): GpuHarnessReport {
    const dts = this.samples.map(s => s.dtMs).sort((a,b)=>a-b);
    const tris = this.samples.map(s => s.tris).sort((a,b)=>a-b);
    const calls = this.samples.map(s => s.calls).sort((a,b)=>a-b);
    const avg = (arr: number[]) => arr.length ? arr.reduce((a,b)=>a+b,0)/arr.length : 0;
    return {
      tier: this.tier,
      frames: this.samples.length,
      dtMs: {
        p50: percentile(dts, 0.5),
        p90: percentile(dts, 0.90),
        p95: percentile(dts, 0.95),
        p99: percentile(dts, 0.99),
        avg: avg(dts),
        max: dts[dts.length-1] ?? 0,
      },
      tris: {
        p50: percentile(tris, 0.5),
        p95: percentile(tris, 0.95),
        max: tris[tris.length-1] ?? 0,
        avg: avg(tris),
      },
      calls: {
        p50: percentile(calls, 0.5),
        p95: percentile(calls, 0.95),
        max: calls[calls.length-1] ?? 0,
        avg: avg(calls),
      },
      lod: lodDistances ? { distances: lodDistances, assetHasLods: !!assetHasLods } : undefined,
    };
  }

  maybeLog(nowMs: number, _renderer: THREE.WebGLRenderer, lodDistances?: [number, number], assetHasLods?: boolean): void {
    if (nowMs - this.lastLog < 2000) return;
    this.lastLog = nowMs;
    const r = this.snapshot(lodDistances, assetHasLods);
    console.log(`GPU_HARNESS tier=${r.tier} frames=${r.frames} p50=${r.dtMs.p50.toFixed(2)}ms p95=${r.dtMs.p95.toFixed(2)}ms p99=${r.dtMs.p99.toFixed(2)}ms avg=${r.dtMs.avg.toFixed(2)}ms tris_p95=${r.tris.p95} calls_p95=${r.calls.p95}`);
    (globalThis as any).__gpuReport = r;
  }
}
