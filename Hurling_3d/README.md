# Hurling 3D

A playable 3D hurling prototype built with C and raylib. The game uses a 15-player side, a regulation-sized pitch, the supplied rigged hurler/helmet/hurley models, a 7.3 cm sliotar, and hurling-specific striking and scoring.

## Build and run

- Windows/MSYS2 UCRT64: install `mingw-w64-ucrt-x86_64-gcc`, `mingw-w64-ucrt-x86_64-raylib`, and `mingw-w64-ucrt-x86_64-glfw`, then run `build_release.bat`. `build_release.bat build` links and exits without opening a window. The link line is `-lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lwinhttp -static-libgcc` with `-ffp-contract=off` and without `-ffast-math`.
- Other platforms: `make`, or `make test` for the rules-engine tests. Set `RAYLIB_DIR` if raylib is not in the compiler's default paths.
- `--sim-hash [ticks]` (default 180, cap 3600) runs that many 60 Hz steps from seed `0x827` and prints `game_state_hash` lines. It does not open a window.
- `--bench [frames]` runs an AI-vs-AI timing pass and needs a display.

## CI matrix

Workflow `.github/workflows/gaa-windows.yml` covers this game and Gaelic Football 3D. It does not build Arena FC.

| Row | Toolchain | Raylib | What must pass |
| --- | --- | --- | --- |
| Windows source | MSYS2 UCRT64 gcc | 5.5, vendored `TurboTumble64/deps/raylib-5.5`, external GLFW | `make`, `make test`, `make test-motion-model`, `--sim-hash` |
| Windows source | MSYS2 UCRT64 gcc | 6.2 (tag `6.2`), external GLFW | `make`, `make test`, `--sim-hash` |
| Windows pacman | MSYS2 UCRT64 gcc | `mingw-w64-ucrt-x86_64-raylib` (the job records the resolved version) | `build_release.bat build`. The artifact zip holds the exe, the DLLs it loads, `assets/`, `build_release.bat` and a version file. The log reports the zip size. |
| Linux | ubuntu gcc | vendored 5.5, plus a 6.2 compile | frontend link, `make core-tests`, `--sim-hash`, a short xvfb `--bench` |

`game_state_hash` lines from the seeded fixed-step conformance run (seed `0x822`) and from `--sim-hash` are compared between Linux and Windows. Any drift fails the run.

A 5.5-only field such as `model.boneCount` fails the 6.2 row. `UpdateModelAnimationEx` fails the 5.5 row, because that row compiles the integer `UpdateModelAnimation` path instead. `make test-motion-model` stays on the 5.5 row: it links the vendored raylib 5.5 animation loader.

## Hurling rules represented

- A goal is 3 points and a point over the crossbar is 1 point. There is no two-point arc.
- A player may carry the sliotar in the hand for at most four steps, then must play it or balance it on the hurley.
- Players can strike the sliotar with the hurley, hand-pass it with a striking action (not throw it), catch it in flight, or lift it from the ground with the hurley.
- A hand-pass can score a point over the bar but cannot score a goal.
- Restarts include puck-outs, frees, sideline cuts, 65-metre frees, and penalties. A puck-out must reach 20 metres before a teammate can play it.
- The team taking a long puck-out may claim a mark on an eligible clean catch.
- Legal defensive actions include a shoulder challenge and hooking/blocking with the hurley; fouls, cards, and penalties are handled by the match engine.
- Every player model includes a helmet with faceguard and a hurley. The sliotar model has a raised seam.

This is a playable simulation, not a certified rules implementation. Competition-specific playing time, substitution, disciplinary, and local-rule variations may differ; the official rule book takes precedence.

## Controls

Move with WASD or the left stick. Sprint with Shift/right trigger. Aim and strike with the strike button; use the pass button for a hand-pass, the lift button to pick the sliotar, and the tackle button to challenge. Press `H` to show the in-game controls.

## Assets and sources

The generated hurler models and animation clips are in `assets/` (`hurler_home.glb`, `hurler_away.glb`, `sliotar.glb`, `clips.json`); regenerate them with `python tools/gen_hurling_assets.py assets --sheet` (requires NumPy and Pillow).
Sprite Forge also maintains the hurling game pack (`sprite_forge/game_packs/hurling.json`), Meshy prompts, and owned clips (`sprite_forge/motion_library_owned/mz_hurling_*.json`), exported into `shared/arena_motion/manifests/hurling.manifest.json`.
The simulation and frontend link against `shared/sports_core/` (`SPORTS_ID_HURLING` field contract, ball flight, H-post/crossbar rebound, goalkeeper positioning/saves) via `src/shared_adapter.{h,c}` and `shared/arena_motion/` via `src/motion_bridge.{h,c}`.
Headless two-bone IK, inertial hip smoothing, and paired hurley-sliotar contact checks run via `make test-motion-model`; shared performance budgets and the CI/real-device evidence contract live in `shared/arena_motion/budget_targets.json` and `docs/architecture/CI_EVIDENCE_CONTRACT.md`.


Rules reference: [GAA Official Guide Part 2 — Playing Rules](https://www.gaa.ie/the-gaa/rules-regulations) and the [GAA Coaching & Games Development rules resources](https://learning.gaa.ie/CoachingResources).
