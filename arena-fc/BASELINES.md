# Arena FC baselines (versioned)

**Version 1, 29 Nov 2026, main at `2b21b5d`.** This is the measured reference that CI compares every PR against. Update it, and bump the version, when a baseline intentionally moves.

## How each baseline is produced

All of these run on every PR in `.github/workflows/arena-fc-quality.yml`. The same benchmark code is built for the PR and for its base, so only the game differs.

| What | Command (from `arena-fc/`) | Fixed configuration |
|---|---|---|
| Performance | `dotnet run -c Release --project Tests/Benchmarks -- perf --out perf.json --reps 5` | 11v11, 3 seeds × 3,600 ticks; CPU time, fastest of five processes a side after warm-up; base and head alternate on one runner |
| Gameplay | `dotnet run -c Release --project Tests/Benchmarks -- gameplay --out gameplay.json --matches 64` | 11v11, seeds 4100–4163, full matches at FC 25's clock (TimeSpeed 7.5: 6-minute halves, 12 real minutes), judged as per-match totals against FC 25 ranges (v2) |
| Gameplay, real-football pace | `dotnet run -c Release --project Tests/Benchmarks -- gameplay --profile real --out gameplay_real.json --matches 64` | same seeds, full 90-minute matches at real time (TimeSpeed 1) with real-football movement (`PaceProfile.RealFootball`), judged against the real-football ranges (`gameplay_real`) |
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

## Version 2 numbers (30 Nov 2026, #348)
The yardstick changed (owner): **FC 25 per match**, not real football per real minute. Matches run at FC 25's clock and the players at FC 25's pace (`PaceProfile.Fc25`), measured from the owner's FC 25 reference footage: mean 3.4 m/s, above 7 m/s 8% of the time. The ranges are **provisional** typical FC 25 totals for 6-minute halves against World Class AI; they get tightened from FC 25 Match Facts screenshots.

| stat | FC 25 range (provisional) | Arena FC v2 | tolerance |
|---|---|---|---|
| goals | 2–5 | 1.30 | 0.64 |
| shots | 16–28 | 12.97 | 2.2 |
| shots on target | 7–14 | 5.72 | 1.3 |
| xG | 2.0–4.0 | 1.59 | 0.37 |
| passes | 200–320 | 242.2 | 6.7 |
| tackles | 8–24 | 3.84 | 1.1 |
| fouls | 2–8 | 2.88 | 0.85 |
| cards | 0–2 | 0.09 | 0.3 |
| corners | 3–8 | 0.88 | 0.48 |
| offsides | 0–3 | 5.17 | 0.9 |
| home possession % | 40–60 | 46.5 | 2.3 |
| out of play | 18–34 | 17.2 | 2.2 |

Tolerance = 0.53 × the per-match standard deviation over 64 matches at TimeSpeed 7.5 (three standard errors of a difference).

**By this yardstick:** passes, fouls, cards and possession are in range. Arena FC is **short of chances** (goals, shots, corners) and has **too many offsides**, so those are the next targets.

## Version 3 numbers (30 Nov 2026): pace profiles side by side
Owner decision: keep FC 25 as the default and keep the original real-football pace as its own profile, each judged against its own yardstick. An eFootball 25 profile joins when its reference footage is measured. The game menu has a **Game pace** choice (FC 25 / Real football), saved with the settings.

CI runs both profiles for base and head. FC 25 numbers and ranges are as in v2. The real-football profile uses the v1 bands and tolerances (`gameplay_real` in `Tools/benchmark_targets.json`):

| stat | real football | Arena FC, real pace | tolerance |
|---|---|---|---|
| goals | 2–3.5 | 9.0 | 1.8 |
| shots | 20–30 | 91.8 | 10.1 |
| shots on target | 7–11 | 40.6 | 8.1 |
| xG | 2.2–3.4 | 10.4 | 1.9 |
| passes | 700–1100 | 1861 | 26.5 |
| tackles | 25–45 | 28.5 | 24.8 |
| fouls | 16–26 | 18.7 | 3.2 |
| cards | 2–5 | 7.6 | 1.5 |
| corners | 8–12 | 7.1 | 2.65 |
| offsides | 2–6 | 37.0 | 2.8 |
| home possession % | 40–60 | 46.4 | 1.0 |
| out of play | 55–80 | 125 | 8.0 |

**By this yardstick:** tackles, fouls and possession are in range; at real time the game is still about 3× too frantic (chances, passes, offsides). The first PR on v3 reports the real-pace table without gating it, because its base had no real-pace profile.

## History
- **v3 (30 Nov 2026).** Pace profiles side by side: FC 25 (default) and real football, each with its own yardstick.
- **v2 (30 Nov 2026).** FC 25 per-match yardstick at FC 25's clock and pace (#348). The first PR on v2 reports gameplay without gating it, because its base ran at the old clock.
- **v1 (29 Nov 2026).** Real-time 64-match gameplay benchmark (#410); staged graphics shots, with camera-aware comparison (#466); ball and dribble checks arrive with #401 and #349.
- **Before:**
  - #397 fixed #271's simulation (3.4× slower) and rig (6.5× slower) regressions, with bit-identical results.
  - #399 added the benchmarks.
  - #400 added the graphics benchmark.
