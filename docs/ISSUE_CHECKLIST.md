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
- [ ] [#708](https://github.com/pronane/c_games/issues/708) Hurling 3D: full-match human acceptance harness + continuous footage gates for AAA claims — **human review pending**. Harness/tests exist and pass (`make test` / locked `test-full-match` hash `bdf20c54`), but visual acceptance is human-only. Never set `humanReviewApproved: true`.
- [ ] [#698](https://github.com/pronane/c_games/issues/698) Full-match human acceptance harness + continuous footage gates for AAA claims (parent) — **open parent human-review umbrella**. Reproducible clean 60s AI-vs-AI recorders are now on `main` (#1030), so continuous review clips can be produced cleanly; human sign-off remains pending.
- [ ] [#685](https://github.com/pronane/c_games/issues/685) Aussie rules: deferred human visual acceptance review queue — **open human review queue**. Not cleared by automation.

### Other open programme / parent items
- [ ] [#1007](https://github.com/pronane/c_games/issues/1007) Automated gameplay realism acceptance: telemetry, motion, team shape, video and device gates (epic) — open; measurement-only progress landed via PR #1022.
- [ ] [#695](https://github.com/pronane/c_games/issues/695) Broadcast presentation layer: director cuts, instant replay, lower-thirds, set-piece and score presentation — open shared presentation parent; **slice 1 (spectator score lower-thirds) landed — see §4**; replay/ceremony/acceptance remain.
- [ ] [#491](https://github.com/pronane/c_games/issues/491) / [#672](https://github.com/pronane/c_games/issues/672) Aussie ball-and-contest camera composition / stadium obstruction regression — locked camera gates; never relax thresholds.
- [ ] [#783](https://github.com/pronane/c_games/issues/783) Roadmap & priority order: Shared AME + Sprite Forge → Gaelic, Hurling & Aussie Rules parity — open roadmap epic for sequencing.

### Next follow-up issues identified (not yet implemented by this branch)
- [ ] [#1031](https://github.com/pronane/c_games/issues/1031) `[P1][GAA]` Make Gaelic Football AI-vs-AI broadcast camera and HUD readable — **implemented on this branch** (see §3): context-aware spectator camera + compact scorebug + fixed tactical map + one deduped context line for Gaelic and Hurling demo modes; same-seed BEFORE/AFTER 60s clips recorded clean. User-supplied `minute.mp4` baseline is **not** in the repo and was not fabricated. Human review pending — keep open.
- [ ] [#1032](https://github.com/pronane/c_games/issues/1032) `[P1][AFL]` Replace fly-around demo framing with a live-match broadcast camera and match HUD — **implemented on this branch** (see §3): plain `?ab=1` is now a live-match spectator demo (safe-lane broadcast camera, clean scorebug, oval map, one context line); `?attract=1` keeps the old attract fly-around. Human review pending — keep open. Useful starting facts from #1030 on `main`:
  - Committed `aussies_rules_3d/tools/record_match.mjs` already records **genuine AI-vs-AI** from `MatchSim` (`?ab=1&drive=manual&recordMatch=1`, `sim.attract = true` before `start()` → `controlledId = -1`, `emptyHumanIntent()` at fixed `1/60 s` ticks, shipped `AFL_SETTINGS` 20-minute quarters) and displays the live score/quarter/clock HUD (`North Harbour` vs `Ironbark City`, Q1 clock ~`20:00` → `~19:07` over 60s sim at 1× clock speed).
  - Real framing findings from our clean 60s contact sheet at `640×360` `--lod performance`: players remain small on-screen and a few `broadcast` shots pan along the grey boundary wall — concrete composition targets for #1032.
  - Locked `framing` / `cameraMotion` / `boundary*` / `attractCamera` / `presentationIsolation` specs and #491/#672 limits must not be relaxed. Do not edit Arena FC.
- [ ] [#1033](https://github.com/pronane/c_games/issues/1033) `[P1][SHARED]` Add tactical player map and context-aware broadcast camera modes across Gaelic, Hurling and Aussie Rules — **implemented on this branch** (see §3): design note `docs/tactical_map_and_context_camera.md` committed first; fixed full-pitch/oval maps + five named camera contexts + one context line in all three sports; #1030 recorders reused for clean same-seed BEFORE/AFTER clips. Reference clips `IMG_0384.mp4`, `IMG_0385.mp4`, `IMG_0386(1).mp4` are **not** in the repo — not fabricated; stated honestly in §3. Human review pending — keep open.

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

---

## 3. #1031 / #1032 / #1033 — tactical map + context spectator camera (this branch)

Design note first: `docs/tactical_map_and_context_camera.md` (179 lines) committed before code. The user-supplied reference clips (`minute.mp4`, `IMG_0384.mp4`, `IMG_0385.mp4`, `IMG_0386(1).mp4`) are **not in the repo**; they were not fabricated — acceptance uses reproducible same-seed BEFORE/AFTER recordings from the #1030 harnesses instead. All recording manifests keep `humanReview: "pending"`, `humanReviewApproved: false` — human visual sign-off is still outstanding and the three issues stay open.

### What landed

- **Gaelic Football (#1031)** and **Hurling (#1031 shared pattern)**: pure header-only `src/tactical_map.h` / `src/tactical_camera.h` (kept out of `sim-lib`/`SIM_HDRS`; Makefile `TARGET` prereqs + `make tactical-map-camera-tests` targets). `main.c` spectator hooks: `spectatorMatchMode()` = plain AI-vs-AI demo minus shot scripts/director/broadcast-demo/showControls; compact `248×46` scorebug (period + match minute; Gaelic wind mini-compass only when `wind_enabled`); fixed `150×91` bottom-right map (never mirrored; team 0 circles, team 1 triangles, carrier ring, ball last, landing cross clamped to map); **one** deduped context line bottom-left; commentary/lower-third/set-piece/period-break/director text suppressed in spectator mode (sim `sp_update` still ticks); `C` cycles spectator preference (auto/broadcast/tactical/close-action) in demo only, `M` toggles the spectator map; human `camMode`/director/radar paths untouched. Hurling uses hurling law labels (`Puck-out`, `65m free`, `Sideline cut`, no 40m arc) and strips human selection/assist rings from the spectator map.
- **Aussie Rules (#1032)**: plain `?ab=1` now runs a **live-match spectator demo** (`stepSpectator` in `main.ts`): the same attract `MatchSim` match (seed `0x5eed5eed`, 300 s quarters) with **no view cycling and no attract cutaway framing**. New `BroadcastCamera.updateSpectator` (`aussies_rules_3d/src/render/spectatorCamera.ts`) works inside a safe TV lane (`|x|≤68`, `y∈[18,42]`, `z∈[38,64]`) with speed-capped damping and lens fit; `update()` is byte-identical and locked specs pass untouched. `#hud.spectator` skin: clean scorebug top-left, clutter hidden, `156px` oval radar bottom-right (`spectatorContext.ts` transform), one deduped `#contextLine` bottom-left. `?attract=1` and the title menu keep the old attract behaviour (opt-in). The recording bridge's `broadcast` view uses the spectator camera; manual views (`wing`/`behind`/`aerial`/`tactical`) keep the existing paths, and GOAL/BEHIND callouts are suppressed only for the bridge broadcast view. New standalone recorder `aussies_rules_3d/tools/record_spectator_demo.mjs` captures plain `?ab=1` with the same manifest discipline as #1030.
- **Shared (#1033)**: fixed-orientation maps in all three sports (on-pitch players only, ball drawn last); five named camera contexts (`live-play`, `restart`, `goal-restart`, `long-flight`, `close-action`); per-sport restart labels from the actual laws; deterministic unit tests — `make tactical-map-camera-tests` in both C games (map transform/model, context selection/labels, safe-lane/NDC/continuity at dt `1/60` & `1/15`, 3600-tick sim-invariance hash parity) and `aussies_rules_3d/tests/spectatorCameraMap.spec.ts` (12 tests incl. 20 s real-track framing at both step sizes, oval transform, deduped line, tick-identical sim with/without the planner).

### Presentation-only guarantee

No sim, rules, AI or tick changes: pure helpers are header/TS-only and never linked into the sim libraries; locked literals and regexes (`matchRecording.spec.ts`, `presentationIsolation.spec.ts`, `BroadcastCamera.update()` body, `updateStadiumCutaway` body, `LOD_DISTANCES`, #491/#672 limits) untouched. Verified by the invariance tests above and by identical trace hashes in the BEFORE/AFTER recordings below.

### Recordings (clean worktrees, 640×360 @ 15 fps, 60 s, software renderers — not GPU evidence)

BEFORE from clean detached worktree `b21d86079e949438ef0ee7b12764754bca4b46d8` (`dirtyWorktree: false`, `--record-camera legacy` for C, plain `?ab=1` for AFL); AFTER from clean detached worktree `867ce48f` (same flags/seeds). All six manifests pass `validate_capture_manifest.mjs --complete` with `duplicateFrames == 0`.

| Run | Sport | Sim ticks | Decoded/unique/dup | Wall s | `simTraceSha256` | `eventTraceSha256` |
|---|---|---|---|---|---|---|
| BEFORE | Gaelic | 3600 | 900/900/0 | 1211.2 | `661d8bd4…64e8` | `cceb1576…aec42` |
| BEFORE | Hurling | 3600 | 900/900/0 | 371.8 | `20ec5d10…f345` | `be04f0a8…82dc` |
| BEFORE | Aussie (`?ab=1`) | 3600 | 900/900/0 | 2121.7 | `c1ae6697…f44d` | `bd71c465…6d00d` |
| AFTER | Gaelic | 3600 | 900/900/0 | 776.6 | `661d8bd4…64e8` | `cceb1576…aec42` |
| AFTER | Hurling | 3600 | 900/900/0 | 172.2 | `20ec5d10…f345` | `be04f0a8…82dc` |
| AFTER | Aussie (`?ab=1`) | 3600 | 900/900/0 | 1653.2 | `c1ae6697…f44d` | `bd71c465…6d00d` |

`simTraceSha256` and `eventTraceSha256` are **identical BEFORE vs AFTER for all three sports** — the presentation changes do not alter a single sim tick (C seed `20261030`, `--record-camera legacy` both runs; AFL plain `?ab=1`, seed `0x5eed5eed`). Full hashes: Gaelic sim `661d8bd46943b285b94e44bc986a72805744fd571fee50aff6422c80e66c34e8`, event `cceb1576797ab9d926994f36bca07166091a1758cbe14ad0415f8156f96aec42`; Hurling sim `20ec5d109e9821c304ebe32deb13382e9650e9ab18a12e64c116700a84daf345`, event `be04f0a8a45ce6e80315ab5064e6bd81da0bb2f1c10b146f6ff3b566069482dc`; Aussie sim `c1ae6697ba602183731d9e56aace3253aedc4821af644a1e9939f157afe9c44d`, event `bd71c46503d5af82cfb43a5da7bb08fa4be12a66c3ddfd4cfb6b1cad6e63d00d`.


Frame analysis (from per-frame `.frames.jsonl` traces; C uses recorded `ballScreen`, AFL re-projects `ballRender` through the recorded camera):

- **Gaelic**: ball in-frame **90.8% → 100%**; max per-frame camera jump **56.8 m → 1.73 m** (p99 31.4 m → 1.73 m; the old director hard cuts are gone); mean ball distance from frame centre **0.40 → 0.13** (normalised).
- **Hurling**: ball in-frame **98.0% → 100%**; max jump **143.0 m → 1.73 m**; ball-from-centre p95 0.45 → 0.44.
- **Aussie**: ball projects in-frame 100% in both (the BEFORE defects were composition, not literal off-screen ball): BEFORE cycles `broadcast`/`aerial`/`wing` (359/270/271 frames) with max jump **69.4 m** and HUD visible **0%** of frames; AFTER is a single broadcast spectator view (**900/900** frames), max jump **3.0 m**, HUD visible **100%**, worst ball NDC 0.89. Contact sheets confirm: BEFORE shows macro cutaways, roof-mesh intrusion and commentary spam; AFTER shows one stable broadcast framing with scorebug, oval map and a single context line throughout.

### Honest limitations

- Reference clips absent from repo (see top) — visual acceptance against them is impossible; same-seed reproducible baselines used instead.
- Software renderers only (`rlsw` / SwiftShader): wall times are evidence of determinism, not device performance.
- AFL lens fit can transiently open to 105° in the rarest turnover geometry (documented in `spectatorCamera.ts`); the 20 s real-track test proves ball/anchor/contest stay inside NDC `0.8` at both step sizes.
- **Human review remains pending** (`humanReviewApproved: false` in every manifest). Do not tick the three issues from tooling.

---

## 4. #695 slice 1 — spectator broadcast lower-thirds (this branch)

Design/implementation note: `docs/broadcast_presentation_layer.md`.

Scoping finding: human play already implements most of #695 — the Aussie
`broadcastDirector` lower-thirds/quarter summaries from shared `MatchEvent`s,
the `replayDirector` instant-replay ring buffer (slow-mo, named cuts, skip),
and the C human director. The gap was the **spectator** (AI-vs-AI demo)
presentation from #1031–#1033, which nulled the broadcast overlay every frame.

This slice wires spectator score events into the same presentation data:
- Aussie: pure `stepSpectatorCard` (`render/spectatorContext.ts`) maps
  goal/behind events to `setBroadcastOverlay` lower-third views (GOAL/BEHIND
  badge, team title, `scoreString` subtitle, scorebar accent colours,
  4.0 s/3.0 s TTL, replace-on-new-score). Both spectator paths feed it per
  tick next to the context line (live demo `stepSpectator`; recording bridge
  `syncPresentation`). `#hud.spectator` CSS no longer hides `#lowerThird`
  (replay banner + quarter summary stay hidden). Card-active suppresses the
  context line except phase labels — no duplicated "Goal — X" text.
- Gaelic/Hurling: pure `tcs_card_on_scores` in `tactical_camera.h`
  (goal-priority detection, `Name G-P (total)` subtitle, 4.5 s TTL) driven by
  `updateSpectatorCamera`; `drawSpectatorHUD` draws the card with the scoring
  team's county-colour bar in place of the context line.
- Tests: `test_score_card` in both C tactical suites; 3 new tests in
  `spectatorCameraMap.spec.ts`. Locked specs (`presentationIsolation`,
  `matchRecording`, `broadcastPresentation`) pass untouched; `tsc --noEmit`
  clean; both C `main.c` files pass `gcc -fsyntax-only` against raylib 6.2.

Deferred honestly: spectator instant replay (needs snapshot-render design;
human `replayDirector` unaffected), `quarterSummary` in spectator (small
follow-up), ceremony sequences beyond phase labels, player-ID lower-thirds in
spectator. Director hard cuts deliberately remain human-mode only — smooth
event-driven spectator framing is the #1031–#1033 fix. #695 remains **open**
(human acceptance criterion outstanding).

### Regression + CI sweep on `main` @ `5d92abd5` (before this slice)
- Gaelic `make test`: exit 0. Hurling `make test`: exit 0. Aussie full vitest:
  **607 passed / 3 skipped** (93 files passed, 2 skipped).
- `match-recording` workflow manually dispatched on `main`
  (`capture_seconds=60`, run `51159956022`): **Hurling 60 s ✔**; **Gaelic ✘**
  failed in the "Install build and encoding dependencies" step — first setup
  step, before any build (step-level evidence; log download unavailable);
  Aussie job cancelled after the failure. Re-dispatched as run `51161404118`
  (in progress at commit time) — if Gaelic fails at the same step again it is
  systematic runner provisioning, not a flake, and needs a workflow fix.
- #1007 slice 3 (annotated capture regression reports) already landed on
  `main` via PR #1042 during this work.

## 5. #1030 Stage 1 — trustworthy recordings (2026-12-22, user review programme)

Sequence gate: trustworthy capture first, then shared biomechanics (#1045 /
#1046), then sport skills (#1046 / #1047), then visuals (#691), televised
presentation validation, then #1007/#698 proof. This slice lands Stage 1 only.

- **Pinned-matrix identity fixed.** `shared/acceptance/capture_scenarios.json`
  previously pinned shorthand camera IDs (`legacy` / `broadcast`) that never
  matched recorder-emitted `cameraPathId` values, so every named capture failed
  `pinned-scenario`. The registry now pins the exact emitted IDs:
  `fixed-broadcast-side` (Gaelic/Hurling, seed 424242, 960×540) and
  `broadcast-camera-view:broadcast` (Aussie, seed 20261030, unified to 960×540
  for full recordings). Recorder `--record-camera broadcast` now drives the
  C spectator/broadcast path instead of the legacy director for named captures.
- **Same-seed determinism now gates.** Per-sport 60 s pinned baselines live in
  `shared/acceptance/pinned_baselines/` (Gaelic/Hurling recorded locally with
  the rlsw recorder at seed 424242; Aussie via recorder-setup replication —
  sim hash `debb6769…` cross-checked against the #1030 CI value). Full 60 s
  report steps pass `--baseline` and fail the job unless `pinned-scenario` and
  `sim-trace-determinism` both pass; evidence-mode reports (exit 0) remain for
  PR smokes and off-matrix captures.
- **Screening verdicts stay evidence, honestly.** On the Stage-1 baseline
  captures the broadcast camera reports framing snaps (Gaelic ≈226°/s @5 fps /
  up to ≈966°/s in the 15 fps-adjusted diagnostic; Hurling ≈335°/s) and
  player-visibility means of 21.8% / 15.3% against an 85% threshold written
  for a different framing intent. These are Stage-5 camera/threshold
  recalibration items (#1031/#1032/#1033 + #695), deliberately **not** gated
  here and thresholds deliberately **not** weakened silently.
- Human visual review still pending everywhere; green tooling is not approval
  of movement or camera quality (#1045/#1046/#1047 remain the next priorities).

## 6. #1045 Stage 2 slice 1 — locomotion measurement + cadence/excursion fixes

Detail: `docs/LOCOMOTION_AUDIT_1045.md`. FK-measured authored gait speeds exposed
stale runtime constants in both C games and wrong `preferredSpeed` estimates in
Aussie. Fixed: cadence capped at authored ground speed (backward skating at walk
speeds eliminated; Hurling slip ≈0 across 1–9 m/s), measured cycle-distance tables,
45° foot-excursion cap in `stretchLeg`/Aussie plant-IK (near-split fix), AFL
preferredSpeed corrections with regenerated motion assets. Gaelic sprint slip
(+4.7 m/s at 9 m/s) is asset-bound — no shipped clip authors above ~2.9 m/s;
asserted as a visible gap in `test_locomotion_audit.py`, needs Sprite Forge
sprint-speed clips (#691). Same-seed sim/event hashes identical before/after
(presentation-only). Human review still pending; #1045 remains open.
