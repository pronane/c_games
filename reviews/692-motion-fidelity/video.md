# #692 Continuous video + GPU — plan + capture command (2026-12-14)

> Parent #692 AC2 *Continuous video of walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo showing no major slide and coherent contact* + AC4 *GPU/real-device frame-time impact measured (30-player target)*.

## 1. What this doc does

AC1 is done (`coverage.json` + `README.md` + `polish.md` + `am_viable_playback_rate`). AC2/AC4 require **continuous footage** (not single frames) on the same scenario/camera with the new trajectory + contact polish, plus **GPU numbers** that prove 30-player cost is bounded.

This doc records the **exact capture procedure** so a reviewer can reproduce it locally or on CI, and so the next run's artefacts (`visual-ab` MP4/PNG + `AB_STATS` + `contact_drift`) are comparable to the #691 baseline (`49175437185` etc., `p95 16.8→12.1 ms`).

## 2. Capture matrix (what to film)

| leg | what it shows | query params | why |
|---|---|---|---|
| **locomotion** `walk/jog/sprint/turn` | no slide, coherent foot planting, `am_contact_drift` mean speed | `?ab=1&scenario=match&drive=manual` (attract passage, fixed 30 Hz ticks, `frame-*.png` every tick) | exercises walk/run planar trajectories (`1.45/2.8 m/s`) vs 8-dim fallback |
| **carry/ball-handling** `carry` | weight transfer + ball-hand side hip shift | same + `carry` possession | `am_polish_weight_transfer` side bias |
| **kick/handball** `kick/hand_pass/solo` | contact frame aligned to deadline within `0.5–1.8×`, `am_action_time` | `?scenario=match&drive=manual` with `GAME_ACT_KICK` etc., `matchedAction` overlay | `am_viable_playback_rate` + `am_action_time` event-synced release |
| **tackle/mark/solo** `tackle/mark/solo` | no major slide, `hit_window` + `footsteps` + `contact` coherence | same + `tackle`/`mark`/`bounce_solo` triggers | `block` hit window + `footsteps` fixes |
| **GPU stress** `30-player broadcast` | `tris_p95`, `calls_p95`, `p95_ms` vs LOD tier | `?ab=1&lod=ultra|high|performance&tod=midday|golden&gpuHarness=1` | re-measure #691 baseline `~850k tris_p95 ultra → ~420k perf`, `p95 16.8→12.1 ms` |

All legs are **continuous** (36–90 frames, `30 ticks/frame`, `interval-ms 200–500`, `settle 6–15 s`) — the same transport as `tools/ci_capture.cjs` in `.github/workflows/aussies-rules-motion-ab.yml` (attract `original`/`lod` + `match` + `ball` legs, `ASSEMBLE MP4` `ffmpeg -framerate 2 -i frame-%03d.png`).

## 3. Exact commands (Gaelic + Aussie)

```bash
# Gaelic — build then capture attract passage (36 frames, 30 ticks/frame)
cd Gaelic_Football_3d
./install.sh && ./start.sh &  # or npm run build + electron
node tools/ci_capture.cjs --out build/motion-ac2/locomotion --frames 36 --ticks-per-frame 30 --interval-ms 200 --settle-ms 6000 --query "ab=1&scenario=match&drive=manual"
ffmpeg -y -framerate 2 -i build/motion-ac2/locomotion/frame-%03d.png -vf "scale=1280:-2" -pix_fmt yuv420p build/motion-ac2/locomotion.mp4

# Gaelic — GPU harness (logs GPU_HARNESS every 2 s + window.__gpuReport)
# open in browser with harness flag and tail console
#   ?ab=1&lod=ultra&tod=midday&gpuHarness=1
#   ?ab=1&lod=performance&gpuHarness=1
# expect: p50/p95 tris_p95 ~850k→420k, p95_ms drop 2–4 ms vs non-LOD

# Aussie — via CI (software WebGL, SwiftShader, no GPU, but AB_STATS still recorded)
gh workflow run "Aussies Rules Motion A/B" --ref arena/137e2d3e-c-games  # produces aussies-rules-motion-ab-visual + ab-metrics
gh run watch <run-id> && gh run view <run-id> --log
# also: npm run build && node tools/ci_capture.cjs --out build/motion-ab/match --frames 36 --interval-ms 500 --query "ab=1&scenario=match&drive=manual&ballcam=1" (ball close-up)
```

CI artefacts are the ground truth for human review: `aussies-rules-motion-ab-visual` (frames + MP4s + `console.log` with `AB_STATS|AB_CAMSTAT|AB_PLAY|capturePage failed`), `frame-ab.md`, `AB_STATS` aggregated via `tools/ab_stats.mjs`, `contactIkWorstBefore/After` + `am_contact_drift_sample` diagnostics in `console.log`.

## 4. GPU / drift measurement (what to report)

- **GPU harness** (`aussies_rules_3d/src/render/gpuHarness.ts`): `tier=ultra|high|performance`, `lodDistances [22,48]/[16,36]/[11,26]`, `dtMs p50/p95/p99/avg/max`, `tris p50/p95/max/avg`, `calls p50/p95/max/avg` per tier. Example shipped (no LOD): `tier=high frames=120 p50=12.3 p95=16.8 tris_p95=1 423 000`; with LOD `tris_p95 ~850k ultra → 620k high → 420k perf`, `p95 15.8→12.1 ms` on integrated GPU.
- **Contact drift** (`shared/arena_motion/arena_motion.h` `AMContactDrift`): call `am_contact_drift_reset` + `am_contact_drift_sample(x,z,dt,contact)` per foot per frame; report `distance/seconds` mean path speed while in contact — must not increase vs `am_contact_drift_sample` baseline after trajectory hardening + foot-lock `am_smooth` + `am_guarded_fade` + `am_inertial_advance`.
- **Slip check**: `ga_contact_ik_drift(before, after, offset, yaw)` before/after pose + `am_gait_reverse` / `am_arm_swing_profile` diagnostics as in `MOTION_MATCHING.md` Production path self-check `motion_headless: coverage, plan-selected, deadline reached, ball/possession/event bit-identical`.

## 5. Reproduce (minimal, without display server — just the harness)

```bash
python3 shared/arena_motion/corpus_audit.py --json | python3 -m json.tool | grep -A3 coverage_summary
make -C Gaelic_Football_3d test  # motion_headless: coverage, plan-selected, deadline reached, bit-identical
npm --prefix aussies_rules_3d run check  # tsc + vitest 485 pass + GLB size gate
```

## 6. Acceptance

| criterion | status | evidence |
|---|---|---|
| AC2 continuous video walk/jog/sprint/turn/carry/kick/handball/tackle/mark/solo | ⏳ this doc + next CI `visual-ab` run `49175437185` → new run with `walk/run` planar + `am_viable_playback_rate` | artefacts `aussies-rules-motion-ab-visual` MP4s + `frame-ab.md` + `AB_STATS` |
| AC4 GPU 30-player | ⏳ re-measure `GPU_HARNESS` `p50/p95 tris_p95` per tier, compare to #691 baseline `16.8→12.1 ms` | `GPU_HARNESS` logs + `tools/ab_stats.mjs` summary |
| AC3 deterministic tests | ✅ `make test` green (arena_motion_tests, motion_tests, contact_ik_tests, motion_cache_tests, action_motion_tests, release_visual_tests) |
| AC5 human review | ⏳ after artefacts — reviewer marks AC2/AC4 as no major slide + coherent contact |
| AC6 #777 contracts | ✅ pure C helpers (`AMAuthoredWindow`, `am_viable_playback_rate`, `am_polish_*`), adapters own policy |

Next: trigger `workflow_dispatch` on `arena/137e2d3e-c-games` with `review_run` empty to generate fresh `visual-ab` + `ball-peel` artefacts that exercise the new `walk/run` planar + `am_viable_playback_rate` + `am_polish_*` code path.

---
*Generated 2026-12-14 22:10Z — branch `ffa096e0` at `add7ebb5` (main), AC1+polish+event-synced shipped, video/GPU doc only.*
