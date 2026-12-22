# Cross-sport recording & acceptance — issue checklist

Living checklist of GitHub issues we are tracking and working through, updated as work proceeds.
Canonical path: `docs/ISSUE_CHECKLIST.md` (tracked in git so it persists across agent sessions and branches).

Legend:
- `[x]` = completed and verified on `main`.
- `[ ]` = still open / remaining work.
- *Never* tick off **human visual review** items from tooling: all recording manifests report `"humanReview": "pending"`, `"humanReviewApproved": false`, `"continuousUnedited": true` until a human reviews the continuous footage.

### Working rules for agents updating this checklist
1. Always work on the current Arena branch (`arena/...`), never switch to or push directly to `main`; sync with `origin/main` into the branch and merge back via a pull request (`gh pr merge <number> --merge`).
2. In PR bodies and issue comments, do **not** write phrases like `"does not close #708"` — GitHub's keyword parser still matches `close #708` and auto-closes the issue on merge. Use wording like `"keeps human review open (issue #708 remains pending)"` with no close verb adjacent to `#708`. Never mark human review approved via tooling.
3. Do not modify pre-existing workflows (`.github/workflows/*` other than the committed #1030 workflow `match-recording.yml`), locked capture harnesses (`capture_budget.cjs`, `capture_presentation.cjs`, `capture_viewport.cjs`, `ci_capture.cjs`), `LOD_DISTANCES`, `capture.schema.json` or strict validator behaviour to make a check pass.
4. Keep generated MP4s/frames out of Git; report exact run SHAs, seed, tick/frame counts and trace hashes instead.

---

## 1. Current snapshot (synced with `origin/main` at `7d5e1dc8`)

### Merged / completed
- [x] [#1030](https://github.com/pronane/c_games/issues/1030) `[P0][SHARED]` Commit and standardise deterministic AI-vs-AI match recording for all three sports — **implemented & merged on `main`** via [PR #1034](https://github.com/pronane/c_games/pull/1034), merge commit `7d5e1dc8c538eb764781aed497262ab20963d78d` (2026-12-22 00:34 UTC). All 8 acceptance criteria met (see §2). GitHub issue intentionally left open for maintainer review (PR used `Refs`).
- [x] [#1022](https://github.com/pronane/c_games/issues/1022) Add fail-closed three-sport acceptance measurement (PR) — already merged on `main` prior to our work (`4d46e340`). Measurement-only, not visual acceptance.

### Open human-review & acceptance gates (keep open — do not tick from tooling)
- [ ] [#708](https://github.com/pronane/c_games/issues/708) Hurling 3D: full-match human acceptance harness + continuous footage gates for AAA claims — **human review pending**. Harness/tests exist and pass (`make test` / locked `test-full-match` hash `6c619b4f`), but visual acceptance is human-only. Never set `humanReviewApproved: true`.
- [ ] [#698](https://github.com/pronane/c_games/issues/698) Full-match human acceptance harness + continuous footage gates for AAA claims (parent) — **open parent human-review umbrella**. Reproducible clean 60s AI-vs-AI recorders are now on `main` (#1030), so continuous review clips can be produced cleanly; human sign-off remains pending.
- [ ] [#685](https://github.com/pronane/c_games/issues/685) Aussie rules: deferred human visual acceptance review queue — **open human review queue**. Not cleared by automation.

### Other open programme / parent items
- [ ] [#1007](https://github.com/pronane/c_games/issues/1007) Automated gameplay realism acceptance: telemetry, motion, team shape, video and device gates (epic) — open; measurement-only progress landed via PR #1022.
- [ ] [#695](https://github.com/pronane/c_games/issues/695) Broadcast presentation layer: director cuts, instant replay, lower-thirds, set-piece and score presentation — open shared presentation parent for #1031/#1032/#1033.
- [ ] [#491](https://github.com/pronane/c_games/issues/491) / [#672](https://github.com/pronane/c_games/issues/672) Aussie ball-and-contest camera composition / stadium obstruction regression — locked camera gates; never relax thresholds.
- [ ] [#783](https://github.com/pronane/c_games/issues/783) Roadmap & priority order: Shared AME + Sprite Forge → Gaelic, Hurling & Aussie Rules parity — open roadmap epic for sequencing.

### Next follow-up issues identified (not yet implemented by this branch)
- [ ] [#1031](https://github.com/pronane/c_games/issues/1031) `[P1][GAA]` Make Gaelic Football AI-vs-AI broadcast camera and HUD readable — not started here. User-supplied `minute.mp4` baseline is **not** in the repo; a reproducible same-seed baseline can now be recorded on `main` via `tools/build_match_recorder_c.py` + `--record-match` (#1030). Its acceptance includes human review (keep pending until a human accepts).
- [ ] [#1032](https://github.com/pronane/c_games/issues/1032) `[P1][AFL]` Replace fly-around demo framing with a live-match broadcast camera and match HUD — not started here. Useful starting facts from #1030 on `main`:
  - Committed `aussies_rules_3d/tools/record_match.mjs` already records **genuine AI-vs-AI** from `MatchSim` (`?ab=1&drive=manual&recordMatch=1`, `sim.attract = true` before `start()` → `controlledId = -1`, `emptyHumanIntent()` at fixed `1/60 s` ticks, shipped `AFL_SETTINGS` 20-minute quarters) and displays the live score/quarter/clock HUD (`North Harbour` vs `Ironbark City`, Q1 clock ~`20:00` → `~19:07` over 60s sim at 1× clock speed).
  - Real framing findings from our clean 60s contact sheet at `640×360` `--lod performance`: players remain small on-screen and a few `broadcast` shots pan along the grey boundary wall — concrete composition targets for #1032.
  - Locked `framing` / `cameraMotion` / `boundary*` / `attractCamera` / `presentationIsolation` specs and #491/#672 limits must not be relaxed. Do not edit Arena FC.
- [ ] [#1033](https://github.com/pronane/c_games/issues/1033) `[P1][SHARED]` Add tactical player map and context-aware broadcast camera modes across Gaelic, Hurling and Aussie Rules — not started here. Write the short code-path design note first, reuse existing radar where present, reuse #1030 recorders for before/after continuous clips. Reference clips `IMG_0384.mp4`, `IMG_0385.mp4`, `IMG_0386(1).mp4` are **not** in the repo — do not fabricate them; state that limitation honestly.

---

## 2. #1030 acceptance criteria — all verified on `main`

All verified from a clean detached git worktree of branch commit `c1676f64f2833d32990e31738e2b49db31944858` (identical tree to `origin/main` merge commit `7d5e1dc8`), `repoSha` = that commit, **`dirtyWorktree: false`** for all three 60s runs.

- [x] **AC 1 — Clean checkout can build and record all three sports using documented commands.** Documented in `docs/MATCH_RECORDING.md` and each game's README:
  - C (`rlsw` `PLATFORM_MEMORY` raylib 6.2 `02566453880e06bec97f5b8160fa6fe1e98397ca` built in isolated `<work-dir>/raylib-6.2` by `python3 tools/build_match_recorder_c.py --game all --work-dir /tmp/mrec`, including local `#1030-rlsw-oob-fix` nearest-sampler clamp in work copy only): produced `gaelic_football_rlsw` and `hurling_3d_rlsw`.
  - Aussie (`cd aussies_rules_3d && npm ci && npm run build`, then `node tools/record_match.mjs ...`): zero extra npm deps in driver, runs real Chromium + SwiftShader via CDP.
  - On Windows MinGW (`gaa-windows` workflows), normal desktop `.exe` builds compile cleanly (`match_recorder.h` POSIX helpers under `#ifndef _WIN32`; `--record-match` exits `2` before `InitWindow` there; docs specify Linux for C recording).
- [x] **AC 2 — Same seed and config reproduce simulation event/telemetry traces even if rendered frame timing differs.** Proven in `tools/test_match_recording_c.py` and `aussies_rules_3d/tools/test_match_recording_aussie.mjs`: identical `simTraceSha256` and `eventTraceSha256` across fps `10` vs `15`, injected wall delay, and camera policy changes. Aussie 60s `simTraceSha256` `debb6769ed1f698c...` was identical between two independent runs from different checkouts.
- [x] **AC 3 — Each command records the requested full simulation duration, not merely a wall-clock timeout.** All three clean 60s runs finished with `simTicks == requestedSimTicks == 3600`, `simulatedMatchSeconds == 60`, `clockSpeedMultiplier: 1`.
- [x] **AC 4 — Manifest accurately distinguishes simulated duration, encoded FPS and unique frame cadence.** Manifests report `simulatedMatchSeconds`, `simTicks`, `matchClockSeconds`, `actualEncodedFps`, `capturedFrames`, `decodedFrames` (decoded back from MP4 via ffmpeg), `uniqueFrames`, `duplicateFrames`, `uniqueCadenceFps`, and `wallClockSeconds` separately.
- [x] **AC 5 — No silent frame duplication, truncation, capture failure or false success; errors are explicit.** In all clean 60s runs `decodedFrames == uniqueFrames` (`duplicateFrames == 0`), encoded at requested fps (`yuv420p`, no 30-fps padding). Config errors exit `2` with `RECORD_MATCH_CONFIG_ERROR` on stderr and **zero files/dirs**; wall/disk safety ceilings exit `1` with finalized partial MP4 (if ≥1 frame captured), `complete:false`, specific non-empty `missing[]`, and validator `validate_capture_manifest.mjs` passes those partial manifests without `--complete` and rejects them with `--complete`.
- [x] **AC 6 — Each game produces a continuous MP4 plus JSON manifest and optional contact sheet.** `continuousUnedited: true`, `preparationIncluded: false`, `matchStartFrame: 0`, `matchStartTick: 0` (recording starts at tick 1 of sim play); optional `--record-contact-sheet` (`<mp4>.contact.jpg`) and `--record-frames DIR` (8 timestamped PNGs) are derived extras only.

  Clean-worktree 60s baseline numbers on `c1676f64` (seed `20261030`, software renderers `mode: "software"` — not real-device GPU performance evidence):

  | Sport | Resolution | Requested fps (`ticksPerFrame`) | Simulated ticks / sim s | Decoded / unique / dup | Actual encoded fps / unique fps | Wall s | `simTraceSha256` |
  |---|---|---|---|---|---|---|---|
  | Hurling 3D | `960×540` | `15` (`4`) | `3600` / `60` | `900` / `900` / `0` | `15.0` / `15.0` | `209.839` | `20ec5d109e9821c304ebe32deb13382e9650e9ab18a12e64c116700a84daf345` |
  | Gaelic Football 3D | `640×360` | `15` (`4`) | `3600` / `60` | `900` / `900` / `0` | `15.0` / `15.0` | `785.950` | `661d8bd46943b285b94e44bc986a72805744fd571fee50aff6422c80e66c34e8` |
  | Aussie Rules 3D | `640×360` | `5` (`12`) | `3600` / `60` | `300` / `300` / `0` | `5.0` / `5.0` | `356.038` | `debb6769ed1f698c633a503e5fb67fc85d038a462bd0434204e55a65a8fe7266` |

- [x] **AC 7 — A short deterministic smoke capture runs in CI; full-minute captures can run on demand and publish artifacts.** New `.github/workflows/match-recording.yml` only (no pre-existing workflows modified, no `test-full-match` referenced in CI):
  - PR smoke (short 3s runs + short contract tests) runs on PRs labelled **`match-recording`** (opt-in so ordinary PRs never wait 30+ min) and passed on GitHub in run `50931776480` for all three jobs (`Gaelic Football 3D`, `Hurling 3D`, `Aussie Rules 3D` on `ubuntu-latest`), uploading MP4/manifest/trace/contact-sheet artifacts `if: always()` (`retention-days: 14`).
  - Full-minute runs (`capture_seconds` default `'60'`, `--complete` validation enforced, safety ceilings 5400s inside 120-min job timeouts) run only on `workflow_dispatch` or weekly Sunday 04:00 UTC `schedule`.
- [x] **AC 8 — Existing local capture paths committed/replaced or explicitly retired with migration notes.** Committed recorder replaces the uncommitted local C `--record-match` and local Aussie capture-limit experiment; `aussies_rules_3d/tools/video/*` (`scriptedIntent` using `Math.random()` human intents and 5-minute custom quarters, seed search, 2D PIL tactical renders) explicitly retired for #1030 match-recording evidence while left untouched for non-evidence callers. Legacy `--record-intro` (`recordPath`, `dt = 1/30`) untouched. Unrecoverable local-only files (`IMG_0384`–`IMG_0386`, `910×512` baselines) reported honestly, never fabricated.

### Pre-existing CI failures to be aware of (present on `main` itself, outside #1030 scope)
- `Sports baseline traces` → `tactical-matrix` fails at `Return the contract and tactical matrix status` (fail-closed matrix step outcome) — also fails on `main` commit `bbb04d8a2f` (PR #1029 head, run `50873575920`) and its predecessors (`traces` passes).
- `Arena FC quality gates` → `.NET core coverage report` fails in `Collect match-core test coverage` — also fails on `main` (`db9aad9e` schedule run `50782344662`). `Arena FC quality gates` triggers on `.github/workflows/**` changes; Arena FC source was not modified by #1030 ("Do not edit Arena FC").
