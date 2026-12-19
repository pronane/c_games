# Arena FC — technical audit, gap analysis and implementation plan

**Audit date:** 15 December 2026  
**Repository:** pronane/c_games, default branch main  
**Scope:** arena-fc source, assets/manifests, build/test documentation, current open issues and the product-reference decision.  
**Audit branch:** audit/arena-fc-technical-audit-2026-12-15

## Executive decision

Arena FC has moved beyond a simple prototype. It has a deterministic C# football simulation, a real Arena Motion Engine, an optional learned-motion inference path, a Sprite Forge player/animation pipeline, a Godot presentation client, a reduced GDScript browser edition and private-room authoritative multiplayer.

It has **not** demonstrated eFootball 27 / FC 25 quality or release readiness. The largest remaining gaps are the quality of the complete 11v11 experience: natural locomotion and contact, credible team AI, reliable match flow, visual fidelity and a verified product/release pipeline.

The latest recorded owner decision is in [#741](https://github.com/pronane/c_games/issues/741): eFootball 27 is now the primary look-and-feel reference; FC 25 is secondary. This report follows that decision. The game remains original and must not copy proprietary assets, code, branding or likenesses.

**Overall judgement:** retain the current architecture. Do not rewrite MatchCore or replace AME wholesale. Prioritise an automated match-quality harness, resolve existing quality-gate failures, then improve motion/ball/AI together against deterministic scenarios. Add product modes only after a repeatable core-match quality gate passes.

## 1. Audit method and confidence

Inspected current main-branch source and issue tracker, including:

- Core simulation: [Scripts/Core/Match.cs](https://github.com/pronane/c_games/blob/main/arena-fc/Scripts/Core/Match.cs).
- Motion selection: [MotionEngine.cs](https://github.com/pronane/c_games/blob/main/arena-fc/Scripts/Core/Animation/MotionEngine.cs).
- Learned inference: [LearnedMotion.cs](https://github.com/pronane/c_games/blob/main/arena-fc/Scripts/Core/Animation/LearnedMotion.cs).
- Godot rig integration: [SoccerClipRig.cs](https://github.com/pronane/c_games/blob/main/arena-fc/Scripts/Godot/SoccerClipRig.cs).
- Player manifest: [soccer_player_manifest.json](https://github.com/pronane/c_games/blob/main/arena-fc/Data/soccer_player_manifest.json).
- LMM v2 evaluation: [lmm_v2_report.json](https://github.com/pronane/c_games/blob/main/arena-fc/Data/models/lmm_v2_report.json).
- [README](https://github.com/pronane/c_games/blob/main/arena-fc/README.md), [TEST_REPORT](https://github.com/pronane/c_games/blob/main/arena-fc/TEST_REPORT.md), [ONLINE](https://github.com/pronane/c_games/blob/main/arena-fc/ONLINE.md), existing parity roadmaps and relevant open issues.

This is a source-and-documentation audit, not a claim that I executed the game or CI on this machine. README and TEST_REPORT contain historical execution records; those are not treated as current-main test results. Where a capability is present in code but its acceptance evidence is absent or stale, it is classified as **implemented, validation incomplete**, not complete.

## 2. Current capability inventory

| System | Source evidence | Assessment | Remaining gap |
|---|---|---|---|
| Deterministic football core | Match.cs; PlayerState/action state; fixed-step engine | Substantial implementation | Current CI baseline and full match behaviour must be re-proven on main |
| Ball/gameplay actions | MatchCore action, ball and event state; passing/shooting/duels/keeper paths | Broad mechanics implemented | Quality, skill/attribute effects, first-touch and receiver behaviour |
| Rules/restarts | MatchCore rules and restart/event state | Broad rules coverage | Law-set audit, edge cases, restart deadlocks and AI-induced statistical realism |
| AME clip selection | MotionEngine.cs: deterministic selection, query cadence, gait dwell, phase/contact logic | Real implementation | Corpus provenance/coverage, grounded motion, stable match-scale quality |
| Learned motion | LearnedMotion.cs; SoccerClipRig optional LMM loader and database fallback | Trained model and runtime path exist | A/B acceptance is not met; runtime-tier and match-scale evidence needed |
| Player asset pipeline | Manifest: 18-bone skeleton, 13 variants, 698 entries | Substantial asset integration | 698 manifest entries are not 698 independently QA-approved motions; identity, deformation, kit and LOD quality remain |
| Stadium/presentation | Godot world, player/ball rendering, cameras, HUD | Functional presentation layer | Measured eFootball 27 visual gap and hardware budgets |
| Browser | Separate GDScript/WebGL edition | Useful reduced tier | Not feature-equivalent to full C# desktop/11v11 |
| Online | WebSocket server, authoritative Match, reconnect/host migration/rollback docs and code | Private multiplayer implemented | Authentication, rate limiting, abuse prevention, operations and ranked security |
| Modes/product | GameMode enum and mode-specific classes/routes exist | Partial product breadth | Class/menu presence is not complete playable mode acceptance |
| Release readiness | Build/export scripts and historical reports | Useful tooling foundation | Fresh SHA-specific matrix, signed builds, device testing, save migration, accessibility and security |

### 2.1 Football simulation

MatchCore is the correct architectural centre: deterministic and engine-independent, with simulation state and action intent kept separate from Godot presentation. Source state includes first-touch quality, dribble/shield state, tackle state, action intent/contact timing, tactical-role hysteresis and player attributes.

This is a strong foundation. The risk is that the feature inventory overstates match quality. A pass method existing does not prove the receiving player moves into a sensible lane; a formation existing does not prove the team keeps its shape; a tackle resolving does not prove the duel looks or feels credible.

There is a concrete AI/rules warning: [#517](https://github.com/pronane/c_games/issues/517) records approximately 42–49 offsides per match in its measured scenario, versus a stated real-football band of 2–6. Skipping offside receivers reduced the count to 3.7 but increased goals and shots, showing that the defect also involves box defending, cross frequency and back-line behaviour. [#570](https://github.com/pronane/c_games/issues/570) separately documents false offside stoppages after a Law 11 change. These must be solved as a connected scenario, not by tuning a single whistle threshold.

[#520](https://github.com/pronane/c_games/issues/520) records a PR gameplay-recording gate failure with zero possession changes while a push run passed. The issue correctly says an unexplained retry is not a fix. The recording gate needs provenance and deterministic reproduction before it can be trusted.

### 2.2 Arena Motion Engine

MotionEngine.cs contains more than a selector stub: deterministic clip loading/ordering, speed/turn/ball/intent conditioning, approach-to-ball state, query cadence, minimum gait dwell, phase matching, crossfade, contact metrics and footstep/plant state. The Godot rig adds imported skeleton/clip playback, inertial transition handling, IK and optional learned locomotion.

The critical gap is measured motion quality and coverage. A motion engine can be architecturally sound and still produce sliding, phase pops, foot skating, wrong contact timing or visually repetitive movement. #340–#347 and #384–#386 remain the correct workstream; this audit does not recommend recreating PR #271 foundations.

### 2.3 Learned Motion Matching: implementation exists; acceptance is not met

The LMM v2 report records 22,659 frames from 508 clips, 60,000 training iterations, an RTX A4000 training environment, and 2,658,719 model-weight bytes versus a 12,507,768-byte database.

The report's A/B results:

| Metric | Database | LMM v2 |
|---|---:|---:|
| Mean foot slide | 315.1 cm/s | 233.3 cm/s |
| P90 foot slide | 856.0 cm/s | 678.6 cm/s |
| P99 pose pop | 46.7 cm | 15.4 cm |
| Speed tracking error | 1.56 m/s | 1.11 m/s |
| Jumps per second | 2.08 | 7.18 |

LMM v2 improves the reported measures against the database, especially pose pops, but the absolute foot-slide values remain poor for grounded locomotion and the jump rate is materially higher. The report's “within noise” language compares v2 with v1 for speed/jumps; it must not be read as parity with the database. This model should remain optional/experimental until the agreed quality and performance gate passes. Keep database fallback and prove identical authoritative state hashes with LMM on/off.

### 2.4 Player assets and corpus

The current soccer_player_manifest.json contains 698 entries and 13 variants, on an 18-bone skeleton. SoccerClipRig loads a Sprite Forge sculpted GLB and clip library where available and retains the procedural rig fallback.

Do not use the raw manifest entry count as the accepted motion-corpus count. Entries may be aliases, source families, retargeted variants or otherwise not independently valid for each action/condition. #340 must report provenance and coverage by action, direction, speed, turn, ball state, role and contact. #384's 3,000-clip target is a future corpus objective, not current achieved capacity.

### 2.5 Graphics and product

The current visual gap is quantified in #741 (5 Dec 2026, 1280 px, Forward+ GPU baseline):

- Smooth-edge share: Arena 0.43 vs eFootball 27 0.81 and FC 25 0.87.
- Grass brightness: Arena 94 vs eFootball 109.
- Colourfulness: Arena 38 vs eFootball 41.
- Player screen height: Arena 4.7% vs eFootball approximately 8–10%.
- Face/skin response: waxy/orange close-up appearance remains noted.

This makes visual parity a measurable engineering problem. #734–#739 are the relevant implementation work. Do not claim photorealism or eFootball-level visuals today.

Online play is documented as working for private rooms, but ONLINE.md explicitly says there is no built-in authentication, rate limiting or TLS in the server itself. Ranked/competitive service must remain blocked by #377 until command validation, abuse boundaries, latency/loss/reconnect and operational controls pass.

## 3. Documentation and tracker contradictions

The previous README described all players as procedurally generated low-poly figures, said there was no advanced IK/motion capture, claimed online multiplayer was not implemented, and described only the old run-cycle/kick/tackle animation path. That no longer matches the current source. It also advertised fixed assertion counts as though current, while TEST_REPORT.md itself warns that the published counts are historical.

The README has been corrected on the audit branch to describe the imported Sprite Forge player/clip path plus procedural fallback, AME and optional LMM, current manifest counts, reduced browser edition, private online limits, and the distinction between historical test evidence and current-main verification.

The project has multiple overlapping parity trackers. #329 remains the root engineering epic, #337 is the source inventory deliverable, and #741 is the latest owner decision/reference baseline. Keep #741 as the visual/gameplay reference decision; do not create a competing FC 25-only objective. The root epic should point to this audit and make its reference hierarchy explicit.

## 4. Six implementation gates — automated evidence only

**No human review is a required gate.** Screenshots/video may be generated as machine evidence, but pass/fail must be determined by reproducible metrics, tests and CI. A human may inspect artifacts optionally; a release cannot depend on subjective sign-off.

All thresholds below are proposed starting acceptance targets. The first implementation must record a baseline on a named machine/renderer and freeze fixture seeds/configuration. If a metric's unit or capture method changes, version the metric and rebaseline transparently; never silently loosen a threshold to make a run pass.

### Gate 0 — Reproducible source, assets and CI

**Implementation**
1. Add one orchestrator that runs existing Python asset checks, manifest bake check, .NET core tests, Godot headless self-tests, Browser Edition tests, network tests and seeded match scenarios.
2. Every job writes a machine-readable result with repository SHA, toolchain versions, OS/renderer, seed, scenario/config ID, command, exit code and artifact paths.
3. Fail closed: skipped/missing required jobs, stale SHA evidence, missing provenance, test discovery failures and zero/empty gameplay telemetry are failures.
4. Keep platform tiers explicit: full native game, reduced browser game, and signed/device-certified release targets are separate claims.

**Automated pass criteria**
- Clean checkout builds the documented target from the exact candidate SHA.
- All required test jobs pass on that SHA; no required job is skipped or inherited from another SHA.
- Asset/clip/model provenance and schema validators pass.
- A deterministic fixture replay produces the same authoritative final state hash on two clean runs.
- Build manifest includes hashes for every shipped executable/model/asset package.

**Evidence:** CI summary JSON, logs, build manifest, asset report, replay hash report. This gate replaces outdated README assertion-count claims with current SHA-specific evidence.

### Gate 1 — AME, grounded motion and action contact

**Implementation**
1. Build a fixed motion scenario suite: idle, walk, jog, sprint, acceleration, braking, left/right cuts, 180-degree reversal, backpedal, strafe, ball approach, first touch, pass, shot, header, tackle and keeper dive.
2. Run each fixture with conventional database matching and LMM, at 30/60/120 render FPS while simulation remains fixed-step.
3. Export per-frame root transform, desired velocity, actual rig velocity, foot contact state, sole transform, pelvis correction, clip ID/phase, contact frame, pose delta and query time.
4. Add a 22-player stress run and a presentation-on/off state-hash equivalence test.

**Proposed automated acceptance**
- During stance windows, planted-foot slide: mean ≤ 5 cm/s, P95 ≤ 15 cm/s; sole penetration ≤ 2 cm; no foot stretch beyond documented rig reach tolerance.
- Locomotion root-speed tracking error: mean ≤ 0.20 m/s and P95 ≤ 0.40 m/s in controlled fixtures.
- Pose discontinuity at transitions: P99 ≤ 5 cm root/major-joint displacement after removing expected root travel.
- No repeated gait clip thrash: ≤ 1 locomotion clip change per second during steady-state fixtures; no phase reset when continuing the same loop.
- Action-to-ball visual contact within ±1 rendered frame of the authoritative contact tick; ball release/capture remains exactly on its simulation tick.
- 22-player AME CPU cost P95 ≤ 5 ms/frame on the declared minimum desktop reference machine; report p50/p95/p99 and memory.
- LMM must meet or beat database on the agreed composite quality score, with no individual critical metric regressing by more than 5%; jumps/second must stay within 10% of database on matched scenarios.
- Authoritative match hashes are byte-identical with AME/LMM enabled and disabled.

**Evidence:** per-fixture JSON/CSV, comparison report, deterministic render frames/video, profiler report, state hashes. LMM stays opt-in until this gate passes.

### Gate 2 — Ball, player control and rules

**Implementation**
1. Add scripted fixtures for receiving under no pressure/pressure, first-touch direction, short/long/lofted/through pass, cross, shot types, tackle, shielding, goalkeeper save and restart.
2. Record action input tick, player state, ball state/velocity, target, pressure, skill attributes, outcome, possession owner and event sequence.
3. Run matched seeds for Competitive and Authentic profiles; verify online server and offline MatchCore produce the same authoritative result.
4. Add Law 11 fixtures for level/behind-ball receivers, active involvement, line position, cross targets and defenders contesting the ball.

**Automated acceptance**
- Every action has a golden scenario with expected state/event sequence and no NaN, teleport or deadlock.
- Input-to-action and input-to-velocity latency are measured in simulation ticks and remain within documented profile-specific bands.
- Pass completion, interception, shot-on-target and save rates fall within frozen fixture bands derived from reference capture/real-football benchmark data; no fixture may pass by removing defenders or disabling interceptions.
- Ball trajectories are continuous; speed/direction changes are bounded by the action's declared impulse and physical constraints.
- Action contact timing passes Gate 1; ball state is authoritative and deterministic.
- Offside test suite covers at least level, behind ball, ahead-but-not-active, active interference, cross and rebound cases.
- In 90-minute-equivalent seeded AI matches, offside count is 2–6 per match on the benchmark profile; goals/shots must not exceed the frozen baseline by more than 5% merely to reach that band.
- Repeat each fixture over at least 32 fixed seeds; online/offline state hashes and event logs match.

**Evidence:** scenario JSON, distribution report, replay files and server/client comparison.

### Gate 3 — Team AI and tactical football

**Implementation**
1. Export all 22 player positions, velocities, roles, tactical assignments, possession phase and ball state at 10 Hz.
2. Implement scenario fixtures for build-up, wide attack, central attack, overlap, underlap, third-man run, defensive block, press trigger, counterpress, retreat, counterattack and shape recovery.
3. Analyse team width/depth, line spacing, compactness, passing-lane options, support distance, offside line, role churn and time-to-regain-shape.
4. Run at least three formations and multiple tactical styles under fixed seeds.

**Automated acceptance**
- Each formation/tactic has a declared target band for width, depth, line height and compactness; attack and defence shapes are measurably distinct.
- At least one valid forward, lateral and backward passing option is available to the ball carrier in designated support scenarios for ≥ 90% of eligible frames.
- Role assignment is deterministic; no player changes tactical role more than twice in a 5-second steady phase unless a documented event triggers it.
- Defensive press fixtures show one primary presser, at least one cover/support defender and a protected central lane; no ball-side pile-up beyond the configured player cap.
- After a turnover, players select counterpress or retreat according to tactic; team shape recovers to its target band within 8 seconds in controlled fixtures.
- Offside rate and attacking outcomes also pass Gate 2; AI cannot game the metric by refusing to attack.
- Same seed/input log yields identical tactical decisions and replay hash.

**Evidence:** team-shape telemetry, scenario outcomes, replay logs and automated JSON/plots.

### Gate 4 — Visual presentation and performance

**Implementation**
1. Finish #739 as a one-command GPU render job: import/build, standard match shots, fixed player close-ups facing both directions, 20-second deterministic clip, image metrics and a JSON report.
2. Use a fixed camera, resolution, lighting, player, animation, frame range and renderer. Include broadcast and close-up shots.
3. Measure edge smoothness, player frame height, grass brightness/colourfulness, skin hue, kit/body gap, silhouette consistency, temporal flicker, texture aliasing and frame-time.
4. Add named hardware tiers and run Forward+ on GPU; Compatibility/mobile/browser checks remain separate.

**Automated acceptance**
- Smooth-edge share ≥ 0.75 initially, with target progression towards eFootball's recorded 0.81; no regression between candidate and baseline.
- Player screen height 8–10% in the fixed broadcast camera test.
- Grass brightness and colourfulness within ±10% of eFootball reference metrics under the same capture transform.
- Skin-patch hue/saturation within a declared natural-skin measurement envelope; no orange cast beyond tolerance.
- Kit/body gap median ≤ 1.5 cm per identity; no mesh self-intersection above declared pixel/geometry tolerance.
- Deterministic repeated renders have SSIM ≥ 0.995 on static regions and bounded temporal flicker on animated regions.
- Frame-time p50/p95/p99 and memory budgets pass on named minimum/target hardware; do not claim 60 FPS without measurements.
- All evidence is generated and scored automatically. No human visual approval is a blocking acceptance criterion.

**Evidence:** render JSON, screenshots/contact sheet, 20-second clip, hardware/profiler report and reference metric version.

### Gate 5 — Product, online and release readiness

**Implementation**
1. Define shipped scope per tier: Kickoff, training, tournament/career, local co-op, browser subset and online private/ranked are distinct capabilities.
2. Add save schema migration/backup/restore tests; mode lifecycle tests; accessibility/control-map tests; signed build/export tests.
3. Expand network chaos tests for 0/2/5% packet loss, 50/100/200 ms latency, jitter, duplicate/out-of-order input, reconnect, host migration, server restart and invalid/malicious commands.
4. Add soak tests and server resource/room limits. Ranked play remains disabled until the security profile is green.

**Automated acceptance**
- Each advertised mode completes a full automated lifecycle: create, play, save, load/restart, finish and return to menu; no class/menu-only acceptance.
- Save migrations pass from every supported prior schema; corrupt saves recover without destroying the last valid backup.
- Private online matches stay authoritative and recover within the declared reconnect window; invalid inputs/commands are rejected and logged.
- Ranked eligibility is false unless authentication, rate limits, abuse tests, result validation and operational telemetry all pass.
- Per-platform clean build, launch smoke test, input test, memory/frame-time report and artifact hash pass for every claimed platform. Unsigned exports are labelled development builds, not store-ready releases.
- Required workflows pass on the exact release SHA; no skipped job is counted as success.
- Licensing/provenance and asset-manifest checks pass.

**Evidence:** platform matrix, build manifests, save migration report, network chaos/soak report, security test report and release SHA.

## 5. Top 20 implementation priorities

Priority is based on player impact, dependency and risk. Existing issues are reused wherever possible; do not create duplicate tickets.

| Rank | Work | Existing tracker | Why now / concrete output |
|---:|---|---|---|
| 1 | Establish trustworthy current-main source/CI baseline | #337, #378 | SHA-specific inventory and non-skippable CI result; resolve README/test-report drift |
| 2 | Fix/reproduce zero-possession recording gate | #520 | Make gameplay recordings deterministic and trustworthy; retain failing artifacts |
| 3 | Build shared automated match acceptance runner | #924, #378 | One command creates scenario telemetry, replay hashes and machine-readable gate results |
| 4 | Motion corpus provenance and coverage audit | #340 | Distinguish manifest rows from quality-approved, rights-safe unique clips |
| 5 | Fix grounded feet, gait continuity and root tracking | #343, #342, #341 | Reduce sliding, phase resets and visible treadmill movement |
| 6 | Validate LMM against database and keep it opt-in | #385 | Reconcile reported A/B metrics; set hard quality/runtime budgets |
| 7 | End-to-end action/contact synchronisation | #344 | Pass/shot/header/trap/tackle/keeper ball contact aligns to authoritative tick |
| 8 | Scale corpus only to measured coverage holes | #384 | Reach 3,000 QA-approved clips only with provenance and per-class coverage |
| 9 | Movement responsiveness and profile tuning | #348 | Distinct deterministic Competitive/Authentic movement |
| 10 | Passing/receiver intelligence and ball control | #351 and related M2 issues | Better pass lanes, first touch, manual aim, interception and skill effects |
| 11 | Close offside/cross/box-defending defects | #517, #570, #355, #363 | Realistic offside distribution without inflating goals/shots |
| 12 | Roles and fluid attack/defence formations | #361 | Measured shape differences, stable role assignment |
| 13 | Coordinated support and attacking runs | #362 | Third-man, overlap, underlap and receiver options |
| 14 | Defensive block and pressing | #363 | Cover, press triggers, no pile-ups, compactness |
| 15 | Transition and recovery behaviour | #364 | Deterministic counterpress/retreat and shape recovery |
| 16 | Player individuality and attribute effects | #365 | Attributes affect relevant behaviours without hidden boosts |
| 17 | Automate eFootball visual comparison | #739, #734, #735 | One-command fixed render, metric report and no subjective blocking review |
| 18 | Player identity, face/kit fit and deformation | #367, #736, #737 | Per-identity mesh/skin/kit QA and performance budgets |
| 19 | Stadium/camera/replay presentation and tier budgets | #368, #369, #390, #391 | Measured visual/performance quality across native/browser tiers |
| 20 | Online security and release evidence | #377, #378, #396 | No ranked service before security; reproducible signed/device-tested release |

## 6. Issue and documentation changes

- **#329:** keep as root parity epic; update reference hierarchy to eFootball 27 primary / FC 25 secondary per #741, remove stale PR/CI status and link this audit.
- **#337:** attach this report as source inventory deliverable; #924 is the implementation ticket for deterministic scenario telemetry; keep #337 open until the inventory output and exact-SHA CI evidence are committed.
- **#378:** human visual review/sign-off has been removed as a required gate. The issue now specifies the automated Gate 0–Gate 5 programme and fail-closed exact-SHA evidence; #924 implements the deterministic scenario-runner foundation.
- **#385:** distinguish “trained and loadable” from “accepted”; record LMM v2 numbers and keep model experimental until Gate 1 passes.
- **#739:** define a fully automated GPU render-and-measure job; no manual review as acceptance.
- **#520:** retain as a blocker until zero-possession failure is reproduced/explained with artifacts and a regression test.
- **#539:** mark FC 25 as secondary reference and link #741 as current primary look-and-feel objective.
- **#517/#570:** keep linked to Gate 2/3; resolve cross-selection, box-defending and false-offside issues together.

## 7. Risks and explicit non-goals

- Do not replace the simulation architecture or rewrite the motion engine merely to make the roadmap look new.
- Do not treat model size, clip count, class presence, menu presence or a green test stub as product completion.
- Do not compare visual metrics across different camera/resolution/renderer/lighting settings.
- Do not use proprietary game assets, motion data, player likenesses, branding or code.
- Do not enable ranked multiplayer while the server lacks the required security controls.
- Do not claim current platform support from historical exports; signed device-level evidence is required.
- Do not make human review a required pass condition. Automated measurements and tests are the release gates.

## 8. Definition of “close to the goal”

Arena FC can claim the core football-game objective is substantially achieved only when Gates 0–4 pass on the same release candidate SHA across declared native target hardware, and Gate 5 passes for every mode/platform actually advertised in that release. Until then, describe the project accurately as a feature-rich technical prototype/early game with substantial implemented systems and outstanding gameplay-quality and release work.
