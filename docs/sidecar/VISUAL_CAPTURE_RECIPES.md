# Sidecar Visual Capture Recipes (#923 AC7)

Human review stays separate from automated conformance. These recipes produce
repeatable software-render captures (not real-device acceptance) for each
sport's core actions driven by the sidecar's presentation metadata.

> All captures run without Meshy credentials or GPU — they use the
> redistributable `tests/fixtures/sidecar_conformance/*.motion.json` or a
> local GLB + sidecar, and write PNG frames via headless tools already in CI
> (`motion_headless`, `capture_harness`, `export_sync_trace.mjs`).

## Common setup

```bash
# from repo root, no creds
python3 tests/test_sidecar_conformance.py      # validates fixtures
python3 tests/test_sidecar_determinism.py     # proves no sim drift
# build headless capture (C)
make -C Gaelic_Football_3d capture_harness_tests
```

Each recipe: **seed → trigger action → capture contact frame → diff presentation
only**. Scoring, possession and ball trajectory are authoritative and must not
change — see `tests/test_sidecar_determinism.py`.

## Gaelic Football — kick / solo / mark

### kick (foot, clip `kick_run` contact_frame 20)

```bash
# Gaelic: Gaelic_Football_3d/assets/models/gaelic_player.motion.json
./Gaelic_Football_3d/build/motion_headless --model Gaelic_Football_3d/assets/models/gaelic_player.glb \
  --sidecar Gaelic_Football_3d/assets/models/gaelic_player.motion.json \
  --action kick --seed 42 --frames 60 --out build/visual/gaelic-kick/
# Conformance fixture equivalent:
./Gaelic_Football_3d/build/motion_headless --sidecar tests/fixtures/sidecar_conformance/gaelic_minimal.motion.json \
  --action kick --seed 42 --frames 60 --out build/visual/gaelic-kick-fixture/
# Inspect: frame 20 ±1 must show foot_r at peak speed (sidecar contact_bone foot_r)
```

Expected: foot contacts in `clips.kick_run.foot_contacts` align with `foot_l`/`foot_r`
plant phases; `handpass` uses `hand_r` height peak. Compare `build/visual/gaelic-kick/`
before/after sidecar swap — sim events JSON must be byte-identical
(`FULL_MATCH_ACCEPTANCE.md`).

### solo (clip `solo`, contact none — presentation-only bounce)

```bash
./Gaelic_Football_3d/build/motion_headless --sidecar tests/fixtures/sidecar_conformance/gaelic_minimal.motion.json \
  --action solo --seed 7 --frames 30 --out build/visual/gaelic-solo/
```

Expected: no `contact_frame` (contact `none`), ball offset uses `ball.clearance_m`
0.012 presentation only — `game.ball` physics unchanged.

### mark / catch (clip `catch`)

```bash
./Gaelic_Football_3d/build/motion_headless --sidecar tests/fixtures/sidecar_conformance/gaelic_minimal.motion.json \
  --action catch --seed 13 --frames 40 --out build/visual/gaelic-mark/
```

Human check: hands close on `fingers_named` (index/middle/ring/pinky/thumb)
without clipping; fingers absent in hurling fixture is expected.

## Hurling — strike / lift / solo / hook

### strike_overhead (hurley_bas, clip `strike_overhead` frame 18)

```bash
./Hurling_3d/build/motion_headless --sidecar Hurling_3d/assets/hurler_squad.motion.json \
  --action kick --seed 42 --frames 60 --out build/visual/hurling-strike/
# Fixture:
./Hurling_3d/build/motion_headless --sidecar tests/fixtures/sidecar_conformance/hurling_minimal.motion.json \
  --action kick --seed 42 --frames 60 --out build/visual/hurling-strike-fixture/
```

Expected: `contact_bone hurley` at frame 18 is hurley speed peak; sockets
`helmet`, `hurley_grip`, `hurley`, `ball_carry` resolve; no finger map
(`has_fingers==0`) — hand model stays.

### lift / pickup_flick (contact none)

```bash
./Hurling_3d/build/motion_headless --sidecar tests/fixtures/sidecar_conformance/hurling_minimal.motion.json \
  --action pickup --seed 9 --frames 35 --out build/visual/hurling-lift/
```

### solo_run / block_hook (hook)

```bash
./Hurling_3d/build/motion_headless --sidecar Hurling_3d/assets/hurler_squad.motion.json \
  --action hook --seed 21 --frames 40 --out build/visual/hurling-hook/
```

Human review: `Hurling_3d/FULL_MATCH_VISUAL_REVIEW.md` + `REVIEW_TRACKER.md` —
sign off on sliotar clearance `0.0365/0.012` presentation, not sim bounce.

## Aussie Rules — kick / handball / mark / spoil (TypeScript)

Aussie runs Three.js, not C. Sidecar is consumed by `aussies_rules_3d/` reader;
existing `MotionDatabase` remains for matching — sidecar supplies presentation
clip/entry/playback-rate.

```bash
npm --prefix aussies_rules_3d run dev  # Vite preview on 5173
# or headless
npm --prefix aussies_rules_3d exec -- vitest run tests/sidecarConformance.spec.ts
npm --prefix aussies_rules_3d exec -- vitest run tests/learnedMatch.spec.ts
# Capture via sync trace (am-sync-trace-v1)
node aussies_rules_3d/tools/export_sync_trace.mjs --sidecar tests/fixtures/sidecar_conformance/aussie_minimal.motion.json \
  --action kick --out build/visual/aussie-kick/trace.json
```

Expected per `aussies_rules_3d/docs/MOTION_MATCH.md`: `kick` uses `foot` contact
frame 20 on `kick_run`; `handball` would be `hand`; `mark`/`spoil` are
aerial contests where presentation timing uses `contact_frame` but sim
possession is unchanged.

## Capture checklist (per sport, per action)

- [ ] Seed + sidecar SHA recorded in `build/conformance-report.json` / `build/determinism-proof.json`
- [ ] Contact frame visually coincides with `action.contact_time_s` ±0.01 s
- [ ] Foot contacts (`foot_contacts`) plant without sliding when `stride_m`/`cadence_spm` from sidecar applied
- [ ] Ball clearance `ball.clearance_m` offsets presentation pose only — `game.ball` trace unchanged
- [ ] Finger sockets close without interpenetration where `fingers_named` present; omitted where absent (hurling)
- [ ] Human sign-off logged separately (not in CI pass/fail) — link PR + SHA in `REVIEW_TRACKER.md`

## What is *not* automated

Passing `sidecar-conformance.yml` is not visual acceptance or real-device FPS
evidence. Real-device capture (`FULL_MATCH_ACCEPTANCE.md`, `LOD_BENCHMARKS.md`)
remains a separate manual gate.

## Fixture reference

See `tests/fixtures/sidecar_conformance/README.md` for the 11 JSON fixtures
(5 positive, 6 negatives) and tolerances. Visual recipes above reuse those
fixtures so anyone can reproduce without the GLB.
