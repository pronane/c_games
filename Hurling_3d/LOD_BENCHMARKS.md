# Hurling 3D render-tier / LOD benchmark

`--bench` warms the renderer for 60 frames, then reports measured frame/update/skin/world/GPU-swap timing plus the average visible **player-model** count and drawn player-model triangle count per frame, grouped by the LOD actually selected by distance. Stadium, pitch, shadow, official, and sliotar geometry are not included in the per-LOD triangle totals. The existing `shared/gaa/tests/gaa_tests.c` checks the configured distance thresholds for Laptop and Broadcast; runtime measurements are environment-specific evidence, not universal pass/fail thresholds.

From `Hurling_3d/`, build the frontend with raylib and run matched tests with the same fixture, seed/configuration, and hardware:

```sh
./hurling_3d --bench 900 --tier laptop --weather day
./hurling_3d --bench 900 --tier broadcast --weather day
```

Each command prints one `BENCH` key/value line, including tier, weather, quality, skin mode, resolution, home/away team IDs, model availability, RNG end state, average frame timings, and `lod0/1/2_players_per_frame` plus `lod0/1/2_tris_per_frame`. Save the complete stdout alongside the build revision, OS, GPU/driver, display resolution, and power mode. Run at least three iterations per tier and retain each raw line; compare medians rather than selecting the fastest run. Do not compare results across different machines as though they were a single baseline.

## Review interpretation

- A zero LOD bucket means no visible player models landed in that bucket during the measured camera path; it is not evidence that the LOD is missing.
- `lod*_tris_per_frame` counts triangles submitted for visible player-model meshes at that LOD, after this renderer's mesh skips. It excludes stadium and non-player objects and is not the total scene triangle count.
- Frame time and `gpu_swap_ms` include backend/display behavior. Record the driver and whether the run is throttled; never present these timings as GPU-only timings.
- Keep the LOD result and visual verdict separate. A human must inspect representative near/mid/far players, kits, hair/eyes, motion/contact readability, and the crowd/pitch/ball across both tiers. This document does not set or certify an AAA acceptance threshold.

No measured hardware results are committed by this change. The current environment has no display server/graphics device, so only instrumentation, compile checks, and configured LOD unit tests can run here.
