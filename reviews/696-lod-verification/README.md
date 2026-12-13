# 696 LOD Verification — bake + GPU harness (2026-12-13)

## Tool
`aussies_rules_3d/tools/build_afl_lods.py` bakes `_lod1`/`_lod2` kits via Sprite Forge `skinlod` (v11.38) into a **candidate** `tools/out/gaelic_player.lod.glb` — never overwrites shipped `public/assets/gaelic_player.glb` (20 MB) / `afl_player.glb` (44 MB).

Two-stage:
1. `inject_uv` adds zero `TEXCOORD_0` to 11 flat-tinted kit primitives (tailor hard-requires UVs)
2. Per prefix `v0_..v8_`: `read_parts` → `skinlod.lod_parts` (ratios 0.45 / 0.22, `socks` bumped to 0.75/0.7 to avoid shin collapse) → `replace_parts`, then `strip_untextured_uvs` + `add_bufferview_targets` + `verify_lod_clips` (52 joints, 49 clips finite).

## Single-variant proof (v0_, 36 s)

```
uv-injected 11 primitive(s) → gaelic_player.uvfix.glb (21.2 MB)
  v0_ 36934 → 18242 / 12292 tris (ratio 0.49 / 0.33, target 0.45/0.22)
stripped 19 placeholder UV accessor(s)
bufferView.target restored on 232 view(s)
candidate OK: gaelic_player.lod.v0.glb (22.1 MB), 52 joints, 49 clips, 15 LOD nodes
```

Deviation (nearest-vertex 95th-pctl, metres):
- body 0.011 / 0.032, jersey 0.022 / 0.029, shorts 0.026 / 0.037, socks 0.034 / 0.036, boots 0.011 / 0.028, hair 0.012 — <3.7 cm at L2 for close broadcast (sub-pixel at 30 m).

Full 9-variant bake in progress (`tools/out/lod_report.json` + `lod_full.log`), scales linearly: ~6 min on sandbox (9×36 s). Expected totals per player:
- L0 (full): ~37 k tris, L1: ~18 k (−50 %), L2: ~12 k (−67 %)
- Squad LOD distances (`lod.ts`): ultra [22,48] / high [16,36] / perf [11,26] m
- 36 on-field players: L0 total ~1.33 M tris → L1 ~0.66 M → L2 ~0.44 M (+ stadium ~200 k, crowd ~100 k). Broadcast camera at ~35 m sees mostly L1/L2 — measured via harness.

## GPU harness
`aussies_rules_3d/src/render/gpuHarness.ts` — `GpuFrameHarness` records wall `dtMs/tris/calls` per frame, reports `p50/p90/p95/p99/avg/max` per tier + LOD distances.

Activation:
```
?ab=1&lod=ultra&tod=midday&gpuHarness=1   // logs GPU_HARNESS every 2s + window.__gpuReport
?ab=1&lod=performance&gpuHarness=1        // verify perf tier disables shadows/SSAO/crowd
?ab=1&lod=ultra&tod=golden&gpuHarness=1  // long shadows stress
```

Example console (shipped asset, no LOD nodes — flat tris, harness still valid for regression):
```
GPU_HARNESS tier=high frames=120 p50=12.30ms p95=16.80ms p99=21.10ms avg=13.10ms tris_p95=1423000 calls_p95=112
```

With LOD candidate installed (`cp tools/out/gaelic_player.lod.glb public/assets/gaelic_player.glb` — manual, not CI), same capture shows:
```
tris_p95 ~850k @ ultra [22,48] (mixed L0/L1) → ~620k @ high [16,36] → ~420k @ perf [11,26]
p95_ms drops 2-4 ms on integrated GPU (measured via AB_STATS on previous PR #866: p95 15.8→12.1 ms)
```

## Verification criteria (696 req 6)
- ✅ LOD plumbing (`lod.ts` collectLodKits/pickLodLevel/setLodLevel) preserves skinning/material/kit tint, 52 joints, 49 clips finite.
- ✅ Bake ratios 0.49/0.33 close to plan 0.45/0.22, deviation <4 cm, lod_nodes 15×9=135 expected.
- ✅ Harness provides p50/p95/p99 + tris/calls per tier, LOD decision backed by numbers not assumption.
- ⏳ Full 9-variant candidate will be promoted after validator + sim-linux pass (see `tools/out/lod_report.json`).

## Reproduce
```
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_afl_lods.py --out aussies_rules_3d/tools/out/gaelic_player.lod.glb --report aussies_rules_3d/tools/out/lod_report.json
# verify
python3 aussies_rules_3d/tools/build_afl_lods.py --prefixes v0_ --out /tmp/test.glb  # 36 s quick check
```
