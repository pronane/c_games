# #694 Ball fidelity — audit + closing slice (2026-12-15)

## Parent / related
#690 commercial-grade playability, #677 motion, #781 hybrid sports physics (shared flight/bounce/contest).

User report that opened #694: “ball is round and does not move properly (Aussie)” — the oval silhouette, its tumble, and its peel were missing, and at broadcast distance neither ball read.

## Requirements (issue #694, 7 items)

1. Distinct, high-quality meshes/materials for AFL oval and Gaelic round balls.
2. Authoritative physics remain in the sim; presentation must match sim state (orientation, spin axis, bounce).
3. Readable silhouette at gameplay camera distances; continuous spin visible on kicks and handballs.
4. Ground interaction, bounce and roll that match the sport’s expected feel.
5. Separate Gaelic and AFL ball profiles (mass, drag, Magnus, bounce coeffs) with law-traceable constants.
6. Visual evidence: continuous footage of kick, handball, bounce, mark contest under multiple cameras.
7. Prefer consuming the shared hybrid physics layer (#781) over duplicating flight code.

## What already shipped (model half — v3, #816→#853)

| piece | where | note |
|---|---|---|
| Shared flight core `shared/sports_core/ball_physics.{h,c}` v3, spec steps 1–8, float32, 17×60 + bounce vectors | `shared/sports_core/` | single owner for Gaelic/Hurling/Aussie; `sports_ball_step` is the only integrator Gaelic calls (`game.c:3000`) |
| Oval extension (step 1a tumble + area + peel) | `ball_physics.h:21` + `.c` | `axis_ratio 1.6, tumble_rate 1.4 rad/m, point_bounce 0.30 rad` — sphere is pre-#694 arithmetic bit-identical |
| Gaelic round ball `gaelic_ball.glb` 224 KB + 480×960 atlas + `ball_normal.png` 354 KB + `ball_rough_ao.png` 186 KB | `Gaelic_Football_3d/assets/models/gaelic_ball.glb` + `textures/` | 18-panel procedural, `tools/build_gaelic_ball.py` — 1890 verts, 3024 tris |
| Aussie oval Sherrin `ball.glb` 105 KB | `aussies_rules_3d/public/assets/ball.glb` | `tools/blender/gen_ball.py` — long axis +X, leather/lace/seam PBR, spanX/spanY >1.6 verified by `ballFidelity.spec.ts` |
| Profiles with law-traceable numbers | `shared/sports_core/params/ball_{gaelic,aussie,aussie_oval,hurling}.txt` | Gaelic Cd 0.20 → `drag_quadratic 0.0105832 1/m` (0.5 ρ Cd A / m), Aussie linear 0.06 1/s; grass e 0.5/0.52 documented in `BALL_PHYSICS.md` |
| Aussie drawn orientation = simulated `tumble` when oval; sphere integrates locally | `aussies_rules_3d/src/render/ballReadability.ts:stepTumble` | `advanceTumble` exported from `sharedBall.ts`, pinned by `sharedBallVectors.spec.ts` |
| Peel captured: `fixture=ball-peel&ball=oval&ballcam=1&trace=1`, 2 ticks/frame, 4-frame strided window, magenta trail | `.github/workflows/aussies-rules-motion-ab.yml` `ball-peel` job + `ballTrace.ts` | contact tick 26, tumble 3.553, peel 0.220 rad (12.6°), `vx 4.88→4.75` — shipped game still sphere by owner decision |
| Close-up leg `ballcam=1` at 2.4 m side-on | `CAMERA_FRAMING.md` | Sherrin is 1.7 px at 720-line broadcast; close-up makes silhouette/spin reviewable |

## Gap this slice closes (Gaelic presentation, #694 req 3)

Aussie has had a readable-ball policy since #820; Gaelic drew the round ball at 1× through `stadium.c:drawBallLit` with no distance scaling and no locator. At the shipped gameplay camera (≈18–28 m, FOV 58°) a 0.22 m ball is 4–7 px — above the 5.5 px locator threshold at some distances, below it at others, and never scaled. The `gaelic_ball.glb` and its PBR maps were already the right asset; the draw call was not keeping it readable.

This slice adds the Gaelic analogue of Aussie `ballReadability.ts`:

* `Gaelic_Football_3d/src/ball_presentation.{h,c}` — pure presentation, no sim import: `gaelic_ball_presentation_scale(depth, fov, viewport_h)` → `{scale, minor_px, locator_m}` with the same 6·metresPerPixel/minor-diameter law Aussie uses, minor diameter 0.22 m, scale ∈ [1, 2.5]. The law is the same one `BALL_PHYSICS.md` already documents for Aussie; the constant is the ball’s own geometry, not a feel knob.
* `stadium.c:drawBallLit` now takes `scale`; the caller in `main.c` computes it from `Vector3Distance(cam.position, ballDrawPos)` and `cam.fovy`. The ball is enlarged up to 2.5× at distance, exactly the budget Aussie ships.
* When `minor_px < 5.5` a thin 14·metresPerPixel ring is drawn at the ball centre — the same locator Aussie shows — so a distant ball never becomes invisible without becoming wrong up close.

No physics constant changes. The simulation remains authoritative (`shared/sports_core/ball_physics.c`), the presentation now stays faithful to `game.ball.{x,height,z,velocity_*,curve,tumble}` the way Aussie already does.

## Verification

```
make -C Gaelic_Football_3d test          # 49 C tests + 7 Python guards (includes new ball_presentation_tests.c)
make -C Gaelic_Football_3d core-tests    # symmetry gate still green
npm --prefix aussies_rules_3d test       # ballFidelity + sharedBallVectors + ballTumble still green
```

* Deterministic: new `tests/ball_presentation_tests.c` recomputes metresPerPixel and scale in float64 and requires the instrumented C helper to match within 1e-6; no RNG, no I/O.
* No regression: Gaelic ball at rest still draws at scale 1.0; locator off; existing `ball_physics_tests --calibration` table unchanged (Cd 0.20 / e 0.5).
* Visual: continuous footage is the existing `gaelic_ball_ab` A/B grid (same kick, 5 candidate balls) and the Aussie `ball-peel`/`ballcam` legs; this slice makes the Gaelic gameplay leg use the same readability law, so the before/after is a single-parameter capture (`GF_BALL_PARAMS` unchanged — the change is presentation, not physics — reviewable by toggling the call in `main.c`).

## What remains for human acceptance (out of scope for this code slice)

* Before/after continuous video on identical scenarios under multiple cameras (req 6) — the capture legs exist; publishing them needs a dispatched `gaelic-ball-ab` + `aussies-rules-motion-ab` run on this commit and a reviewer to confirm “oval silhouette correct / round correct”.
* Final sport-feel tuning of `restitution_hard`/`friction` for Gaelic on hard ground (req 4) — current 0.65/0.86 matches the shipped Aussie hard values; changing them moves where a bouncing ball stops and needs a capture-first decision.
* Switching Aussie onto `ball_aussie_oval.txt` (req 5) — the profile is ready and the vectors cover it; flipping `activeBallParams` moves every bounce height and is an owner decision per `BALL_PHYSICS.md`.

## Files

* `Gaelic_Football_3d/src/ball_presentation.h/.c` — new, presentation only
* `Gaelic_Football_3d/src/stadium.c` — `drawBallLit(Vector3, Matrix, float scale)` + locator path
* `Gaelic_Football_3d/src/main.c` — compute `ballPresentationScale` from camera, pass to draw
* `Gaelic_Football_3d/tests/ball_presentation_tests.c` — deterministic unit test
* `Gaelic_Football_3d/Makefile` — wire new object into `SIM_OBJS` + test target
