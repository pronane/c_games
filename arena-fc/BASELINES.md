# Arena FC baselines (versioned)

**Version 1, 29 Nov 2026, main at `2b21b5d`.** This is the measured reference that CI compares every PR against. Update it, and bump the version, when a baseline intentionally moves.

## How each baseline is produced

All of these run on every PR in `.github/workflows/arena-fc-quality.yml`. The same benchmark code is built for the PR and for its base, so only the game differs.

| What | Command (from `arena-fc/`) | Fixed configuration |
|---|---|---|
| Performance | `dotnet run -c Release --project Tests/Benchmarks -- perf --out perf.json --reps 5` | 11v11, 3 seeds × 3,600 ticks; CPU time, median of runs; base and head alternate on one runner |
| Gameplay | `dotnet run -c Release --project Tests/Benchmarks -- gameplay --out gameplay.json --matches 64` | 11v11, seeds 4100–4163, 90 minutes at real time (TimeSpeed 1) |
| Ball physics and dribbling | written into `gameplay.json` (`ball_physics`, `dribble`) | ramp roll from 3.43 m/s; stops from 5, 10 and 20 m/s; skid from 10 m/s; first match's carries above 5.5 m/s |
| Graphics | `GODOT=... bash Tools/graphics_shots.sh OUT opengl3`, then `python3 Tools/graphics_benchmark.py measure --shots OUT --glb Data/models/soccer_player.glb --out graphics.json` | seed 2026; broadcast and shoulder shots staged at kick-off (`--freeze-sim`); player and face close-ups |
| Recording | Godot movie maker, 600 frames at 30 fps, 1280×720 | 11v11, seed 2026, AI vs AI |
| Unit realism gate | `dotnet run --project Tests/MatchCoreTests.csproj -c Release` | 16 seeds (101–116); pressure and tackle-rate checks over 16 seeds (2026–2041) |

Comparisons:
- Performance and gameplay: `Tools/compare_benchmarks.py`, with bands and tolerances in `Tools/benchmark_targets.json`.
- Graphics: `Tools/graphics_benchmark.py compare`, with `Tools/graphics_targets.json`.

**Tolerances.**
- **Gameplay:** 3 standard errors of a 64-vs-64 difference (0.53 × the per-match sd measured on main), so seed noise alone fails about 1 stat in 300.
- **Performance:** at most 10% slower than the base, measured on the same runner. Runner noise is about ±1%.
- **Graphics:** 10–15% on image metrics. Two renders of a staged shot differ by under 1%. Image metrics aren't compared when a shot's camera moved.

## Reference hardware

| Where | Hardware | Renderer |
|---|---|---|
| CI | GitHub `ubuntu-latest`, 4 vCPU, no GPU | GL compatibility on llvmpipe (the mobile and web renderer) |
| GPU, on demand (#403) | RunPod RTX 3090 (24 GB), driver 580.65 | Forward+, auto tier Ultra |

No frame-time budget is claimed for consumer hardware until it has been measured on a named device.

## Version 1 numbers

### Performance (GitHub runner)

| Measure | Value |
|---|---|
| Match simulation | 11.9–13.2 µs per tick (11v11) |
| Motion matching | 2.8–3.4 ms per frame for 22 players |
| Rig pose | 1.8 ms per frame |

### Gameplay (64 matches at real time, per 90 minutes, both teams)

| Stat | Main | sd per match | Real football |
|---|---|---|---|
| Goals | 10.7 | 3.4 | 2–3.5 |
| Shots | 139.2 | 19.1 | 20–30 |
| On target | 76.4 | 15.3 | 7–11 |
| xG | 15.4 | 3.6 | 2.2–3.4 |
| Passes | 1,711 | 50 | 700–1,100 |
| Tackles | 1,003 | 47 | 25–45 |
| Fouls | 51.9 | 6.1 | 16–26 |
| Cards | 21.8 | 2.9 | 2–5 |
| Corners | 16.0 | 5.0 | 8–12 |
| Offsides | 21.8 | 5.3 | 2–6 |
| Out of play | 153.6 | 15.1 | ~65 (estimate) |
| Home possession | 48.9% | 1.9 | 40–60% |

Animation (first match): ball-contact timing error 0.02 frames; planted-foot slide 0.12 m/s.

**Known gap:** the game is about 2–3× too frantic, and tackles are about 22× real football. The pace target is FC 25's pace per real minute, measured from reference footage (#351, #402). The old 8-match benchmark on the 15× clock simulated 6 minutes of football; its numbers (0.9 goals, 111 passes) are not comparable.

### Graphics (CI, GL compatibility)

| Measure | Value | FC-class (estimate) |
|---|---|---|
| Triangles per player (LOD0) | 44,686 | 40,000 |
| Skeleton joints | 18 | 80+ |
| Facial blend shapes | 0 | 50+ |
| Materials with normal or roughness maps | 0% | 100% |
| Kit materials with textures | 0% | 100% |
| Skin texture size | 1024 px | 2048 px |
| Distinct faces | 9 | 100+ |
| Staged broadcast shot, median player height | 2.6% of frame | ~8% |

Forward+ on the RTX 3090 (28 Nov): grass brightness 52 against 96 on GL, colourfulness 36 against 62. Exposure and tonemapping need tuning per tier (#368).

## History
- **v1 (29 Nov 2026).** Real-time 64-match gameplay benchmark (#410); staged graphics shots, with camera-aware comparison (#466); ball and dribble checks arrive with #401 and #349.
- **Before:**
  - #397 fixed #271's simulation (3.4× slower) and rig (6.5× slower) regressions, with bit-identical results.
  - #399 added the benchmarks.
  - #400 added the graphics benchmark.
