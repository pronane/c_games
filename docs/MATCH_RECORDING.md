# Deterministic AI-vs-AI match recording (#1030)

This repository has one supported, committed recording contract for **Gaelic Football 3D**, **Hurling 3D**, and **Aussie Rules 3D**. Every command below runs from a clean checkout (nothing uncommitted is required), records **real continuous gameplay**, and writes an unedited MP4 plus a machine-readable sidecar manifest.

Tooling **never** marks visual or human review as approved: every manifest has `"humanReview": "pending"` and `"humanReviewApproved": false`. Software rendering (`rlsw` for C games, Chromium SwiftShader for Aussie Rules 3D) is explicitly declared (`mode: "software"`, plus `renderer` string) — software-rendered clips are regression/replay evidence, not claims about device GPU frame rates.

---

## 1. Contract shared by all three sports

### What is recorded

- **AI-vs-AI on the normal match simulation** — no second simulation and no scripted "human" input policy:
  - **Gaelic Football 3D / Hurling 3D**: the games' own `src/main.c` match loop running in the normal desktop game frontend built on raylib's `PLATFORM_MEMORY` software renderer (`rlsw`, raylib 6.2 pinned to commit `02566453880e06bec97f5b8160fa6fe1e98397ca`). AI-vs-AI (`game_update_two(&game, NULL, NULL, 1/60)` — `NULL` inputs mean CPU vs CPU for both teams; optional `--record-home N` / `--record-away N` only select the home/away county indices, never human input), normal rules/engine/settings, fixed simulation `dt` of `1/60 s` per sim tick. `Make` sim libraries use `-ffp-contract=off`. Automatic instant replays are disabled during `--record-match` so footage is uninterrupted match play.
  - **Aussie Rules 3D**: real browser game (`MatchSim` in `src/sim/match.ts`) on `?ab=1&drive=manual&recordMatch=1`. A fresh `MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed }, 'afl', 0)` is created with `sim.attract = true` **before** `sim.start()`, which leaves `controlledId = -1`, so **all 36 on-field players use `aiIntentFor`** (the same decision path as attract mode) and `sim.update(1/60, emptyHumanIntent())` runs once per 60 Hz tick. It never uses `?scenario=match` (`AB_MATCH`), which injects scripted `stepMatch` capture intents, and it never uses `tools/video/*` (scripted `Math.random()` human-team intents).
- **Shipped game clock speed** — `clockSpeedMultiplier: 1` in every manifest. Clock length and stoppages use shipped defaults (`AFL_SETTINGS` 20-minute quarters for Aussie; normal GAA settings for Gaelic/Hurling). Simulation never speeds up the clock to hit a wall-clock target.
- **Duration means simulated duration** — you request `--record-seconds S` (converted to `round(S*60)` sim ticks) **or** `--record-ticks N` (mutually exclusive). Recording stops when `simTicks == requestedSimTicks`, not when a wall timer expires. A safety ceiling (`--record-max-wall-seconds`, default 21600 s) exists only as an emergency abort that **fails loudly** (`complete:false`, exit 1).
- **Continuous unedited MP4 is the source evidence** (`continuousUnedited: true`, `replaysIncluded: false`). Preparation, transitions and stoppages inside the recording window are preserved (`preparationIncluded: false`, `matchStartFrame: 0`, `matchStartTick: 0`, matching C and Aussie tick 0 = start of `sim.start()` / Q1 opening). Optional contact sheets and timestamped stills are **derived review extras**; they never modify the MP4.

### Capture cadence on slow software renderers (no hidden frame padding)

Software renderers cannot draw 30–60 unique frames per second, so capture decouples sim ticks from captured frames using **`ticksPerFrame = 60 / fps`** (capture `fps` must divide 60 exactly: `1, 2, 3, 4, 5, 6, 10, 12, 15, 20, 30, 60`):

1. Advance **exactly `ticksPerFrame` sim ticks** (`targetTicks - simTicks` ticks on a final partial step if `targetTicks` is not divisible by `ticksPerFrame`).
2. Render the scene once for the current sim state and capture **one real rendered frame**.
3. Encode each captured PNG/pixel frame **once** with libx264 at `-framerate <requestedFps>`, `-pix_fmt yuv420p`, `-preset veryfast`, `-crf 20`, `-movflags +faststart`. There is **no** ffmpeg `-r 30` padding or `fps=` filter stretching footage to 30 fps.

Consequently:

- `simTicks` is always the exact number of 60 Hz sim updates performed (`simulatedMatchSeconds = simTicks / 60 = durationSeconds`).
- `expectedEncodedFrames = ceil(targetTicks / ticksPerFrame)` (equals `seconds * fps` for integer seconds where `fps` divides 60).
- `capturedFrames` = frames actually rendered and piped to the encoder; `decodedFrames` = frames **decoded back out of the MP4 via ffmpeg** (`decodedFrames` is verified equal to `capturedFrames` for `complete:true`).
- `actualEncodedFps` = FPS measured from the MP4 itself by `ffmpeg -i <mp4>`.
- `uniqueFrames` and `duplicateFrames` count frames decoded to raw `rgb24`: frame 0 is unique, and frame `i > 0` is a **duplicate** iff its raw RGB bytes are byte-identical to frame `i-1` (`uniqueFrames + duplicateFrames == decodedFrames`). `uniqueCadenceFps = uniqueFrames / simulatedMatchSeconds`.
- Aussie captures `matchClockSeconds` = simulated match-clock running seconds (clock only ticks when clock rules say it ticks, e.g. `phase == "live"` — centre-bounce/stoppage `timeOn` is part of `simulatedMatchSeconds` but not of `matchClockSeconds`, which is why `matchClockSeconds <= simulatedMatchSeconds`). Sidecar `.frames.jsonl` also logs each captured frame's tick, quarter, clock, phase, scores, ball and camera position.

### Trace hashes (`simTraceSha256`, `eventTraceSha256`) and what they cover

Both SHA-256 hashes are computed over **per-60 Hz sim-tick** records — **never per render frame** — and are saved to sidecar files whose on-disk SHA-256 is checked equal to the manifest fields:

- `simTraceSha256` = SHA-256 of UTF-8 bytes of `<out.mp4>.trace.jsonl` (or `--trace-out`), which has **exactly `simTicks` lines** (1 JSON line per sim tick, `line + "\n"`).
- `eventTraceSha256` = SHA-256 of UTF-8 bytes of `<out.mp4>.events.jsonl` (or `--record-event-trace` where supported), folding the `MatchEvent[]` **returned by `MatchSim.update()`** per tick (Aussie `state.events` is drained inside `update()`, so reading `state.events` after `update()` would silently drop events — our bridge reads the return value).

Because traces advance on the fixed `1/60 s` sim step using the sim PRNG seed (Aussie `mulberry32(seed ^ 0x5f5f)`), they are **independent of** capture `fps`, wall-clock delays/render speed, camera policy (`--record-camera`), and graphics LOD/post-processing tier. Camera-only pixels change when camera policy changes, but `simTraceSha256` and `eventTraceSha256` do not. Manifest also lists `assetHashes` (64-hex SHA-256 per tracked asset/model file under repo-relative keys) and `repoSha` + `dirtyWorktree` + `dirtyWorktreeKnown`.

> Determinism scope: same seed + sim config on the same build/platform/physics-float mode reproduce the traces. `dirtyWorktree` reflects `git status --porcelain` cleanliness (with `dirtyWorktreeKnown` indicating whether git ran), so recording from a dirty checkout is reported honestly rather than hidden. Software renderer differences across hosts may change pixels (`videoSha256`), not `simTraceSha256`.

### Exit codes and honest failure reporting

| Outcome | Exit code | Files written | Manifest flags |
|---|---:|---|---|
| **Config error** (bad fps not dividing 60, odd/zero width or height, both `--record-seconds` and `--record-ticks`, non-positive duration, negative/out-of-range seed, invalid camera name, target ticks exceeding `--record-max-ticks` safety ceiling, unknown flags, missing `--record-match`) | `2` | **ZERO files or directories created** — args are validated *before* window creation, `mkdir`, Chrome launch or ffmpeg spawn | none (stderr contains `RECORD_MATCH_CONFIG_ERROR`) |
| **Success (`complete:true`)** | `0` | Unedited MP4 (`yuv420p`), `<mp4>.manifest.json`, `.trace.jsonl`, `.events.jsonl`, optional contact sheet + timestamped stills | `complete:true`, `missing:[]`, `simTicks == requestedSimTicks` |
| **Runtime failure or safety ceiling** (wall-clock ceiling `--record-max-wall-seconds`, disk free floor `--record-min-free-mb`, Chrome/ffmpeg/render failure, decode/frame/dimension/pixel-format mismatch) | `1` | ffmpeg stdin is closed cleanly so a **partial MP4** (if ≥1 frame was captured) gets its moov atom written; sidecars and manifest are still written | `complete:false`, non-empty specific `missing[]`, `exitCode:1` |

Manifests (complete and partial) validate against `shared/acceptance/schema/capture.schema.json` and the #1030 truthfulness invariants via `shared/acceptance/validate_capture_manifest.mjs` (zero npm dependencies, pure Node):

```bash
# Partial manifests must pass WITHOUT --complete and FAIL with --complete:
node shared/acceptance/validate_capture_manifest.mjs path/to/manifest.json
# Complete manifests must also pass --complete (full simTicks, decoded==captured>0, yuv420p, 64-hex hashes, non-empty assetHashes):
node shared/acceptance/validate_capture_manifest.mjs --complete path/to/manifest.json
```

---

## 2. Gaelic Football 3D and Hurling 3D (`rlsw` software frontend)

### Why `PLATFORM_MEMORY` (rlsw) instead of a desktop OpenGL window

Desktop builds (`make` in each game dir) link OpenGL + GLFW and need a display/GPU. The recorder uses `tools/build_match_recorder_c.py`, which:

1. Prepares **raylib 6.2** (`02566453880e06bec97f5b8160fa6fe1e98397ca`) inside an **isolated build directory `<work-dir>/raylib-6.2`** — cloning pinned tag `6.2` from GitHub by default, or copying from `--raylib-src DIR` if you pass one (so an external `--raylib-src` checkout is never mutated and nothing is placed into `Gaelic_Football_3d/` or `Hurling_3d/`). It then runs `make clean` and `make PLATFORM=PLATFORM_MEMORY` (`GRAPHICS_API_OPENGL_SOFTWARE`, i.e. `rlsw` software rasterizer) and verifies `rcore.o` is present and `rglfw.o` is absent.
   - One build-time safety fix is applied to that local `<work-dir>/raylib-6.2/src/external/rlsw.h` copy only (never to game sim or `src/main.c`): upstream raylib 6.2's `sw_texture_sample_nearest` computed `x = (int)(sw_saturate(u)*tex->width)` which returns `x == tex->width` (and `y == tex->height` likewise) when `u == 1.0` (`sw_saturate(1.0f) == 1.0f`), reading past `tex->pixels` and segfaulting once a page-aligned `mmap` texture buffer ends on a page boundary (hit in long Hurling runs on pitch UV borders). The patched local sampler wraps/clamps indices into `[0, width-1]` × `[0, height-1]` exactly like `sw_texture_sample_linear` already does; `tools/build_match_recorder_c.py` applies this deterministically on every build (idempotent via marker `#1030-rlsw-oob-fix`).
2. Builds the games' own sim libraries with each game's normal `make` targets (`sim-lib`, with `-ffp-contract=off`).
3. Compiles the **exact same game frontend** `src/main.c` (plus stadium/contact sources for Gaelic, `tools/rlsw_soft_compat.c` for rlsw-specific soft-compat glue) and links against that `PLATFORM_MEMORY` raylib. Binaries are written to `<work-dir>/bin/` (outside the repo) so `gaelic_football` / `hurling_3d` executables never appear in `git status` (`build/` inside game dirs is gitignored).

### Which backend may be used for visual review (#1049)

`tools/build_match_recorder_c.py --backend` picks the renderer:

| Backend | Binary | Shaders | Use it for |
|---|---|---|---|
| `gl` (used by CI) | `*_gl` | Yes. Desktop OpenGL; Mesa under `xvfb-run` when there is no GPU | Judging models, kits, lighting, pitch and animation |
| `rlsw` (script default) | `*_rlsw` | No | Simulation and event traces, or machines with no OpenGL |

Both give the same simulation and event traces. The `gl` build needs the X11 and Mesa development packages listed in `match-recording.yml`.

Before recording, the C recorder draws known red, green and blue strips and one strip through a custom shader, then reads them back:

- Wrong colours: it refuses to record. Earlier `rlsw` videos had red and blue swapped.
- Shader strip missing: it records, but prints `RECORD_MATCH_WARNING` and sets `renderProbe.visualReviewEligible: false` in the manifest.

Both backends build raylib with `SUPPORT_FILEFORMAT_JPG=1`. raylib 6.x turned JPEG off by default, and `gaelic_player.glb` stores its skin as JPEG, so without the flag players are drawn with white skin. The build script stops if JPEG support is missing, and the contract tests fail if any texture does not load.

`capture_report.mjs` reports this as `visual-review-eligibility`. The Aussie recorder has no probe yet, so its report lists the check as skipped. Passing means only that the picture is trustworthy; human review is still pending.

### Build and record — exact commands from a clean checkout

Linux prerequisites: `git`, `make`, `gcc`, `binutils` (`ar`), `python3` (3.10+), `ffmpeg` (with `libx264`; on PATH or pass `--ffmpeg`), and optionally Node ≥18/22 to run `validate_capture_manifest.mjs`.

**One-command build + smoke recording for all three steps of C (both games):**

```bash
# From repo root. Builds raylib PLATFORM_MEMORY and both rlsw frontends into /tmp/cg_match_recorder/bin/
python3 tools/build_match_recorder_c.py --work-dir /tmp/cg_match_recorder --ffmpeg ffmpeg
```

Binaries produced:
- `/tmp/cg_match_recorder/bin/gaelic_football_rlsw` (game dir: `Gaelic_Football_3d/`)
- `/tmp/cg_match_recorder/bin/hurling_3d_rlsw` (game dir: `Hurling_3d/`)

**Run each game from its game directory** (`cwd` matters so relative `assets/...` models load and `git rev-parse` finds the repo; pass `FFMPEG` or `--ffmpeg` if `ffmpeg` is not on default PATH):

```bash
# Gaelic Football 3D — 3-second opt-in smoke (30 frames at 10 fps, 180 sim ticks):
cd Gaelic_Football_3d
FFMPEG=ffmpeg /tmp/cg_match_recorder/bin/gaelic_football_rlsw \
  --record-match /tmp/match_rec/gf_smoke.mp4 \
  --record-seconds 3 --record-fps 10 \
  --record-width 960 --record-height 540 --seed 777777 \
  --record-camera legacy \
  --record-contact-sheet --record-frames /tmp/match_rec/gf_stills \
  --ffmpeg ffmpeg
cd ..

# Hurling 3D — 3-second opt-in smoke:
cd Hurling_3d
FFMPEG=ffmpeg /tmp/cg_match_recorder/bin/hurling_3d_rlsw \
  --record-match /tmp/match_rec/hu_smoke.mp4 \
  --record-seconds 3 --record-fps 10 \
  --record-width 960 --record-height 540 --seed 777777 \
  --record-camera legacy \
  --record-contact-sheet --record-frames /tmp/match_rec/hu_stills \
  --ffmpeg ffmpeg
cd ..
```

You can also build and record in one wrapper command (`--record` runs selected C games serially — at most one rlsw+ffmpeg job at a time):

```bash
python3 tools/build_match_recorder_c.py \
  --work-dir /tmp/cg_match_recorder --record all --out-dir /tmp/match_rec \
  --record-seconds 3 --record-fps 15 --width 960 --height 540 --seed 424242 \
  --contact-sheet --timestamped-frames --ffmpeg ffmpeg
```

### Full documented 60-second C runs (opt-in — software rendering takes longer than 60 s)

```bash
python3 tools/build_match_recorder_c.py \
  --work-dir /tmp/cg_match_recorder --record all --out-dir /tmp/match_rec_60s \
  --record-seconds 60 --record-fps 15 --width 1280 --height 720 --seed 20261030 \
  --contact-sheet --timestamped-frames --ffmpeg ffmpeg
```

At `fps 15` (`ticksPerFrame = 4`), 60 simulated seconds = **3,600 sim ticks and 900 captured frames** (`expectedEncodedFrames = 900`, `decodedFrames = 900`, `simulatedMatchSeconds = 60`). Wall time on a 2-core software rasterizer is several minutes per clip (Gaelic is heavier than Hurling); increasing `--record-max-wall-seconds` (default `21600` s = 6 hours) is rarely needed but supported.

### C flags reference (`shared/sports_core/match_recorder.h`)

| Flag | Default | Meaning |
|---|---|---|
| `--record-match <mp4>` | off | Enable deterministic match recording; output MP4 path |
| `--record-seconds N` | `60` (when no `--record-ticks`) | Simulated seconds to record (mutually exclusive with `--record-ticks`) |
| `--record-ticks N` | — | Simulated 60 Hz ticks to record (mutually exclusive with `--record-seconds`) |
| `--record-fps N` | `15` | Capture FPS; **must divide 60** (`ticksPerFrame = 60/N`) |
| `--record-width W` / `--record-height H` | `1280` / `720` | Even positive resolution (config validated before `InitWindow`) |
| `--seed N` | `20261030` | Match PRNG seed (applied after `newMatch()` + `SetRandomSeed(seed)`) |
| `--record-camera legacy\|broadcast` | `legacy` | `legacy` = game's AI-demo director policy (`legacy-ai-demo-director`); `broadcast` = fixed `camMode 0` broadcast side (`fixed-broadcast-side`). Purely camera-side: sim traces identical |
| `--record-contact-sheet` | off | Write `<mp4>.contact.jpg` (ffmpeg `select` + `tile`, `-fps_mode passthrough`, no frame duplication) |
| `--record-frames <dir>` | off | Extract 8 timestamped PNG stills from the unedited MP4 via `ffmpeg` |
| `--record-max-wall-seconds S` | `21600` | Wall-clock safety ceiling for the recording loop; hit → abort cleanly, partial MP4 + `complete:false` + rc `1` |
| `--record-max-ticks N` | `10800000` | Hard config safety ceiling on requested ticks (`targetTicks > maxTicks` is a config error rc `2`) |
| `--record-min-free-mb MB` | `64` | Minimum free disk space floor checked during recording; below floor → abort with `complete:false` + rc `1` |
| `--record-wall-delay-ms MS` | `0` | Test-only extra wall sleep after each frame (proves wall-load independence of traces) |
| `--manifest`, `--trace-out`, `--record-event-trace`, `--record-frame-trace` | `<mp4>`-based defaults | Override sidecar paths |
| `--record-home N` | game's default home | Set home county index (validated against valid team index range) |
| `--ffmpeg BIN` (or `FFMPEG` env) | `ffmpeg` on PATH | Encoder binary path (C recorder also uses it for decode verification & contact sheets) |

`--record-intro` and the legacy `recordPath` intro recorder are **untouched** by this feature (including `--record-intro` forcing its historical `dt = 1/30`). `--record-match` simply runs its own deterministic loop instead of entering the interactive live loop and returns with the loop's exit code.

---

## 3. Aussie Rules 3D (Three.js WebGL in real Chromium)

### How it works (not 2D tactical renders, not scripted `AB_MATCH`)

1. Build the normal web game (`npm run build` → `tsc --noEmit && vite build`, static `dist/`).
2. `aussies_rules_3d/tools/record_match.mjs` (plain Node ≥22 ESM, **zero npm dependencies** — uses built-in `node:http`, `fetch`, `WebSocket`, `child_process`):
   - Validates all arguments **before creating any directories, files, Chrome processes or ffmpeg**. Config error → rc `2`, stderr contains `RECORD_MATCH_CONFIG_ERROR`, 0 files/dirs created.
   - Serves `dist/` on `http://127.0.0.1:<ephemeral-port>/` (only loopback, no external network calls).
   - Launches Chromium with `--use-gl=angle --use-angle=swiftshader --enable-unsafe-swiftshader` (software WebGL2, honestly reported in `mode: "software"` and `renderer`), `--no-sandbox` for CI containers, real file descriptors for Chrome stdout/stderr (so verbose `CAPTURE_STATE` logs can never fill a pipe and deadlock), `Emulation.setDeviceMetricsOverride` to exact requested `width×height` before navigation and again after `__captureReady`.
   - Opens `/?ab=1&drive=manual&recordMatch=1&lod=<lod>[&post=0]`. Because `drive=manual`, RAF parks itself once `__capturePresentationReady` is true — **the page never auto-advances simulation by wall time**. The driver's CDP `Runtime.evaluate` (`awaitPromise:true`, **never** `Runtime.enable`, never a short protocol timeout) calls `window.__matchRecording.advanceFrame()`, which runs `60/fps` fixed `1/60 s` ticks of `MatchSim.update(dt, emptyHumanIntent())`, folds the per-tick traces into SHA-256, syncs player views/motion, ball mesh/shadow, `BroadcastCamera` and TV scorebar + radar HUD once, and calls `world.post.render()` (or `renderer.render(scene, camera)`) explicitly once.
   - Captures **one** PNG per frame with `Page.captureScreenshot({format:'png'})` (includes the real WebGL scene and the DOM scorebar/radar overlay, with no menus and no human-player HUD tag/hints). It never mixes `readPixels`/`drawImage(webglCanvas)` with screenshot capture.
   - Streams each PNG straight to `ffmpeg -f image2pipe -c:v png -framerate <fps> -i - -an -c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p -movflags +faststart` (one input PNG → exactly one encoded frame; no frame duplication filter).
   - On **any** failure path (runtime exception, wall/disk ceiling, ffmpeg failure), closes ffmpeg stdin cleanly so partial MP4 moov is finalized, kills Chrome via its process group (`detached:true`), closes the HTTP server, writes sidecars and writes the manifest (`complete:false`, specific `missing[]`, rc `1`).
   - Runs `ffmpeg` decode to raw `rgb24` to count `decodedFrames`, `uniqueFrames` and `duplicateFrames` and verifies MP4 dimensions & `yuv420p`. Validates the manifest in-process and writes it. Full end-to-end runs take >1 minute of wall time per simulated minute on software WebGL — that's expected and allowed (`clockSpeedMultiplier` stays `1`).

### Exact commands from a clean checkout

Prerequisites: Node.js **≥ 22** (tested on v22.22; `node tools/record_match.mjs --help` works anywhere), `npm`, `ffmpeg` with `libx264`, and Chrome/Chromium with SwiftShader.

```bash
cd aussies_rules_3d
npm ci
npm run build
```

**Short deterministic smoke (real WebGL 3D, ~3 s of sim, 30 frames at 10 fps):**

```bash
# From aussies_rules_3d/:
node tools/record_match.mjs \
  --record-match /tmp/afl_rec/afl_smoke.mp4 \
  --record-seconds 3 --record-fps 10 \
  --seed 20261030 --record-width 960 --record-height 540 \
  --record-camera broadcast \
  --lod performance \
  --record-contact-sheet --record-frames /tmp/afl_rec/stills

# Validate against shared/acceptance/schema/capture.schema.json (from aussies_rules_3d/ or repo root):
node ../shared/acceptance/validate_capture_manifest.mjs --complete /tmp/afl_rec/afl_smoke.mp4.manifest.json
```

Pass `--chrome /path/to/chrome` (or `CHROME_PATH` env) and `--ffmpeg /path/to/ffmpeg` (or `FFMPEG` env) when Chrome or ffmpeg is not on `PATH`. In this repository's development container, e.g.:

```bash
LD_LIBRARY_PATH=/tmp/al2023/lib HOME=/tmp \
  node tools/record_match.mjs --record-match /tmp/afl_rec/afl_smoke.mp4 \
  --record-seconds 3 --record-fps 10 --record-width 640 --record-height 360 \
  --chrome /tmp/chromium --ffmpeg /tmp/ffbin/ffmpeg
```

**Full documented 60-second Aussie run (opt-in):**

```bash
# Default AFL_SETTINGS quarterSeconds is 1200 s (20:00); 60 s recording stays in Q1 with clock at normal speed.
node tools/record_match.mjs \
  --record-match /tmp/afl_rec_60s/afl_60s.mp4 \
  --record-seconds 60 --record-fps 15 \
  --seed 20261030 --record-width 1280 --record-height 720 \
  --record-camera broadcast \
  --lod high --post off \
  --record-contact-sheet --record-frames /tmp/afl_rec_60s/stills
```

60 simulated seconds at `15 fps` = **3,600 sim ticks**, `ticksPerFrame = 4`, `expectedEncodedFrames = 900`. On SwiftShader with `--lod high` (`--post off` disables the bloom post-stack so SwiftShader doesn't rasterize bloom render targets) expect roughly 20–35 minutes of wall time on a small CI VM (this is why full-minute captures are opt-in, never PR-blocking!). To record faster on software WebGL, use `--lod performance` (shipped performance tier: no shadows, post stack disabled, higher render speed, slightly lighter visuals) and/or `--record-fps 10` (`ticksPerFrame = 6` → 600 captured frames for the full 60 simulated seconds; `durationSeconds` is still `60` and `simulatedMatchSeconds` is still `60`).

### Aussie flags reference (`aussies_rules_3d/tools/record_match.mjs`)

| Flag | Default | Meaning |
|---|---|---|
| `--record-match <mp4>` | required | Output MP4 path (also `<mp4>.manifest.json` sidecar default) |
| `--record-seconds S` | `60` if no `--record-ticks` | Simulated seconds (`targetTicks = round(S*60)`). Mutually exclusive with `--record-ticks` |
| `--record-ticks N` | — | Exact sim ticks (`1/60 s` each). Mutually exclusive with `--record-seconds` |
| `--record-fps N` | `15` | Must be an integer dividing `60` (`ticksPerFrame = 60/N`) |
| `--seed N` | `20261030` | Integer in `[0, 4294967295]` |
| `--record-width W` / `--record-height H` | `1280` / `720` | Even integers (`64..7680` × `64..4320`) — matches even libx264 `yuv420p` dimensions |
| `--record-camera VIEW` (alias `--camera-view`) | `broadcast` | `broadcast`, `wing`, `behind`, `aerial`, `tactical` (shipped `BroadcastCamera` views; fixed policy throughout clip) |
| `--lod quality` | `performance` | Page `?lod=` tier (`performance`, `high`, `ultra`) — presentation only; sim traces unaffected |
| `--post on\|off` | `off` | `off` appends the game's own `?post=0` flag (disables bloom post-stack for software speed); `on` leaves tier default |
| `--record-max-wall-seconds S` | `21600` | Wall-clock safety ceiling during the recording loop (partial abort rc `1`) |
| `--record-max-ticks N` | `10800000` | Config safety ceiling on requested sim ticks (exceeding it is rc `2` config error) |
| `--record-min-free-mb MB` | `64` | Minimum free disk floor in MB (checked per capture frame with `fs.statfsSync`) |
| `--record-wall-delay-ms MS` | `0` | Extra wall delay after each capture frame (for determinism-under-load tests) |
| `--manifest`, `--trace-out`, `--record-event-trace`, `--record-frame-trace` | `<mp4>.*` defaults | Sidecar path overrides |
| `--record-contact-sheet` | off | `<mp4>.contact.jpg` contact sheet via ffmpeg tile filter (`-fps_mode passthrough`) |
| `--record-frames DIR` | off | Extract 8 timestamped PNG stills into `DIR` from the unedited MP4 |
| `--dist DIR` | `aussies_rules_3d/dist` | Built web bundle to serve (must contain `index.html` — build errors fail rc `1` cleanly with manifest, never silent success) |
| `--chrome BIN`, `--ffmpeg BIN` | auto-detect / `ffmpeg` | Explicit browser / ffmpeg binaries (env `CHROME_PATH` and `FFMPEG` also honoured) |

Aussie `--record-match` modes do not modify `?ab=1` alone, `scenario=match` / `AB_MATCH`, `__advanceCapture`, `stepAttract` or `stepMatch` for existing callers. `installMatchRecordingBridge()` is only called inside `boot()` when `ab=1` **and** `recordMatch=1`. `window.__matchRecording` exposes `setup(cfg)`, `advanceFrame()` and `finish()` for the driver; other URL configurations never even create that object.

---

## 4. Tests and CI

### Local smoke tests (run serially — designed for small 2-CPU runners)

```bash
# C (Gaelic Football 3D + Hurling 3D) — 12 config errors, wall & disk ceilings, fps/wall-delay/camera trace invariance:
python3 tools/test_match_recording_c.py \
  --gaelic-bin /tmp/cg_match_recorder/bin/gaelic_football_rlsw \
  --hurling-bin /tmp/cg_match_recorder/bin/hurling_3d_rlsw \
  --ffmpeg ffmpeg --sport all

# C determinism can also be run for one sport only: --sport gaelic or --sport hurling.

# Aussie pure unit tests (SHA-256 vs node:crypto, config errors, 3600-tick fps/wall sim invariance in pure MatchSim,
# source guards, real CLI driver rc=2 zero-file checks and validator CLI checks) — no browser required:
cd aussies_rules_3d && npx vitest run tests/matchRecording.spec.ts && cd ..

# Aussie full browser contract smoke on real Chromium + SwiftShader (ONE Chrome at a time):
# runs 12 config error cases (rc 2, 0 files), wall-ceiling partial failure (rc 1, complete:false),
# and 3 real rendered clips: Run A fps 10, Run B fps 5 + wall delay, Run C 'wing' camera —
# asserting byte-identical simTraceSha256 & eventTraceSha256, 0 duplicate decoded frames,
# 36 on-field players, complete trace lines == simTicks, and real 3D pixel motion over the clip.
cd aussies_rules_3d
node tools/test_match_recording_aussie.mjs --seconds 3 --ffmpeg ffmpeg
```

`test_match_recording_aussie.mjs` accepts `--dist DIR`, `--chrome BIN`, `--ffmpeg BIN`, `--seconds N` (default 3), `--keep` (keep work dir even on pass), and `--artifact-dir DIR` (write and keep all run outputs in `DIR` so CI can upload them directly).

### New GitHub Actions workflow: `.github/workflows/match-recording.yml`

No existing workflows were modified. The new `match-recording.yml` is intentionally scheduled/gated:

- **Pull-request smoke (short, strictly opt-in)**:
  - Trigger: `pull_request` with label **`match-recording`** (events `opened, synchronize, reopened, labeled`, filtered to relevant paths).
  - Without the label, PR jobs are skipped (`if:` check on label) so **normal PRs never wait on software rendering**.
  - Runs C `test_match_recording_c.py` plus a 3s (`fps=10`) recorded MP4 per C game (at 960×540), and Aussie `vitest` unit tests plus `test_match_recording_aussie.mjs --seconds 3 --artifact-dir ...` on real Chromium/SwiftShader (wrapped in `xvfb-run -a` with `xvfb` installed so `ubuntu-latest`'s full `google-chrome` has an X display for CDP window capture).
  - Uploads MP4s, manifests, traces, contact sheets and stills as GitHub artifacts with `if: always()` (`retention-days: 14`).
- **Full 60-second runs (`workflow_dispatch` or weekly `schedule` ONLY)**:
  - `workflow_dispatch` inputs: `capture_seconds` (default `"60"`, records that exact requested simulated duration and validates its manifest with `--complete` — e.g. set `"3"` for a short complete manual run) and `capture_fps` (default `"15"`, must divide 60).
  - `schedule` (`cron: '0 4 * * 0'`, weekly Sunday 04:00 UTC): 60 simulated seconds per sport at `capture_fps=15`.
  - Full-run software-render settings (all three still simulate the full `capture_seconds` — 3,600 ticks at `1.0×` clock by default — never wall-trimmed):
    - C games: `960×540`, `--record-fps "$capture_fps"` (default `15`), `--record-camera broadcast`, `--seed 424242`.
    - Aussie: `960×540`, `--record-fps "$capture_fps"` (default `15`), `--record-camera broadcast --lod high --post on`, `--seed 20261030`, on Chrome SwiftShader via `xvfb-run`.
  - Pinned matrix + baselines (Stage 1, #1030): `shared/acceptance/capture_scenarios.json` pins scenario/camera/seed/variants per sport (C: `fixed-broadcast-side` seed 424242 at 960×540; Aussie: `broadcast-camera-view:broadcast` seed 20261030 at 960×540). Full 60 s report steps pass `--baseline shared/acceptance/pinned_baselines/<sport>-60s.json` and fail the job unless `pinned-scenario` and `sim-trace-determinism` both pass (C games must also pass `visual-review-eligibility`, see §2); visibility/jump screening verdicts remain visible in the report artifacts pending Stage-5 recalibration (see `docs/ISSUE_CHECKLIST.md` §5).
  - Safety ceilings are kept strictly below GitHub's job timeout (`--record-max-wall-seconds 5400` = 90 min vs `timeout-minutes: 120` = 120 min) so a too-slow runner aborts through our own ceiling handler — writing a finalized partial MP4 and an honest `complete:false` manifest before exiting `1` — rather than being hard-killed without a manifest.
  - On full runs the workflow records the requested full simulation duration (never trimming for a wall clock), validates `--complete` manifests, and uploads all outputs (even partial ones on failure, which still fails the job honestly with exit code 1).

---

## 5. Migration notes & retirement of local-only paths (#1030 AC 8)

#1030's baseline observed three 60-second MP4s at `910x512` whose MP4 container reported `30 fps / 1,800 frames` while the Aussie clip contained substantial repeated frames, and noted two pieces of local-only work:

1. **Uncommitted C `--record-match` patch** (`--record-match` options on local desktop builds):
   - **Replaced & committed here** as `shared/sports_core/match_recorder.h` included by `Gaelic_Football_3d/src/main.c` and `Hurling_3d/src/main.c`, built and run deterministically via `tools/build_match_recorder_c.py` on `PLATFORM_MEMORY` (`rlsw`) so it reproduces from a clean checkout without X11/OpenGL hardware. Flags intentionally keep the familiar `--record-match`, `--record-seconds`, `--record-fps`, `--record-width`, `--record-height`, `--seed` names, adding `--record-ticks`, `--record-camera`, `--record-max-wall-seconds`, `--record-max-ticks`, `--record-min-free-mb`, `--record-wall-delay-ms` and explicit sidecar paths. Old habits of reporting container `30 fps` when rendering fewer unique frames are retired: MP4 is encoded at `--record-fps` (default 15) with `expectedEncodedFrames` frames, `decodedFrames` verified via `ffmpeg`, and `uniqueFrames`/`duplicateFrames`/`uniqueCadenceFps` measured from decoded pixels.
2. **Local uncommitted Aussie capture-limit change** (raising a hard limit in an Aussie capture tool so a 1-minute run fits):
   - The old committed `aussies_rules_3d/tools/video/capture.ts` + `tools/video/export_match.mjs` + `tools/video/render_tactical.py` are **explicitly retired for #1030 match-recording evidence** (their files are left untouched so existing non-evidence scripts never break, but they are **not** a match evidence path):
     - `capture.ts` steers the human-controlled player with `scriptedIntent()` which calls **`Math.random()`** (non-deterministic even for a fixed seed), uses custom 5-minute (`quarterSeconds = 300`) quarters, and `export_match.mjs` **searches for the most eventful seed** — all contrary to deterministic fixed-seed AI-vs-AI baselines.
     - It exports telemetry JSON (`match_frames.json`, committed sample ~9 MB), which `render_tactical.py` turns into a 2D PIL tactical drawing — **not** the 3D rendered game. (And the accompanying uncommitted local limit change from the baseline is unrecoverable from git and is **not guessed**.)
   - **Replacement:** `aussies_rules_3d/tools/record_match.mjs` (browser WebGL `MatchSim` with `attract=true`, `controlledId = -1` before `start()`, `emptyHumanIntent()`, shipped `AFL_SETTINGS` 20-minute quarter clock length, fixed seed, no `Math.random`). Requested duration is expressed via `--record-seconds` or `--record-ticks` with a generous configurable `--record-max-ticks` safety ceiling (default `10,800,000` ticks = 50 hours of sim) — so a 1-minute capture (3,600 ticks) or full match is never blocked by an arbitrary 10–30s cap. `locked` A/B capture scripts (`tools/capture_budget.cjs`, `capture_presentation.cjs`, `capture_viewport.cjs`, `ci_capture.cjs`) are untouched and keep their original behaviour for A/B visual tests.
3. **Baseline files not in repository:** the baseline observations in #1030 came from user-supplied recordings (reported `910x512` clips and `IMG_0384`/`IMG_0385`/`IMG_0386` references outside the repository). Those image/video files do not exist in this repo and are not claimed or fabricated as artifacts here — everything produced by the commands above is newly generated from your checkout with fresh SHA-256 hashes recorded in its manifest.

---

## 6. Human review boundary (#708)

Recording and smoke tests establish **reproducible capture and machine-checkable manifests only**. They do **not** close or replace human visual review of Gaelic/Hurling/Aussie presentation or real-device GPU evidence:

- `humanReview` is always `"pending"`.
- `humanReviewApproved` (and `human_visual_approval`) is always `false` and is rejected as `true` by the validator.
- Never gate threshold changes on simulation speed or wall-time ceilings to make recordings look "on time".
