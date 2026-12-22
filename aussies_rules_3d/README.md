# Aussie Rules 3D 🏉

A full **3D Australian rules football** game — exact **2026 AFL laws**,
rigged and animated players built in **Blender**, a packed **Melbourne
arena**, and one game that plays on **every device**: desktop browser, phone,
tablet, TV, or installed as an app.

| Play anywhere | Real 3D | Real footy |
|---|---|---|
| Keyboard · gamepad · touch · PWA install | Skinned Sprite Forge squad rig (52 joints, 49 clips: 32 base + 17 owned `mz_aussie_*` clips) driven by the Arena Motion Engine, PBR arena, broadcast cam | 18-a-side, marks, handballs, tackles, holding the ball, 50 m penalties, last-disposal OOB |

**[▶ Play it](#quick-start)** · [Current status](docs/CURRENT_STATUS.md) · [Install](INSTALL.md) · [Controls](CONTROLS.md) ·
[Rules](RULES.md) · [Rules audit](RULES_AUDIT.md) · [Deploy](DEPLOY.md) · [3D pipeline](tools/blender/README.md) ·
[Design review](docs/DESIGN_REVIEW.md) · [Gameplay video](docs/gameplay.mp4)

## Quick start

```bash
cd aussies_rules_3d
./install.sh        # Windows: install.cmd  (or .\install.ps1)
./start.sh          # Windows: start.cmd    → http://localhost:8080
```

That's it — one click to install, one click to run, on **macOS, Linux and
Windows**. The game runs in any modern browser (Chrome, Edge, Firefox, Safari)
and can be **installed to your device** as an app (PWA) for offline play.

For development with hot reload: `npm run dev`.

## What makes it feel like real footy

- **Exact rules** — 4 × 20-minute quarters + time-on, goals (6) and behinds
  (1), marks from 15 m, the 15 m bounce law, holding the ball with prior
  opportunity (a shrug counts), 50 m penalties, the 5 m stand rule, kick-ins
  in 8 seconds, 6-6-6 at centre **ball-ups** (the 2026 laws abolished the
  centre bounce), the last-disposal out-of-bounds law between the arcs,
  deliberate rushed behinds, post strikes — see [RULES.md](RULES.md).
- **A Melbourne arena** — a fully enclosed three-tier oval stadium generated
  in Blender: cantilever roof, six light towers, twin big screens showing the
  **live scoreboard**, padded goal/behind posts, behind flags, interchange
  benches on the wing, ~10,000-strong crowd, mown grass with painted lines,
  50 m arcs and goal squares.
- **Real 3D players** — the Sprite Forge Gaelic_Football_3d squad (all nine
  appearance variants) as glTF: a 52-joint skinned rig with **49 shipped
  animation clips** (32 base clips plus 17 installed owned `mz_aussie_*` clips
  recorded in `public/assets/afl_owned_motion_sources.json`). Every player is
  driven by the Arena Motion Engine (`public/assets/afl_motion.json` +
  `1,707 × 24` feature table in `public/assets/afl_motion_features.json`: pose,
  trajectory and wind-up timing) with a deterministic legacy fallback when the
  baked assets are missing. Procedural AFL club guernseys and squad numbers
  are applied per team (`src/render/guernsey.ts`). See
  [docs/CURRENT_STATUS.md](docs/CURRENT_STATUS.md) for current contracts and
  acceptance limits.
- **Broadcast presentation** — elevated wing camera that follows the play,
  behind-the-kick set-shot cam, goal celebration orbit, ACES tone mapping,
  soft shadows, sky and crowd, synthesized crowd noise, whistles, kick thuds
  and the final siren.
- **Proper gameplay** — 18-a-side with team AI that plays shape (6-6-6 at
  restarts, leads in attack, man-up in defence, kicks to targets, shoots on
  goal inside 50), three difficulty levels, contest physics for the oval
  ball, and full laws enforcement.

## Gameplay video & design review

[![Aussie Rules 3D — first-quarter highlights](docs/gameplay-poster.png)](docs/gameplay.mp4)

**[▶ Watch the first-quarter highlight reel](docs/gameplay.mp4)** — a 40-second
Melbourne v Collingwood montage rendered from the live MatchSim (tactical
tracking camera, score bug, goal banners). The full production-quality review
of the gameplay overhaul — camera research, the swarm/readability fixes,
contextual control hints, the desktop version — is in
[**docs/DESIGN_REVIEW.md**](docs/DESIGN_REVIEW.md).

## Device-agnostic by design

| Where | How |
|---|---|
| Desktop browser | Keyboard + mouse, or any gamepad (with rumble) |
| Desktop app | `npm run desktop` — Electron shell loads the build (see [DEPLOY.md](DEPLOY.md)) · or install as a PWA |
| Phone / tablet browser | Touch controls: virtual stick + big action buttons |
| Installed app (any OS) | PWA — install from the browser, plays offline |
| Two players, one device | Player 2 joins on gamepad 1 (local co-op) |
| Your own server / LAN | `./start.sh` serves on 0.0.0.0 — open it from any device on the network |

## Tests

`npm test` runs the Vitest suite (including **3** optional native/WASM motion
probe tests run in CI): every scoring law, marks, tackling/holding-the-ball,
the 15 m bounce law, the 2026 out-of-bounds laws, kick-ins, 50 m penalties,
the stand rule, 6-6-6, boundary/edge-case rules (`tests/lawsBoundary.spec.ts`),
the clock, motion matching & owned-clip contracts, full match simulation smoke
tests (including determinism), and the complete input matrix (keyboard, gamepad
standard mapping, touch layout, dead zones, edge detection). `npm run verify`
(`node scripts/check.mjs`) additionally checks TypeScript (`tsc --noEmit`),
the production Vite build and the 52-joint / 49-clip / 9-look glTF asset
contract. See [docs/CURRENT_STATUS.md](docs/CURRENT_STATUS.md) for current
counts and audit status, and [RULES_AUDIT.md](RULES_AUDIT.md) for the official
AFL 2026 rule traceability matrix.

## How the 3D pipeline works

All models are authored programmatically with **Blender** (`bpy`, Blender as a
Python module) in [`tools/blender/`](tools/blender/README.md):

1. Sprite Forge squad from Gaelic_Football_3d (all nine appearance variants,
   plus 17 owned `mz_aussie_*` clips installed via
   `tools/install_owned_motions.py`, procedural AFL guernseys at runtime) →
   `public/assets/gaelic_player.glb` (52 joints, **49 clips**, 9 looks). The
   Blender `gen_player.py` 19-bone rig is the legacy fallback and is not used
   by the current build.
2. `tools/build_sherrin.py` — the four-panel Sherrin → `public/assets/ball.glb`
   (`tools/blender/gen_ball.py` only builds a stand-in for the offline Blender video)
3. `gen_stadium.py` — the Melbourne arena bowl, roof, towers, screens and
   posts → `public/assets/stadium.glb`

Regenerate any time with `npm run assets` (or `node scripts/build-assets.mjs`).
The generated GLBs are committed so the game runs out of the box without
Blender. On headless Linux servers the pipeline auto-builds small stub
libraries so Blender runs without an X stack.

## Project layout

```
aussie_rules_3d/
├── install.sh / install.ps1 / install.cmd    one-click install (macOS/Linux/Windows)
├── start.sh / start.cmd                      one-click run
├── src/
│   ├── rules/     pure, tested laws engine (2026 AFL laws)
│   ├── sim/       ball physics, AI, match simulation
│   ├── render/    three.js world, arena, players, broadcast camera
│   ├── input/     keyboard · gamepad · touch (one action layer)
│   ├── audio/     synthesized crowd, whistles, kicks, siren
│   └── ui/        HUD, radar, menus, touch buttons
├── tests/         Vitest suite (337 tests: laws, engine, motion, input, sim)
├── tools/blender/ the Blender asset pipeline (rigs + animation)
├── public/assets/ generated GLB models & 49-clip motion database (committed)
└── scripts/       install.mjs · start.mjs · build-assets.mjs · check.mjs
```

## Tech

three.js · TypeScript · Vite · Vitest · Blender (bpy) · WebAudio · Gamepad API ·
PWA. No server required — the game is a static build that runs anywhere.

Shared web/GLB/animation budgets and the real-device vs CI-proxy evidence contract are defined in `../shared/arena_motion/budget_targets.json` and `../docs/architecture/CI_EVIDENCE_CONTRACT.md`.

MIT licensed. Independent fan project — not affiliated with the AFL or any club.

## Deterministic AI-vs-AI match recording (#1030)

For reproducible 3D AI-vs-AI match clips with sidecar JSON manifests (`humanReview: "pending"`, continuous unedited MP4, traces hashed per 60 Hz sim tick), use `tools/record_match.mjs`. It drives a fresh `MatchSim` with `attract = true` before `start()` (all 36 on-field players AI-driven, `emptyHumanIntent()`), shipped `AFL_SETTINGS` quarter clock speed, and captures real Chromium/SwiftShader WebGL frames over CDP.

```bash
# From aussies_rules_3d/:
npm ci
npm run build

node tools/record_match.mjs \
  --record-match /tmp/afl_match.mp4 \
  --record-seconds 60 --record-fps 15 \
  --seed 20261030 --record-width 1280 --record-height 720 \
  --record-camera broadcast --lod high --post off \
  --record-contact-sheet --record-frames /tmp/afl_stills

node ../shared/acceptance/validate_capture_manifest.mjs --complete /tmp/afl_match.mp4.manifest.json
```

Note: `tools/video/*` (`export_match.mjs` / `render_tactical.py`) is a legacy telemetry exporter that uses scripted `Math.random()` human-team intents and renders 2D PIL frames — it is retired for #1030 match evidence. Migration notes and the full flag table are in [`docs/MATCH_RECORDING.md`](../docs/MATCH_RECORDING.md).
