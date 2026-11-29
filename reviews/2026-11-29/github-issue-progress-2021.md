# GitHub issue progress after the latest `main` pull

**29 November 2026, 20:21 UTC** · [Changes on `main`: `e497509` → `46cb0be`](https://github.com/pronane/c_games/compare/e49750961ded4c69c12cb3fc66e358ec4db009aa...46cb0be0251dc97af4dd0829e4192782efa17924) · [All 214 issues (CSV)](issue-inventory-2021.csv)

**Five PRs merged since [15:50](github-issue-progress-1550.md). One task closed: Arena FC defending [#363](https://github.com/pronane/c_games/issues/363).** The other 213 issues kept their previous states; none was added, removed or reopened. The backlog fell from **176 to 175 open tasks**. Completion went from **9/185 (4.9%) to 10/185 (5.4%)**. Across the longer window since [14:51](github-issue-progress.md), two tasks were added and two completed, leaving the open task count back at 175.

## Current project totals

| Project | All issues (open / closed) | Open epics | Done tasks | Open tasks | Closed duplicates | Tasks complete |
|---|---:|---:|---:|---:|---:|---:|
| Arena FC · [#329](https://github.com/pronane/c_games/issues/329) | 68 (54 / 14) | 7 | 9 | 47 | 5 | 16.1% |
| Shared Sports Engine · [#278](https://github.com/pronane/c_games/issues/278) | 57 (57 / 0) | 1 | 0 | 56 | 0 | 0% |
| Sprite Forge · [#412](https://github.com/pronane/c_games/issues/412) | 57 (56 / 1) | 9 | 1 | 47 | 0 | 2.1% |
| Aussie Rules 3D · [#479](https://github.com/pronane/c_games/issues/479) | 30 (30 / 0) | 7 | 0 | 23 | 0 | 0% |
| Gaelic Football 3D | 2 (2 / 0) | 0 | 0 | 2 | 0 | 0% |
| **Repository** | **214 (199 / 15)** | **24** | **10** | **175** | **5** | **5.4%** |

The **199 open issues** comprise 175 tasks and 24 parent issues (four programmes and 20 workstream epics). The **15 closed issues** comprise ten completed tasks and five duplicates. Percentages count completed tasks divided by completed plus open tasks; they do not estimate effort or game readiness.

## What the five merges delivered — and did not deliver

| Area | Now on `main` | Still open |
|---|---|---|
| Arena FC defending | [PR #521](https://github.com/pronane/c_games/pull/521) closed #363: defenders react to pressing triggers, cover passing lanes, mark runners and challenge crosses. Its 16-match benchmark reports offsides **49 → 38** per match; shots **93 → 98**. | The cross-target filter in [#517](https://github.com/pronane/c_games/issues/517#issuecomment-7258607991) is **not** in the merge. In a separate experiment it cut offsides to about four but raised goals to about 13; the follow-up depends on [passing tempo #351](https://github.com/pronane/c_games/issues/351). |
| Arena FC recording QA | [PR #522](https://github.com/pronane/c_games/pull/522) changed how the check judges possession changes: per 30 seconds of play, with shorter clips reported rather than failed on that count. | [#520](https://github.com/pronane/c_games/issues/520) is still open. Changing the check is not a diagnosis of why the original PR and push recordings differed. Reconcile those runs before closing it. |
| Aussie Rules | [PR #514](https://github.com/pronane/c_games/pull/514) merged the four pressure fixtures, tackle diagnostics and camera baseline. The [four-scenario capture run](https://github.com/pronane/c_games/actions/runs/46280397737) passed on the merged PR head. | [Camera PR #524](https://github.com/pronane/c_games/pull/524) is a **separate, unmerged** candidate. Check the action scale, contest visibility and lens transitions on its own footage; #481, #486 and #491 remain open. |
| Gaelic Football and shared motion | [PR #519](https://github.com/pronane/c_games/pull/519) merged the kick-timing tests and reusable `am_action_step_events` helper. [PR #523](https://github.com/pronane/c_games/pull/523) added a rendered real-input kick fixture and three kickout-plan launch tests. At 30 Hz both kicks released once, at **0.933 s for Meshy vs 0.300 s for legacy**. | This measures a timing difference; it does not fix it. [#510](https://github.com/pronane/c_games/issues/510#issuecomment-7261961320) and [#511](https://github.com/pronane/c_games/issues/511#issuecomment-7261961682) still need contact/gait review. The shared helper detects clock boundaries, not foot placement; launch tests do not establish team shape or restart outcomes for #306/#307. |

**Shared-engine priority:** the engine still has the largest queue (56 open tasks). [#279](https://github.com/pronane/c_games/issues/279) is open, unassigned and has no prerequisite. Its required repository inventory and baseline documents are not on this `main`. Start there, then use [#280](https://github.com/pronane/c_games/issues/280) for deterministic baselines and resolve [subsystem ownership #408](https://github.com/pronane/c_games/issues/408) and the [WebAssembly decision #405](https://github.com/pronane/c_games/issues/405) before approving [the architecture #281](https://github.com/pronane/c_games/issues/281).

## All 35 work areas

These rows count tasks only. M3 tactics is the only area whose counts changed: **0 done / 8 open → 1 done / 7 open**. The [CSV](issue-inventory-2021.csv) gives the exact issue titles, statuses and links for every row. Filter by `area`, `kind = task` and `state = open` for the outstanding list.

### Arena FC

| Area | Done | Open | Remaining work or outcome |
|---|---:|---:|---|
| [M0: Baselines and architecture](https://github.com/pronane/c_games/issues/330) | 4 | 3 | Capability inventory, sport profiles and the on-demand GPU benchmark. Recovery, repeatable baselines and CI are the four closures (#336, #338, #339, #382). |
| [M1: Motion and animation](https://github.com/pronane/c_games/issues/331) | 0 | 11 | Clip provenance and scale, motion matching, planted feet, action contacts and runtime budgets. |
| [M2: Football mechanics](https://github.com/pronane/c_games/issues/332) | 4 | 6 | Movement, dribbling, passing tempo, ball roll, fatigue and refereeing. Receiving, shooting, tackling and goalkeeping are the four closures (#350, #352–354). |
| [M3: Tactics and controls](https://github.com/pronane/c_games/issues/333) | 1 | 7 | Pressing and cover #363 closed. Formations, attacking runs, transitions, play styles, controls and the cross/offside follow-up remain. |
| [M4: Presentation and platforms](https://github.com/pronane/c_games/issues/334) | 0 | 9 | Player and stadium visuals, broadcast, HUD, audio, platform budgets and reference-footage comparison. |
| [M5: Modes, online and release](https://github.com/pronane/c_games/issues/335) | 0 | 10 | Career, competitions, training, match analysis, matchmaking, original content, sharing and release checks. |
| [Standalone: Gameplay recording QA](https://github.com/pronane/c_games/issues/520) | 0 | 1 | Explain the PR/push discrepancy in the original possession recording; reconcile the acceptance criteria with the new gate. |

### Shared Sports Engine

| Area | Done | Open | Remaining work or outcome |
|---|---:|---:|---|
| M0: Discovery and ownership | 0 | 5 | Inventory and baselines, Arena FC compatibility, subsystem ownership and architecture decisions. |
| M1: Contracts and simulation | 0 | 8 | IDs, units, geometry, fixed tick, deterministic state, events, replay and native/WebAssembly boundaries. |
| M2: Shared gameplay and AI | 0 | 10 | Movement, contact, ball/possession models, perception, team decisions, formations, fatigue and input. |
| M3: Animation and motion | 0 | 9 | Manifest and provenance, trajectory extraction, matching, blending, contact IK, paired motion and performance. The merged clock diagnostic is only one input. |
| M4: Gaelic client | 0 | 4 | GAA laws, Gaelic actions, tactics and the raylib adapter (#304, #306, #307, #310). |
| M4: Aussie client | 0 | 4 | AFL laws, marks and contests, tactics and the three.js adapter (#305, #308, #309, #311). |
| [M0/M4: Hurling client and shared GAA layer](https://github.com/pronane/c_games/issues/404) | 0 | 1 | Extract the common Gaelic-games layer and integrate Hurling rather than maintaining a fork. |
| M4: Cross-client and sport systems | 0 | 4 | Cross-language conformance, officiating, scoring-target behaviours and contextual training. |
| M5: Presentation, competitions and saves | 0 | 6 | Broadcast and audio, competitions/progression, roster and stadium assets, settings and save migration. |
| M0/M5: Netplay | 0 | 3 | Audit existing netplay, decide session authority and prove multiplayer after determinism checks. |
| M5: CI and release QA | 0 | 2 | Set the build matrix, contribution checks, device budgets, accessibility and regression gates. |

### Sprite Forge

| Area | Done | Open | Remaining work or outcome |
|---|---:|---:|---|
| [1: Extraction and output contracts](https://github.com/pronane/c_games/issues/413) | 0 | 5 | Remove cross-folder dependencies, version game-facing outputs and prove extraction works. |
| [2: Install and onboarding](https://github.com/pronane/c_games/issues/419) | 0 | 4 | Clean-machine setup, quickstart, first-run guidance and redistributable demos. |
| [3: Packaging and distribution](https://github.com/pronane/c_games/issues/424) | 0 | 5 | Repeatable tagged releases, desktop archives, pip package and engine add-ons. |
| [4: Documentation and positioning](https://github.com/pronane/c_games/issues/430) | 0 | 5 | README, workflow tutorials, verified engine matrix, comparisons and docs site. |
| [5: Licensing, provenance and trust](https://github.com/pronane/c_games/issues/436) | 0 | 6 | Code licence, credential hygiene, third-party notices, asset rights and capture consent. |
| [6: Quality and robustness](https://github.com/pronane/c_games/issues/443) | 0 | 5 | Cross-platform CI, in-engine export checks, capture regressions, diagnostics and minimum spec. |
| [7: Motion and content pipeline](https://github.com/pronane/c_games/issues/449) | 0 | 9 | Complete moves, bodies/kits, pack authoring, export/preview tools, motion QA and squad generation. |
| [8: Donations and sustainability](https://github.com/pronane/c_games/issues/457) | 0 | 8 | Set up support channels and reporting; decide early-access benefits and permitted paid extras. |
| [Standalone: Shipped-pack regression](https://github.com/pronane/c_games/issues/474) | 1 | 0 | Tall-rig Gaelic clip regression fixed previously; no remaining task here. All 47 public-release tasks are still open. |

### Aussie Rules 3D

| Area | Done | Open | Remaining work or outcome |
|---|---:|---:|---|
| [A: Action and motion](https://github.com/pronane/c_games/issues/480) | 0 | 4 | Review disposal under pressure end to end, clip contacts, transition quality and foot drift. |
| [B: Contests and team play](https://github.com/pronane/c_games/issues/485) | 0 | 4 | Validate multi-seed tackle opportunities/outcomes, aerial entries, support and defensive cover. |
| [C: Camera, control and feedback](https://github.com/pronane/c_games/issues/490) | 0 | 3 | Review the ball and contest in motion, switching/controller response and umpire feedback. |
| [D: Laws and restarts](https://github.com/pronane/c_games/issues/494) | 0 | 3 | Verify prior opportunity, disputed rule interpretations, marks, scoring and return to play. |
| [E: Shared contracts and tooling](https://github.com/pronane/c_games/issues/498) | 0 | 3 | Agree cross-language diagnostics, reproducible asset builds and simulation/netplay reuse. |
| [F: Match acceptance and release](https://github.com/pronane/c_games/issues/502) | 0 | 6 | Test real devices, accessible controls and complete matches before expanding modes and content. |

### Gaelic Football 3D

| Area | Done | Open | Remaining work or outcome |
|---|---:|---:|---|
| [Action timing and contact](https://github.com/pronane/c_games/issues/510) | 0 | 1 | Review live Meshy/legacy release and ball alignment, including interruptions and frame-rate effects. |
| [Gait, foot planting and kit deformation](https://github.com/pronane/c_games/issues/511) | 0 | 1 | Inspect full-speed foot planting, gait and shorts deformation; capture generation is not visual acceptance. |

## Coverage and counting notes

- Pulled `origin/main` before querying all pages of open and closed repository issues; excluded PRs and compared every issue number with the [15:50 inventory](issue-inventory-1550.csv). Confirmed native sub-issue membership for Sprite Forge and Aussie Rules; the other workstreams use the same epic indexes and reporting assignments as the baseline. Benchmarks and test results cited above come from the linked PRs/runs, not new local playtests.
- Raw project-label memberships are Arena FC **69**, Shared Engine **57**, Sprite Forge **58**, Aussie Rules **30**. Intake #407 and joint ownership #408 have two project labels and are counted once under Shared Engine. The two unlabelled Gaelic issues #510/#511 are counted under Gaelic Football 3D. Shared-client tasks (including Hurling #404) stay under the engine. The other game/tool folders have no separately attributed issues, not necessarily no work.
- All 175 open tasks show GitHub status `Backlog` with no assignee. That metadata cannot distinguish active work from work not started: the two open PRs were [#524](https://github.com/pronane/c_games/pull/524) (Aussie camera) and [draft #469](https://github.com/pronane/c_games/pull/469) (Arena FC dribbling/ground-ball physics). Neither is counted as a completed task.
