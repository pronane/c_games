# Hurling 3D

A playable 3D hurling prototype built with C and raylib. The game uses a 15-player side, a regulation-sized pitch, the supplied rigged hurler/helmet/hurley models, a 7.3 cm sliotar, and hurling-specific striking and scoring.

## Build and run

- Windows/MSYS2 UCRT64: install `mingw-w64-ucrt-x86_64-gcc`, `mingw-w64-ucrt-x86_64-raylib`, and `mingw-w64-ucrt-x86_64-glfw`, then run `build_release.bat`. Use `build_release.bat build` or set `BUILD_ONLY=1` to link without opening a window.
- Other platforms: `make`, or `make test` for the rules-engine tests. Set `RAYLIB_DIR` if raylib is not in the compiler's default paths.
- Desktop release archives: on Windows run `package_windows.bat`; on Linux x86_64 run `sh package_linux.sh`. The scripts build, stage runtime content, resolve/package non-system libraries, write source/version metadata and SHA-256 files, then run the extracted-package headless smoke check. See [`docs/DESKTOP_RELEASE.md`](docs/DESKTOP_RELEASE.md) for runtime requirements, install/run/uninstall guidance, asset footprint and limitations.
- `--sim-hash [ticks]` (default 180, cap 3600) runs that many 60 Hz steps from seed `0x827` and prints `game_state_hash` lines. It does not open a window.
- `--bench [frames]` runs an AI-vs-AI timing pass and needs a display.

### Full-match visual capture (Linux/macOS)

Build the game, install `ffmpeg`, then run from `Hurling_3d/`:

```sh
./hurling_3d --record-match build/sim/hurling_full_match.mp4 --capture-seed 20261204 --tier broadcast --weather day
```

This records a fixed 70-minute regulation AI-vs-AI fixture at 30 fps (no extra time, no audio). It writes a `.trace.jsonl` sidecar with one state-hash/score checkpoint per displayed match minute and the corresponding MP4 frame index, plus a `.manifest.json` that reports capture completeness while leaving human visual approval `false`/`pending`. The MP4 and sidecars are review inputs, not an automated visual verdict; use `FULL_MATCH_VISUAL_REVIEW.md` and save the completed human record separately. Keep captures under ignored `build/` output; do not commit footage by default. The mode requires a working graphics display and `ffmpeg`; capture cannot be validated in a headless environment without them.

## Supported build matrix (#827)

CI (`gaa-windows.yml`) builds and tests every PR on `windows-latest` (MSYS2
UCRT64) against **raylib 5.5** (bundled with TurboTumble64) and **raylib 6.2**
(source tag `6.2`, commit `02566453880e06bec97f5b8160fa6fe1e98397ca`), side by
side with a Linux reference:

| row | toolchain | raylib | checked |
| --- | --- | --- | --- |
| windows-5.5 | MSYS2 UCRT64 gcc | 5.5 (bundled source) | make, make test, make test-motion-model, --bench smoke, build-only bat interface, seeded AI A/B, fixed-step and --sim-hash state hashes |
| windows-6.2 | MSYS2 UCRT64 gcc | 6.2 (pinned tag and commit, source) | same |
| linux (reference) | ubuntu-26.04 gcc | bundled 5.5 and pinned 6.2 | seeded AI A/B, fixed-step and --sim-hash state hashes, xvfb --bench smoke |

- Seeded `game_state_hash` lines from `ai_match_ab` are emitted on every row
  and compared Windows-vs-Linux (both built with `-ffp-contract=off`); the
  compare job fails on drift in any row. The lines are stdout-only - the
  pinned report goldens are untouched.
- Fixed-step conformance and headless `--sim-hash` lines are collected separately
  and compared byte-for-byte between Linux and every Windows raylib row. The
  Linux job also checks that its 5.5 and pinned 6.2 `--sim-hash` rows agree.
- Cross-platform comparison policy (documented): every row - `rule`,
  `learned` and `hybrid` - and its state hash is byte-exact on every platform,
  compiler and libm, and fails on drift. The hybrid confidence gate consumes
  raw float features that used to include libm transcendentals, which are not
  bit-portable (glibc vs msvcrt, glibc release to release); #989 replaced them
  with the deterministic kernels `am_expf/am_sinf/am_cosf` in
  `shared/arena_motion/arena_motion.c` (double-only arithmetic, pinned bit
  patterns in `shared/arena_motion/tests/test_portable_math.c`, built with
  `-ffp-contract=off`). No per-mode tolerance remains. Same seed on the same
  platform stays run-to-run identical.

- Version differences go through the `RAYLIB_VERSION_MAJOR >= 6` guards
  (`UpdateModelAnimationEx`, `DrawModelWiresEx`); each row exercises its own
  path, and a deliberately version-broken call fails exactly the row it
  breaks (demonstrated on the PR that introduced this matrix).
- The headless bench forces mesa's software renderer to `GALLIUM_DRIVER=softpipe`:
  llvmpipe corrupts process teardown after `glGenerateMipmap` on large textures
  (the process exits 87 at `CloseWindow`), a driver bug invisible on real GPUs.
- Each row uploads a release-candidate zip: the exe, its DLLs, `assets/` and
  `build_release.bat`, its recursive runtime DLL list, and version records, with
  the size reported in the job summary. CI alternates `BUILD_ONLY=1` and the
  `build` argument; a normal local invocation still builds and launches.

## Active review queue

`REVIEW_TRACKER.md` is the central list of pending user/human reviews, source requirements, and environment blockers. It links the browser-preview review, scan intake gate, motion-authenticity work, asset rights, full-match acceptance, and the related Aussie rules guernsey review. The scan preflight is read-only: `python3 tools/photogrammetry_preflight.py`; intake requirements are in `PHOTOGRAMMETRY_INTAKE.md`.

A browser-based squad/kit/pose preview is available separately from the Raylib renderer:

```sh
cd tools/kit-preview
npm install
npm run dev -- --host 0.0.0.0
```

It displays the checked-in GLB, authored clips, kit maps, and pattern controls. It is a Three.js PBR approximation, not game-renderer or full-match acceptance.

## Hurling rules represented

Compared with real matches, by the numbers, in [`REAL_MATCH_STATS.md`](REAL_MATCH_STATS.md) (`make match-stats`).

Checked rule by rule against the GAA Official Guide in [`RULES_AUDIT.md`](RULES_AUDIT.md), which also lists what differs.

- A goal is 3 points and a point over the crossbar is 1 point. There is no two-point arc.
- A player may carry the sliotar in the hand for at most four steps, then must play it or balance it on the hurley.
- Players can strike the sliotar with the hurley, hand-pass it with a striking action (not throw it), catch it in flight, or lift it from the ground with the hurley.
- A player in possession cannot score with the hand, over the bar or under it: it is a free out.
- Restarts include puck-outs, frees, sideline cuts, 65-metre frees, and penalties. A puck-out is struck from inside the small rectangle and must go 13 metres before a teammate can play it. Everyone stands 20 metres from a free and 13 from a sideline cut. A free is always struck.
- There is no mark. A clean catch from a puck-out is played on.
- Legal defensive actions include a shoulder challenge and hooking/blocking with the hurley; fouls, cards, and penalties are handled by the match engine. A black card is only for denying a goal chance.
- Every player model includes a helmet with faceguard and a hurley. The sliotar model has a raised seam: `assets/sliotar.glb`, generated by `tools/build_sliotar.py` at the size the game plays it (`GAME_BALL_REST`) and measured by `shared/sports_capture/ball_assets.py`. If the file is missing the game falls back to a plain sphere and says so in the log.

  The camera is also directed on events (#705): `shared/sports_core/broadcast_director.c` decides which shot an event earns — behind the posts for a goal, the referee for a card, the goal line for a point, tight on the player for a high catch — and `updateCamera` puts the camera there as a hard cut. It is on by default for an AI-vs-AI match and off in a played one; `F8` toggles it. `./hurling_3d --shot-director build/director-shots` photographs one frame per shot, and the policy, its rules and its limits are written down in `shared/sports_core/BROADCAST.md`.

  Instant replays carry their own presentation (#705): three angles with an automatic cut every 1.8 s, slow motion at x1 / x0.5 / x0.25 opening at half speed, `R` to change speed, `V` to pick the next angle (which takes the angle off the automatic cut), `B` to hand it back, `Space` to skip. `./hurling_3d --shot-replay build/replay-shots` photographs each angle and the quarter-speed case.

  Goals, points, cards and substitutions raise a lower-third card naming the player (#705): it slides in, holds for three seconds and leaves, and a later card takes the screen rather than queueing behind it. `./hurling_3d --shot-lower build/lower-shots` photographs one mid-slide, one settled, and a card taken over by the next event.

  Every restart is named before the ball is struck (#705): puck-out, free, 65, sideline, penalty and throw-in each get a caption with the taker, held for as long as the game's own restart delay and never longer - the caption reads the restart state and never gates it. `./hurling_3d --shot-setpiece build/setpiece-shots` photographs all six.

  Half-time and full-time are sequences, not blocks of text (#705): six lines arrive one after another over a dimmed pitch, the headline is computed from the score ("Cork lead by 2 points"), and the sequence clears itself while the permanent summary panel stays for reading the cards. `./hurling_3d --shot-breaks build/break-shots` photographs a break mid-arrival and complete.

  `./hurling_3d --broadcast-demo` plays a real match with the director cutting and the overlays on, which is what the continuous-passage video is recorded from.

  To look at the ball: `./hurling_3d --shot-ball build/sliotar-shots` parks the ball at the centre spot, puts a 24° lens 0.38 m from it, turns the seam to four angles and writes `shot-000.png` … `shot-003.png` through the game's own renderer (post, lighting, shadows). At a hurling camera's distance the ball is nine pixels, so this is the only view in which the seam can be judged at all; the numbers behind that claim are in `shared/sports_capture/ball_assets.py`.

This is a playable simulation, not a certified rules implementation. Competition-specific playing time, substitution, disciplinary, and local-rule variations may differ; the official rule book takes precedence.

## Match settings: difficulty tiers & assist profiles (#825)

The pre-match **MATCH SETTINGS** screen (main menu -> MATCH SETTINGS) is fully
operable with keyboard **or the EasySMX pad alone**: D-pad / left stick moves
the rows, Left/Right changes values, A / Enter / B / Esc backs out. The values
echo on the pause screen and in the full-time match summary, and they are saved
with the season file. Match length, referee strictness, the camera preset and
the hurling-only hook/block assist live on the same screen (Hurling has no
wind, so the shared settings struct's wind field is not shown here).

### Difficulty tiers

The tier scales **CPU decisions only** - reaction time, tackle commit delay,
pass/shot error, pressing budget and stamina drain. Rules and physics never
change: `check_no_rule_leakage.py` fails if a difficulty identifier reaches a
rules or physics source, and the scripted-flight fixture in
`tests/difficulty_tier_tests.c` hashes identically across tiers with the CPU
deciding nothing.

| tier | what it does |
|---|---|
| `rookie` | CPU reacts ~35% later, commits tackles ~40% slower, makes ~50% more pass/shot error, presses on a ~55% budget, tires ~15% sooner |
| `club` | middle ground: ~15% later reactions, ~20% slower commits, ~25% more error, ~80% pressing, ~5% sooner tiring |
| `afl` | the identity multiplier - exactly today's behaviour. The default tier is never tuned |

Measured margin (`make difficulty-tests`, 100 seeded CPU-vs-CPU matches per
pair, seeds alternating home/away): the harder tier wins at least 55 of 100 and
outscores on average - recent runs landed at 91/92/70 of 100, with scorelines
and foul counts printed per pair.

### Assist profiles

Player aids only - the CPU, the rules and the physics are unaffected.

| profile | assisted-pass re-aim | support runs + goal-side marking | aim cone + landing rings | auto hook/block duel |
|---|---|---|---|---|
| **Arcade** | Assisted | on | on | on |
| **Standard** (default = today) | Assisted | on | on | off |
| **Simulation** | Manual | off | off | off |

No profile makes a shot certain. A point attempt can drift wide, by the same odds as the computer's: about nine in ten
are between the posts from 20 m, six in ten from 35 m and four in ten from 55 m, and fewer with a man on you. Frees are
truer. A low, driven shot at goal goes where you aim it.

The auto hook/block duel (Hurling-only) auto-attempts the legal hurley duel
when a striker winds up in range; the manual tackle button is unchanged. It is
also available as an additive toggle on the settings screen whatever the
profile. The F5 pass-assist quick toggle still works mid-match and refines the
profile's choice.

## Controls

Move with WASD or the left stick. Sprint with Shift/right trigger. Aim and strike with the strike button; use the pass button for a hand-pass, the lift button to pick the sliotar, and the tackle button to challenge. Press `H` to show the in-game controls.
The resizable desktop window starts windowed at 1280x720; press `F11` to toggle fullscreen and use normal desktop controls to resize it.

## Controller calibration, remapping and haptics (#826)

Everything below lives in **MATCH SETTINGS** (menu) and works with the pad alone
(D-pad + A/B). Settings are saved **per pad GUID** to `pad_settings.txt` (next to
the save file), so each controller keeps its own profile across restarts.

- **Rumble** (off switch) and **Rumble intensity** (master slider 0-100%): the
  master slider scales every event. **TEST RUMBLE** fires the goal event from
  the page so you can verify the pad before playing. The event table is data
  (strike scaled by power, mistimed swing / spilled catch, tackles and being
  tackled, goal / point, referee whistle, low stamina) — the backend uses raylib
  `SetGamepadVibration` where supported and is a silent no-op otherwise.
  Unsupported capabilities degrade silently; nothing errors.
- **PAD CALIBRATION**: per-stick deadzone / outer-ring and trigger threshold,
  with a live raw -> processed test readout. EasySMX X-mode (triggers on axes
  4/5) and D-mode (10/9) are covered by unit-test fixtures in
  `shared/gaa/tests/pad_common_tests.c`.
- **BUTTON REMAP**: any action to any button. Choosing an input that is already
  bound **swaps** the two actions, so conflicts cannot strand an input. **RESET
  TO DEFAULTS** restores the shipped layout.

Known limitation: the analog sticks stay movement / camera and cannot be
remapped. Latency is unchanged: input is polled and consumed in the same frame
(bench numbers in the #826 PRs).

## Frame-time governor and bench reports (#828)

The games keep a **30 fps floor**: a presentation-only governor watches frame
times (120-frame p95 + EMA) and steps a quality ladder down when p95 exceeds
33.3 ms and back up when it drops below 22 ms, with at least 10 s between any
two changes. The ladder degrades in order: shadow resolution -> blob/planar
shadows -> crowd and LOD distances -> character skin mode (probed for 90
frames, keeping whichever measured faster) -> post-processing off -> render
scale. It never touches the sim (proven by the sim-hash guard test: governor
on == off).

- Active in interactive play. **Off switch**: `--gov-off`. **Manual override**:
  `--gov-pin N` (pin a ladder step) or the F2 quality cycle (a manually chosen
  tier disables the governor). Screenshot and `--bench` runs keep fixed
  quality for determinism unless `--gov-on` forces the governor.
- Every change is logged (`GOVERNOR: step ...` in the log).
- `--bench-report` (optionally with `--bench N`) prints a per-stage
  p50/p95/max table (frame, update, skin, world, hud, swap) plus a
  CI-parsable `BENCH_REPORT` line with the device, GL driver string, raylib
  version, resolution, tier, skin mode and governor state. Numbers quoted
  anywhere must cite device + command + commit; software-GL (SwiftShader)
  numbers are labelled as such and never presented as device numbers.

The delivery route to the NVIDIA Shield and the render budget table live in
`docs/architecture/decisions/SHIELD_DELIVERY.md`.

## Assets and sources

The procedurally generated hurler models and animation clips are in `assets/` (`hurler_home.glb`, `hurler_away.glb`, `hurler_squad.glb`, `sliotar.glb`, `clips.json`); regenerate the base rig/clips with `python tools/gen_hurling_assets.py assets --sheet` (requires NumPy and Pillow), the skeleton, clips and kit textures of the squad come from `python tools/gen_hurler_squad.py` (standard library), and the players themselves from `python tools/build_meshy_squad.py`, which fits the six generated hurlers stored in Sprite Forge to that skeleton (needs the Sprite Forge packages). After rebuilding, refresh the motion sidecar with `python ../sprite_forge/forge.py motion-sidecar assets/hurler_squad.glb --profile hurling`: the game refuses a sidecar whose model hash is stale, and contact timing then changes. None of these are photogrammetry; there are no rights-cleared scan sources or scan-to-mesh pipeline in this repository. See `ASSET_PROVENANCE.md` and `ASSET_DETAIL_REVIEW.md` for evidence and limitations.
Sprite Forge also maintains the hurling game pack (`sprite_forge/game_packs/hurling.json`), Meshy prompts, and owned clips (`sprite_forge/motion_library_owned/mz_hurling_*.json`), exported into `shared/arena_motion/manifests/hurling.manifest.json`.
The simulation and frontend link against `shared/sports_core/` (`SPORTS_ID_HURLING` field contract, ball flight, H-post/crossbar rebound, goalkeeper positioning/saves) via `src/shared_adapter.{h,c}` and `shared/arena_motion/` via `src/motion_bridge.{h,c}`.
Headless two-bone IK, inertial hip smoothing, and paired hurley-sliotar contact checks run via `make test-motion-model`; shared performance budgets and the CI/real-device evidence contract live in `shared/arena_motion/budget_targets.json` and `docs/architecture/CI_EVIDENCE_CONTRACT.md`. For matched runtime LOD/per-tier measurements, see `LOD_BENCHMARKS.md` (`--bench` reports visible player-model counts and drawn triangles by actual LOD). Automatic highlight replay policy and its visual acceptance limits are documented in `BROADCAST_PRESENTATION.md`. Asset origins, generation scripts, integrity hashes, and unresolved rights review are tracked in `ASSET_PROVENANCE.md` and `ASSET_PROVENANCE.json` (`make test` checks the inventory). The player can invent a club (name, colours, jersey) from the MY CLUB menu and play the championship with it; see `CLUB_PROFILES.md`.


Rules reference: [GAA Official Guide Part 2 — Playing Rules](https://www.gaa.ie/the-gaa/rules-regulations) and the [GAA Coaching & Games Development rules resources](https://learning.gaa.ie/CoachingResources).

## Deterministic AI-vs-AI match recording (#1030)

`src/main.c` includes the shared `--record-match` recorder (`shared/sports_core/match_recorder.h`), built for headless software rendering with `tools/build_match_recorder_c.py` (`PLATFORM_MEMORY` / `rlsw` raylib 6.2). It records AI-vs-AI on the real match loop for the requested simulation seconds/ticks at the requested capture fps (`fps` must divide 60) without changing game clock speed, and writes the continuous unedited MP4 plus a JSON manifest (sim seconds vs encoded FPS vs unique frame cadence, traces, asset hashes, `humanReview: "pending"`).

```bash
# From repo root:
python3 tools/build_match_recorder_c.py --work-dir /tmp/cg_match_recorder --ffmpeg ffmpeg
# From Hurling_3d/ (assets and git metadata resolve from here):
cd Hurling_3d
FFMPEG=ffmpeg /tmp/cg_match_recorder/bin/hurling_3d_rlsw \
  --record-match /tmp/hu_match.mp4 \
  --record-seconds 60 --record-fps 15 \
  --record-width 1280 --record-height 720 \
  --seed 20261030 --record-camera legacy \
  --record-contact-sheet --record-frames /tmp/hu_stills
```

Contract tests: `python3 tools/test_match_recording_c.py --sport hurling` (with `--hurling-bin` path). Full reference: [`docs/MATCH_RECORDING.md`](../docs/MATCH_RECORDING.md).

To judge technique rather than shape, put the camera beside the play: `GF_CLOSEUP=1` follows the man on the ball at body size, `GF_CLOSEUP=24.7-25.6` renders only those seconds of the half (the rest is empty sky, so a strike late in a match takes seconds to reach), `GF_CLOSEUP=24.7-25.6/180` looks from the far side, and a last `/0` or `/1` stays on that side's goalkeeper. It is the same seeded match; only the camera moves.

Close-up stills of the skills themselves: `./hurling_3d --shot-technique build/technique-shots` poses ground strike, overhead strike, lift, solo, hook and block at wind-up, contact and recovery, from the side, front and three-quarter, and writes `technique-*.png` into that directory. The same run then plays each skill through and writes `technique-run-*.png` for a continuous contact sheet. Software-rendered frames are review material, not GPU performance evidence.
