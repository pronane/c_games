# Repository baseline — #279

**2026-11-29 UTC**, clean source at `46cb0be0251dc97af4dd0829e4192782efa17924` (merged PR #523, Gaelic kick release and kickout evidence). `git fetch origin main && git merge --ff-only origin/main` returned `Already up to date`. Sandbox: Linux x86-64, 2 vCPUs, Intel Xeon @ 2.60 GHz, GCC 12.2.0, Python 3.11.2, Node 22.22.3, npm 10.9.8; no display, Xvfb, Godot or .NET CLI detected. This is not a target-device benchmark.

## Local execution

Commands start at repository root except where indicated. Logs are summarized here; generated outputs are not part of the patch.

| Command | Result | Evidence / limit |
|---|---|---|
| `make -C Gaelic_Football_3d test` | **Pass (0)** | Core/rules, adapter, cache, action and release visual logic, standalone shared C tests, and Python asset/review tests. `arena motion tests passed`; import check: 95 meshes, 52 joints, 97 clips (65 imported). |
| `make -C Gaelic_Football_3d test-motion-model` | **First attempt timed out; standalone rerun passed (0)** | First invocation shared a 120 s shell limit with the unit suite. Dedicated rerun took ~108 s. Real model: 138 gait rows, 13 action rows, cache round-trip and old-cache fallback OK. Headless shorts/hand mesh/transitions/grip passed within their sampled scope. |
| `make -C Gaelic_Football_3d all` | **Fail (2)** | No `all` target. Not the supported build invocation. |
| `make -BC Gaelic_Football_3d` | **Blocked** | Forced default desktop build stopped at `src/main.c:8: fatal error: raylib.h: No such file or directory`. The vendored raylib 5.5 source used by the headless target is not a configured desktop SDK. Screenshots and live controller/graphics checks not run. |
| `(cd aussies_rules_3d && ELECTRON_SKIP_BINARY_DOWNLOAD=1 npm ci)` | **Pass (0), warnings** | npm reported five audit findings (1 moderate, 2 high, 2 critical). No dependency updates attempted; skipped Electron binary download, not an installer/runtime verification. |
| `(cd aussies_rules_3d && npm run check)` | **Pass (0)** | All five checks: TypeScript, **209 tests**, production Vite build, GLB validation, and 52-joint/49-clip/nine-look squad contract. No browser/device/PWA-offline or Electron visual capture run. |
| `(cd arena-fc && python3 Tools/bake_clip_manifest_v2.py --check)` | **Pass (0)** | GLB 515 animations; manifest current, 333 GLB-backed entries, zero heuristic entries. Read-only check. |
| From `arena-fc/`: `PYTHONDONTWRITEBYTECODE=1 python3 Tools/ci_validate_assets.py` | **Pass (0)** | Manifest v2, 333 unique clips/pose keys, 30 foot-plant, 200 contact, 144 non-zero root-velocity entries. |
| From `arena-fc/`: `PYTHONDONTWRITEBYTECODE=1 python3 Tools/test_gate_tools.py` | **Pass (0)** | Seven fixtures passed, including expected rejection of bad inputs. |
| `dotnet --info`; `command -v godot godot4 xvfb-run blender ffmpeg` | **Unavailable** | No local Arena FC C# build, match/stress, Godot self-test, graphics/benchmark or rendered gameplay verdict; no local capture or asset rebake verdict for the other games. |

Arena FC skeleton count was read from the GLB JSON chunk: seek past the 12-byte header, unpack chunk length/type as little-endian `II`, parse the JSON and count each `skins[].joints` array (one array of 18); count `animations` separately (515). No file writes.

Gaelic model probe reported `synthetic_search=30_gait_plus_30_guarded_action iterations=1200 ms_per_iteration=0.0280 median_ms=0.0275 p95_ms=0.0336` (median of three runs, 2026-11 sandbox, 30 trajectory gait searches plus 30 guarded action entries per iteration). The older `0.0267` figure predates the per-iteration sampling and is superseded. This is synthetic search, **not** 30-player update or frame time. Kick lifecycle probes at 30/60/120 FPS reported one release per uninterrupted phase and zero interrupted releases, with observer unchanged; selected clip worst lateness was 32.6/15.9/7.6 ms respectively. These are sampled presentation-event results, not a replay or visual guarantee.

The exact-SHA results returned by `gh run list -b main -L 40 --json headSha,name,conclusion,databaseId` included successful [Gaelic motion validation](https://github.com/pronane/c_games/actions/runs/46298623798), [Determinism + netplay tests](https://github.com/pronane/c_games/actions/runs/46298623823) and [Deploy Online Multiplayer](https://github.com/pronane/c_games/actions/runs/46298623770). Those are GitHub conclusions, not local executions or evidence of the full Arena FC quality suite at this SHA.

## Overlap checked before implementation

`gh pr list --state open` and `gh pr diff <number> --name-only` found [#524](https://github.com/pronane/c_games/pull/524) touching Aussie camera and pressure tests, and draft [#469](https://github.com/pronane/c_games/pull/469) touching Arena FC ball physics, dribble, network state and benchmarks. Neither touched the two inventory paths. Pin capture baselines to a SHA and refresh affected camera/pressure references after #524 lands; take #469 into #408’s ball-physics ownership discussion rather than copying unmerged code. #523 is already part of the baseline. No Arena FC changes or issue/epic edits in #279.

## Next issue: deterministic evidence (#280)

Start with Gaelic `tests/core_tests.c` and `tools/motion_headless.c`, including #523 kickout and release cases, and with Aussie `tests/{sim,gameplayRecovery,pressureBaseline}.spec.ts` and `src/sim/captureScenario.ts`. Reuse existing fixtures before proposing hooks. Start with the two local headless lanes; run visual/performance capture on a configured client runner. Track natural play separately from scripted probes.

- Cover restart, open play, possession, pass/kick, contested ball, tackle/contact, score, stoppage and full-match completion where supported. Use 30/36-player cases. Record SHA, seed (or explicitly no seed control), initial settings, timestep and ordered tick inputs. Give each case a stable ID and version its output.
- Write stable state/event traces independent of rendered output; compare ten repeat runs per timing-sensitive case, report the first divergent tick, and label unsupported cases. Keep raw timing outside the deterministic hash. Do not silently fix variable-delta behavior to get a passing baseline.
- On the visual runner record hardware, resolution, build and settings; collect median and p95 update/pose/render/frame times where measurable, labeling unavailable counters. Capture scale, ball readability, locomotion, pass/kick, mark/catch, tackle and framing. No comparable full-match trace, percentile budget or visual set was produced in #279.

## Decisions to surface before any new simulation core

- **[#408](https://github.com/pronane/c_games/issues/408), ownership:** recommend Arena FC stay a separate implementation and a possible contract consumer, not a forced P/Invoke client. Use its existing match, net state and quality gates as evidence. Agree one named implementation owner and one consumer disposition per overlapping subsystem, and a minimal `SportProfile` boundary with sport-owned laws. Arena FC retains soccer law, live network/save compatibility and presentation. The ownership table, duplicate dispositions and epic links require agreement; this is not an ADR or permission to change Arena FC.
- **[#405](https://github.com/pronane/c_games/issues/405), Aussie runtime:** retain the TS client and gameplay baseline until measured. Compare native C + WASM (one implementation, ABI/bundle/device costs), C + TS (simpler deployment, ongoing semantic parity cost), and Rust + C ABI/WASM bindings (memory-safety benefits, additional toolchain/bindings). Use the same small tick/RNG prototype and seed from native and Vitest, then measure production bundle delta, per-tick and boundary cost for 36 players, cold/offline startup and mobile. Test x86-64/ARM/WASM explicitly; specify precision, disable fast-math and FMA contraction for comparisons, and make world memory caller-owned. Exact RNG/tick parity is not proof of floating-point, event or replay parity; #312 must still cover bindings, serialization and semantic tolerances. Rendering, input, audio, UI and AFL law policy stay TS-side for the prototype. No binding or language selected here.

## First simulation implementation to recommend

After #280, agreement on #408 and #405, and shared contracts/ADR #281, take **[#283](https://github.com/pronane/c_games/issues/283)** as the first production slice: clock and lifecycle with a stub world or compatibility adapter, not shared ball physics. The proof is a tick-indexed input fixture run under 30/60/120 Hz and irregular render schedules with equal elapsed time and no overload: assert identical ordered stage/events and per-tick state hashes in the same implementation at 60 Hz. Add separate cases for zero, negative, non-finite and huge deltas, catch-up cap and reported dropped time, pause/resume without a backlog, and a sport-owned clock advanced only from ticks. Keep existing clients unchanged until adapter checks can compare against #280; a passing scheduler test alone does not prove gameplay parity.

## #280 checkpoint: headless traces (2026-11-29)

This checkpoint adds fixtures and CI, not a gameplay or simulation-core change. Source gameplay revision: `14fdc6cff5c59f2c526b282bf99ca313f4df1fe6`; same sandbox/toolchains as above. To regenerate from the repository root after `npm ci` in `aussies_rules_3d/`:

```sh
export TRACE_DIR="$(mktemp -d)"
{ git rev-parse HEAD; cc --version; node --version; } > "$TRACE_DIR/build.txt"
bash docs/architecture/baselines/gaelic_trace.sh
(cd aussies_rules_3d && npm test -- tests/deterministicBaseline.spec.ts)
```

The `Sports baseline traces` workflow uploads the same build metadata and trace files. Compare reference files with `diff -u` on the same platform and toolchain; first mismatched tick/row is the starting point for investigation. These are state projections, not serialized worlds or cross-platform hashes.

| Fixture | Observed coverage | Repeats |
|---|---|---|
| Gaelic `kickout` and `open-play` | 30 players, 1,800 ticks each, seed 11; scripted short kickout with release callback, plus open play with kick/handpass/tackle inputs, possession/restart/score fields and sampled event state. | 10 byte-identical each |
| Aussie `open-play` | 36 on-field players, 3,600 ticks, seed 11; centre ball-up, throw-in, kick-in, kick/handball, tackle/free, goal and behind observed. | 10 byte-identical |
| Aussie `short-match` | Accelerated five-second quarters; reached `matchEnd` at 3,036 ticks. Not regulation-length play. | 10 byte-identical |
| Aussie four `pressure-*` fixtures | 180 ticks each; reused capture setup, observed kick/mark, handball and tackle events across cases. Not a claim about natural pressure play. | 10 byte-identical each |

Gaelic CSV v1 records a scenario header, ordered release callbacks, and per-tick sampled last event, possession/restart/score, RNG, ball and player projections (hex floats; player order by team then index). The sampled last event can persist across ticks and is not an event count. Inputs are reconstructed from fixture ID and tick in `gaelic_trace.c`; default core options are used, not the raylib frontend. Aussie JSONL v1 records settings, input, ordered events and state projection. Timing is intentionally excluded from both comparisons. `npm run check` passed all five checks with **215 tests** after the addition.

**Still open for #280:** dedicated Gaelic contested-ball/contact/score cases with explicit outcome checks, a full-match Gaelic client trace (the headless `game_update` fixture does not drive the frontend match clock), and visual references and median/p95 phase timings on configured client runners. The sandbox cannot provide the requested rendered reference set. Do not treat the synthetic search figure or Vitest duration as a frame or simulation budget.

### #280 Gaelic outcome checkpoint

On gameplay revision `2672029cdb93b5c7093261a2f91d95d9517c4b5c`, the same Gaelic regeneration command passed all five scenarios, ten byte-identical runs each. The added 180-tick cases require a high-field catch with possession, a tackle that transfers possession, and a goal that scores exactly once by the observed scoring tick and schedules a restart. They use controlled starts adapted from `Gaelic_Football_3d/tests/core_tests.c`, not natural multi-player contest evidence. The earlier kickout and open-play hashes were unchanged. This addresses the dedicated Gaelic headless outcome gap above; the frontend-clock full match, live visual coverage and median/p95 frame/phase timing remain open.

### #280 configured-runner evidence review

Reviewed GitHub job conclusions, artifact metadata and check annotations via `gh run view <run> --json headSha,conclusion,jobs` and `gh api repos/pronane/c_games/check-runs/<job-id>/annotations`. `gh run download` and `gh run view --log` could not fetch the external blob/log hosts from this sandbox. The annotations below are available evidence; **the uploaded videos were not visually inspected here**.

| Run | Verified outcome | Limits / follow-up |
|---|---|---|
| [Headless traces](https://github.com/pronane/c_games/actions/runs/46308342101), `a6a54db` | Trace job passed; `sports-baseline-traces` artifact exists. | No renderer or client clock. |
| [Gaelic visual/bench](https://github.com/pronane/c_games/actions/runs/46308296178), `1613885` | `visual-ab`, `jog-ab`, and `kick-review` passed. Real-input annotations show one release each for selected Meshy and legacy clips; previous-frame foot-to-launch proxies were 0.4291 m and 1.0077 m respectively. The motion scrub separately reported 0.13 m sampled kick contact in both modes. | Distinct probes, not visual acceptance. The configured 600-frame Q0 CPU-skin benchmark reports means, not median/p95. This run predates merged #530's experimental handoff code; do not use it as post-#530 evidence. |
| [Aussie pressure](https://github.com/pronane/c_games/actions/runs/46308347803), `a6a54db` | All four fixtures completed with 180 images and paired states each (ticks 2–360); annotations report empty workflow `fail` arrays. | Kick had 15 context and 3 landing diagnostic failures; handball had 4 landing and tackle had 6 landing diagnostic failures. Escape had zero in these counters. The workflow explicitly leaves continuous visual review pending. |

The pressure recordings are 30 fps playback at two simulated ticks per capture. Capture wall time (including readback) is not live frame performance. Console annotations identify WebGL readback stalls and the squad model fallback to `gaelic_player.glb`; preserve model and rendering mode in any comparisons. The green runs also reported Actions runtime deprecation and checkout cleanup warnings; these are not simulation-test failures.

**Remaining acceptance work:** run on current `main`, not the historical evidence SHAs. Use a graphical runner or download and review the artifacts in GitHub: record frame ranges and pass/fail by player/ball scale, locomotion, kick/pass, mark/catch, tackle and framing, with explicit gaps where a scenario does not show the action. For Gaelic, extend only the opt-in benchmark/diagnostic path to assert both halves and full time through the existing frontend clock, and record its state trace independently of render timings. Retain per-frame samples after warmup and report median/p95 for update, pose/skin, rendering and total frame; label any GPU/swap or uninstrumented cost separately. Use an uncaptured render loop for Aussie timing, not manual screenshot stepping. Keep #280 open until these gaps are resolved or explicitly accepted as limitations.

### Follow-up #535: Gaelic frontend-clock probe

`GF_BENCH_EVIDENCE=1` adds observations only when `--bench` is active. The `Gaelic frontend baseline` workflow shows the exact desktop build and reproduction commands. Its clock case runs the existing demo input and frontend at the benchmark's 60 Hz simulation delta with stadium and characters skipped for speed. The extractor requires ordered first-half, second-half and full-time observations, and writes state separately from timings. This is a projected match trace, not a save or deterministic replay; the frontend demo RNG is not pinned. The 600-sample render case draws the 30-player scene, discards 60 warmup frames and reports median and nearest-rank p95 for update, skin, world excluding skin, swap and total frame. The clock-case timings are not a rendering baseline. Runner results are pending; local evidence is C syntax validation, synthetic extractor checks (including truncated/missing full time rejection), and all five existing Gaelic headless fixtures passing ten repeats. Aussie timings and visual sign-off are not delivered here.

The [first graphical run](https://github.com/pronane/c_games/actions/runs/46315249982) passed at `aacfa2040b41918c4f83fc604d5a7ecd475b4b85`. The passing extractor verifies the ordered clock transitions and valid timing samples for both cases. GitHub lists the `gaelic-frontend-baseline` artifact, but log retrieval from the external Actions host returned EOF in this sandbox. The workflow now also posts the compact validated summary as a check annotation, so reviewers can retrieve exact transition frames and percentile values through the GitHub API without downloading the artifact. No numeric timings from the first run are claimed here.

### Follow-up: the clock case stops drawing

The clock case spent most of its budget on pixels it was never measuring. 36600 frames at 1280x720 on software GL took 12 minutes 40 seconds for both cases when the workflow was last green ([`47660519122`](https://github.com/pronane/c_games/actions/runs/47660519122), `3a4f11e2`, 2026-12-06); from `8b679fd8` the clock case alone hit the step's `timeout 900` ([`47684813824`](https://github.com/pronane/c_games/actions/runs/47684813824), [`47948288843`](https://github.com/pronane/c_games/actions/runs/47948288843)). Its timings were never a rendering baseline, as noted above, so the clock case now runs `--bench-nodraw`: the simulation, the fixed 60 Hz delta and the state trace are unchanged, the window and buffer swap stay live, and the scene is not submitted. The render case keeps the full draw and is still the only timing baseline. Each case gets its own limit (600 s clock, 900 s render), `<case>.settings` records `draw=off|on`, and the extractor writes `"draw": false` into the clock summary so its clear-screen columns cannot be read as a fast frame. `Gaelic_Football_3d/tests/frontend_baseline_tests.py` pins the transition and truncation rules and asserts the workflow and the extractor agree about which case draws.

The first run on this path is [48102481189](https://github.com/pronane/c_games/actions/runs/48102481189) at `73ab4579`: green, with the whole recording step down from 12m40s to 2m32s. The clock case recorded all 36600 frames at 1.9 ms each (median frame 0.59 ms, swap 0.59 ms, skin/world zero because nothing is submitted) and entered second half at frame 18002 and full time at 36004, which is the ordered transition the extractor requires. The render case remains the timing baseline for this runner: 600 frames, median 176.6 ms and p95 220.8 ms per frame at 1280x720 software GL, split into 34.9 ms skin, 139.3 ms world and 2.5 ms swap, with 0.015 ms of simulation update. Those are llvmpipe numbers on a shared GitHub runner, not a device target; the clock case's 0.59 ms is a clear-screen and swap cost and is labelled `"draw": false` in its summary for exactly that reason.

### Follow-up #538: Aussie live-loop measurement

`?liveTiming=1` starts a seeded match (`0x5eed5eed`) using the normal RAF-driven accumulator, not the manual capture path. The probe requires 36 on-field players, skips 60 warmup frames and collects 180 samples in milliseconds. Update is the summed cost of `MatchSim.update` calls per frame (including frames with zero ticks); pose covers `syncPlayerViews`; render submission is CPU elapsed time around three.js `render`, not GPU execution time. Frame work and RAF interval are separate; GPU time is explicitly unavailable. The report includes seed/settings, loaded model, canvas size and LOD. No screenshot readback is used.

Reproduce with the `Aussie live-loop timing` workflow: build the production bundle with `npm run check`, create `build/live-timing`, then run `xvfb-run -a -s '-screen 0 1440x810x24' node_modules/.bin/electron --no-sandbox tools/live_timing.cjs build/live-timing/report.json` from `aussies_rules_3d/`. The runner uploads raw samples and metadata and annotates the median/nearest-rank p95 summary. Software-renderer results are not device targets. Local `npm run check` passed all five checks including 241 tests; graphical numbers and visual sign-off are not yet claimed.
