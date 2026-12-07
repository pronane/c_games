# Working on Arena FC as an agent (no Godot or .NET needed)

You can implement and verify any Arena FC issue with **git, Python 3.12 and a GitHub token**. CI is the build and test oracle: it builds the C# and Godot project, runs every suite, renders captures and benchmarks, and leaves machine-readable results for each job. This file says what you can check locally, what only CI can check, and how to read CI.

## 1. What you can check locally (Python only)

From `arena-fc/`:

| Check | Command |
|---|---|
| Python tooling compiles | `python -m compileall -q Tools` |
| Asset contracts | `python Tools/ci_validate_assets.py` |
| Gate tools catch bad input | `python Tools/test_gate_tools.py` (feeds every gate a known-bad fixture; each must exit 1 with an `::error`) |
| Clip manifest matches the clips GLB | `python Tools/bake_clip_manifest_v2.py --check Data/clips/clip_manifest.json Data/models/soccer_clips.glb` |
| Benchmark comparison logic | `python Tools/compare_benchmarks.py --head-gameplay H.json --base-gameplay B.json --targets Tools/benchmark_targets.json` (with JSON downloaded from CI) |
| Graphics comparison logic | `python Tools/graphics_benchmark.py compare --head H.json --base B.json --targets Tools/graphics_targets.json` |
| Workflow YAML parses | `python -c "import yaml,sys; yaml.safe_load(open(sys.argv[1]))" ../.github/workflows/arena-fc-quality.yml` |

Sprite Forge (`sprite_forge/`): the `python tools/test_*.py` commands listed in `.github/workflows/sprite-forge-tests.yml`.

`Scripts/Core` is plain .NET with no Godot types (CI enforces this). Keep new engine-free logic there, or in Python tools, so it stays testable headless.

## 2. What only CI can check

Anything that needs .NET or Godot: C# builds, `MatchCoreTests`, `CoreTests`, the stress and determinism suite, the Godot self-test, rendered captures, the gameplay recording, and the performance, gameplay and graphics benchmarks. Push a branch, open a **draft PR**, and read the results (section 3). **Never say a .NET or Godot check passed until the CI run on that exact head SHA is green.**

## 3. Reading CI: `Tools/ci_status.py`

Standard library only. It reads `GH_TOKEN` or `GITHUB_TOKEN`. Status works without a token on this public repo; downloads and dispatch need one.

```bash
python3 Tools/ci_status.py '#469'                 # every run and job for a PR's head commit
python3 Tools/ci_status.py my-branch --wait       # block until all runs finish (exit 0 green, 1 failed)
python3 Tools/ci_status.py <sha> --results        # each job's ci-result JSON: pass/fail + metrics
python3 Tools/ci_status.py <sha> --artifacts      # list artifacts
python3 Tools/ci_status.py <sha> --download 'arena-fc-rendered-captures' --out caps/
python3 Tools/ci_status.py <sha> --download 'graphics-shots.png' --out shots/
python3 Tools/ci_status.py <sha> --json           # everything, for scripts
python3 Tools/ci_status.py --dispatch arena-fc-quality.yml --ref my-branch \
    --input match_seed=2031 --input match_size=7 --input camera=2 --input shot_frame=300
```

For a failing job it prints the failing step, the job's error annotations (each gate says what failed and by how much) and the log URL. Exit codes: 0 all green, 1 something failed, 2 still running, 3 no runs for that commit.

**Per-job results.** Every Arena FC and Sprite Forge job ends with `.github/actions/ci-result`, which uploads `ci-result-<check>` (even when the job fails), containing:

```json
{"check": "arena-fc-benchmarks", "workflow": "Arena FC quality gates", "status": "failure", "pass": false,
 "sha": "...", "run_url": "...", "metrics": {"comparison.regressions": 2, ...},
 "metrics_files": [...], "evidence_artifacts": ["arena-fc-benchmarks"], "log_tail": [...]}
```

**Evidence artifacts:**

| Artifact | Contents |
|---|---|
| `arena-fc-rendered-captures` | rig line-up, gameplay smoke shots, plus a dispatched match shot when run with inputs |
| `arena-fc-production-runtime-evidence` | runtime-evidence JSON and rig captures |
| `gameplay-<branch>-run<N>.mp4` | 20 s recording; opens in the browser |
| `arena-fc-gameplay-recording-check` | recording checks and gameplay report |
| `graphics-shots.png` | contact sheet |
| `arena-fc-graphics-head` / `-base` | graphics shots and reports |
| `arena-fc-benchmarks` | perf and gameplay JSON plus comparison |
| `arena-fc-dotnet-test-logs`, `arena-fc-selftest-log`, `arena-fc-simulation-stress`, `arena-fc-dotnet-coverage` | logs and coverage |

## 4. Re-running on demand

All three workflows (`arena-fc-tests.yml`, `arena-fc-quality.yml`, `sprite-forge-tests.yml`) accept `workflow_dispatch`. The quality workflow takes four inputs: `match_seed`, `match_size`, `camera` (0–6) and `shot_frame`. They pick the match that the rendered-captures job shoots (`arena-captures/dispatch/`) and that the gameplay recording plays.

## 5. Durations and flakiness

Measured on 29 Nov 2026 from the last 40 completed runs of each workflow:

| Workflow / job | Median | p90 | Notes |
|---|---|---|---|
| Arena FC tests: `dotnet-core` | 1.4 min | 1.6 | 40/40 green |
| Arena FC tests: `godot-selftest` | 1.3 | 1.6 | 40/40 |
| Arena FC tests: `node-hub` | 0.9 | 1.2 | 40/40 |
| Arena FC tests: `godot-gdscript` | 0.6 | 0.8 | 40/40 |
| Quality: Gameplay recording | 24 | 31 | **slowest**: software GL at 30 fps |
| Quality: Graphics shots (head / base) | 14 / 11 | 21 / 17 | software GL; base is skipped when it predates a flag |
| Quality: Benchmarks | 4 | 10 | 64 real-time matches per side, run side by side |
| Quality: Godot rendered rig and gameplay captures | 2.8 | 4.4 | its failures were real (#271 era) |
| Quality: .NET coverage | 2.1 | 2.3 | |
| Quality: stress and determinism | 0.6 | 0.8 | |
| Quality: asset contracts / graphics benchmark | 0.3 / 0.4 | 0.5 | |
| Sprite Forge tests: `limbs` | 8.2 | 10.4 | |

**Flaky jobs: none confirmed.** Every failure on main was a real breakage that persisted until it was fixed (`test_hd_v10.py kairo`, 18–19 Nov; `test_roster_look.py`, 28 Nov). Gameplay and graphics gates were noise-sensitive before #410 and #466; they now use 64 matches and staged shots. A whole quality run takes about 30–35 minutes, mostly the recording.

## 6. What a gate failure looks like

Every gate tool (`compare_benchmarks.py`, `graphics_benchmark.py`, `check_recording.py`, `ci_validate_assets.py`) prints each failure as a GitHub `::error` annotation, through `Tools/gate_annotate.py`:

```
benchmarks: gameplay goals, value=0.1, base=2.6, limit=gap may grow by 1.8, sha=94f04062d94b (gap 1.90 vs base gap 0.00)
```

They show on the PR's Checks tab and in `ci_status.py` output. Evidence uploads use `if-no-files-found: error` when the job otherwise passed, so a green job always has its evidence. When the job already failed, a missing file is only a warning, so it doesn't bury the real error.

## 7. Recommended branch protection for `main` (owner setting)

Mark these checks as **required** under Settings, Branches, `main`:

- `Arena FC tests`: dotnet-core, godot-selftest, godot-gdscript, node-hub
- `Arena FC quality gates`: Asset and Python contracts, Seeded simulation stress and determinism, Performance and gameplay benchmarks, Graphics benchmark (vs base), Godot rendered rig and gameplay captures
- `Determinism + netplay tests`: sim-linux, sim-windows, sim-compare

Also:

- Turn on **Require branches to be up to date**, so the benchmarks compare against the real base.
- Leave **Gameplay recording** and **.NET coverage** as information only. The recording is slow (about 24 min), and its targets are aspirations, not regressions.
- Keep path filters: a check skipped by a path filter counts as passing.

## 8. Rules that still apply
- Merging a change to how a gate measures (thresholds, samples, what is compared) needs the owner. Propose it in its own PR.
- No unlicensed assets. Mixamo is never used for ML training. Raw footage is never committed.
- In a PR, list the checks run locally and the checks run in CI separately, with the run URLs and the head SHA.
