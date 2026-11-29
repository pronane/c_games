# GitHub issue progress by project

Snapshot: 29 November 2026, 14:51 UTC · [`pronane/c_games` issues](https://github.com/pronane/c_games/issues?q=is%3Aissue) · `main` at [`514cc50`](https://github.com/pronane/c_games/commit/514cc5011d00a76c32a7d7b3a45a24d74fe3216f)

**8 of 183 tasks are marked complete (4.4%); 175 remain open.** The Shared Sports Engine has the largest queue (56 open tasks), followed by Arena FC and Sprite Forge (47 each). Together they account for 150 of the 175 open tasks.

## Project totals

| Project / programme | All issues (open / closed) | Open epics¹ | Done tasks | Open tasks | Closed duplicates | Tasks complete² |
|---|---:|---:|---:|---:|---:|---:|
| Arena FC · [#329](https://github.com/pronane/c_games/issues/329) | 66 (54 / 12) | 7 | 7 | 47 | 5 | 13.0% |
| Shared Sports Engine · [#278](https://github.com/pronane/c_games/issues/278) | 57 (57 / 0) | 1 | 0 | 56 | 0 | 0% |
| Sprite Forge · [#412](https://github.com/pronane/c_games/issues/412) | 57 (56 / 1) | 9 | 1 | 47 | 0 | 2.1% |
| Aussie Rules 3D · [#479](https://github.com/pronane/c_games/issues/479) | 30 (30 / 0) | 7 | 0 | 23 | 0 | 0% |
| Gaelic Football 3D · client issues under #278 | 2 (2 / 0) | 0 | 0 | 2 | 0 | 0% |
| **Repository** | **212 (199 / 13)** | **24** | **8** | **175** | **5** | **4.4%** |

¹ All four programme issues and all 20 workstream epics are open. They count as issues, but not as additional deliverables on top of their children.

² **Done** means GitHub closed the task as `completed`. Completion is **done ÷ (done + open tasks)**. The five duplicates are closed records, not delivered work. This measures issue closure, not effort or how much of a game is playable. An open task can have code on `main` and still lack acceptance evidence.

[Issue inventory (CSV)](issue-inventory.csv) lists every issue once, with its title, project, area, parent used for this report, state, closure reason and GitHub link. Filter `kind = task` and `state = open` for the remaining work behind any row below.

## Arena FC

| Workstream | Done | Open | What remains |
|---|---:|---:|---|
| [M0 · Baselines and architecture](https://github.com/pronane/c_games/issues/330) | 4 | 3 | Publish the current capability inventory [#337](https://github.com/pronane/c_games/issues/337), define reusable sport profiles [#383](https://github.com/pronane/c_games/issues/383), and make the desktop GPU benchmark repeatable on demand [#403](https://github.com/pronane/c_games/issues/403). |
| [M1 · Motion and animation](https://github.com/pronane/c_games/issues/331) | 0 | 11 | Audit and scale the clip library; improve motion matching, grounded feet, ball-contact timing and paired interactions; connect motion events to effects and meet runtime budgets. |
| [M2 · Football mechanics](https://github.com/pronane/c_games/issues/332) | 3 | 7 | Tune acceleration, dribble separation, passing pace, shooting and ground-ball physics; finish fatigue/substitutions and the refereeing audit. |
| [M3 · Tactics and controls](https://github.com/pronane/c_games/issues/333) | 0 | 7 | Establish team shape, attacking runs, defensive cover and transitions; make player attributes, tactical presets, assists and teammate controls affect play. |
| [M4 · Presentation and platforms](https://github.com/pronane/c_games/issues/334) | 0 | 9 | Improve players, stadium, match-day graphics, camera/replay, audio and HUD. Validate web/mobile budgets and desktop visuals against matched FC 25 footage [#402](https://github.com/pronane/c_games/issues/402). |
| [M5 · Modes, online and release](https://github.com/pronane/c_games/issues/335) | 0 | 10 | Finish career/saves, competitions, training, analysis, online play, the original player database and edit/sharing tools; decide mode scope and meet release and live-operations requirements. |

**What closed:** M0 delivered the motion-branch recovery [#336](https://github.com/pronane/c_games/issues/336), repeatable baselines [#338](https://github.com/pronane/c_games/issues/338), hardened quality gates [#339](https://github.com/pronane/c_games/issues/339) and CI verification for agents [#382](https://github.com/pronane/c_games/issues/382). M2 closed first touch and aerial receiving [#350](https://github.com/pronane/c_games/issues/350) in [PR #515](https://github.com/pronane/c_games/pull/515), tackle duels [#353](https://github.com/pronane/c_games/issues/353) and goalkeeper behaviour [#354](https://github.com/pronane/c_games/issues/354). The other five closures were duplicates: #356–358 in M0 and #359–360 in M1.

## Shared Sports Engine

The [#278 child index](https://github.com/pronane/c_games/issues/278#issuecomment-7226554902) groups the work into phases rather than separate epic issues. M4 is split by client below so the game-specific work is visible.

| Area | Done | Open | What remains |
|---|---:|---:|---|
| M0 · Discovery and ownership | 0 | 5 | Inventory both clients and capture baselines; agree architecture, Arena FC compatibility and one owner per shared subsystem. Includes #281 under discovery, as in the epic index. |
| M1 · Contracts and simulation | 0 | 8 | Define units, field geometry, fixed ticks, deterministic state, events and replay; decide the C/WebAssembly boundary and keep the core independent of renderers. |
| M2 · Shared gameplay and AI | 0 | 10 | Build player movement/contact, ball and possession contracts, perception, team decisions, positioning, archetypes/fatigue and input mapping. |
| M3 · Animation and motion | 0 | 9 | Extend `shared/arena_motion`: version the clip manifest and matching API, ingest per-sport packs, extract trajectories, blend transitions, solve contacts and profile animation costs. |
| M4 · Gaelic Football 3D | 0 | 4 | Audit GAA laws and implement Gaelic actions, tactics and the raylib adapter (#304, #306, #307, #310). |
| M4 · Aussie Rules 3D | 0 | 4 | Audit AFL laws and implement Aussie contests, tactics and the three.js adapter (#305, #308, #309, #311). |
| M0/M4 · Hurling 3D | 0 | 1 | Extract the common Gaelic-games layer rather than maintaining a fork; add Hurling as the third client [#404](https://github.com/pronane/c_games/issues/404). |
| M4 · Cross-client systems | 0 | 4 | Add golden conformance scenarios, officiating, scoring-target/keeper behaviour and contextual training (#312, #320–322). |
| M5 · Presentation, competitions and saves | 0 | 6 | Deliver broadcast/replay and audio, competitions/progression, team and stadium assets, versioned settings and save migration. |
| M0/M5 · Netplay | 0 | 3 | Audit `shared/netplay` [#406](https://github.com/pronane/c_games/issues/406), decide authority/session architecture, then implement multiplayer after the determinism gates. |
| M5 · CI and release QA | 0 | 2 | Establish the build matrix, contribution checks, accessibility, performance and regression gates. |

**Next decision:** the [epic’s sequencing note](https://github.com/pronane/c_games/issues/278#issuecomment-7243737837) puts the repository inventory [#279](https://github.com/pronane/c_games/issues/279) first, then shared ownership [#408](https://github.com/pronane/c_games/issues/408) and the WebAssembly decision [#405](https://github.com/pronane/c_games/issues/405) before architecture approval. Some infrastructure has landed, e.g. [fixed-tick capture validation](https://github.com/pronane/c_games/pull/509); no engine task has been closed as complete.

## Sprite Forge

| Area | Done | Open | What remains |
|---|---:|---:|---|
| [1 · Extraction and output contracts](https://github.com/pronane/c_games/issues/413) | 0 | 5 | Remove cross-folder dependencies, version the game-facing output, clean large files, unify versioning and prove extraction in a dry run. |
| [2 · Install and onboarding](https://github.com/pronane/c_games/issues/419) | 0 | 4 | Test setup on clean machines; ship a quickstart, first-run guidance, optional-dependency messages and a redistributable demo. |
| [3 · Packaging and distribution](https://github.com/pronane/c_games/issues/424) | 0 | 5 | Automate tagged releases; ship Windows, Linux/macOS and pip packages plus game-engine add-ons. |
| [4 · Documentation and positioning](https://github.com/pronane/c_games/issues/430) | 0 | 5 | Publish the new README, workflow tutorials, verified engine matrix, comparison page and docs site. |
| [5 · Licensing, provenance and trust](https://github.com/pronane/c_games/issues/436) | 0 | 6 | Choose the code licence, rotate the API key and enable scanning; document dependencies, asset rights and capture consent, and check that shipped content can be redistributed. |
| [6 · Quality and robustness](https://github.com/pronane/c_games/issues/443) | 0 | 5 | Split fast and nightly CI across three OSes, verify exports in real engines, broaden capture regressions, and publish diagnostics and minimum specs. |
| [7 · Motion and content pipeline](https://github.com/pronane/c_games/issues/449) | 0 | 9 | Finish moves, character/kit variety, oval-ball exports, pack authoring, local 3D generation and clip preview/editing. Includes the shared QA metrics #387 and squad generator #392. |
| [8 · Donations and sustainability](https://github.com/pronane/c_games/issues/457) | 0 | 8 | Set up support channels and links, supporter recognition and reporting; decide early-access benefits and permissible paid extras. |
| Standalone · Shipped-pack regression | 1 | 0 | Tall-rig Gaelic clip regression [#474](https://github.com/pronane/c_games/issues/474) fixed in [PR #475](https://github.com/pronane/c_games/pull/475); no open task in this row. |

**Release implication:** the one completed task was a regression fix, not a child of the release programme. All 47 release tasks are open. [#412](https://github.com/pronane/c_games/issues/412) identifies self-containment, licensing and secrets as prerequisites for a public release.

## Aussie Rules 3D

| Area | Done | Open | What remains |
|---|---:|---:|---|
| [A · Action and motion](https://github.com/pronane/c_games/issues/480) | 0 | 4 | Capture a disposal under pressure; verify the prepare/contact/recovery sequence, owned clip contacts and stance-foot drift. |
| [B · Contests and team play](https://github.com/pronane/c_games/issues/485) | 0 | 4 | Measure where tackle opportunities are lost, tune pressure and carrier choices, and validate aerial entries, restarts, support and cover. |
| [C · Camera, control and feedback](https://github.com/pronane/c_games/issues/490) | 0 | 3 | Keep ball and contest readable in motion, check player switching and controller response, and clarify possession and umpire feedback. |
| [D · Laws and restarts](https://github.com/pronane/c_games/issues/494) | 0 | 3 | Audit tackle/prior-opportunity outcomes, resolve disputed rule interpretations, and verify marks, scoring and return to play. |
| [E · Shared contracts and tooling](https://github.com/pronane/c_games/issues/498) | 0 | 3 | Define cross-language diagnostics, make motion/LOD builds reproducible and decide what simulation and multiplayer code to reuse. |
| [F · Match acceptance and release](https://github.com/pronane/c_games/issues/502) | 0 | 6 | Test on real devices and with human players; validate access, controls, dependencies and a complete shortened match before expanding modes and content. |

**Progress inside open issues:** [PR #514](https://github.com/pronane/c_games/pull/514) has work on the pressure baseline [#481](https://github.com/pronane/c_games/issues/481), tackle diagnostics [#486](https://github.com/pronane/c_games/issues/486) and camera framing [#491](https://github.com/pronane/c_games/issues/491). The [epic checkpoint](https://github.com/pronane/c_games/issues/479#issuecomment-7257488691) reports failed pressure captures: repeatable continuous footage and human review are still needed. These are open tasks, not three completed features.

## Gaelic Football 3D

| Area | Done | Open | What remains |
|---|---:|---:|---|
| [Action timing and contact · #510](https://github.com/pronane/c_games/issues/510) | 0 | 1 | Review nine active Meshy mappings against fallback in gameplay; check release/contact across frame rates and whether clip choice changes simulation timing. |
| [Gait, foot planting and kit deformation · #511](https://github.com/pronane/c_games/issues/511) | 0 | 1 | Review full-speed side and close-up footage; measure foot drift and shorts deformation before enabling any candidate motion by default. |

[Merged PR #513](https://github.com/pronane/c_games/pull/513) checked mappings and fallback, not rendered contact quality. These two issues have no `proj:` label but explicitly name Gaelic and cite parent #278. They are separate from the four Gaelic client tasks counted in the engine table. Likewise the four Aussie integration tasks and the Hurling client task stay in the engine total.

## Coverage and counting rules

- **Zero dedicated issues** in this snapshot for `Gaelic_Football/`, `Gaelic_Football_2/`, `Goldeneye/`, `HD_Fighter/`, `TurboTumble64/`, `egyptian_fighter/`, `guitar-lab/`, `image_to_mesh_gui/`, `screen-recorder/`, `other_game/`, `pending/padel_wars_stage1/` and `Raylib-CPP-Starter-Template-for-VSCODE/`. This means no issue was assigned primarily to them, not that their development is finished.
- **Project labels are not additive.** Raw label counts are Arena FC **67**, Shared Engine **57**, Sprite Forge **58**, Aussie Rules **30**. Two issues have two project labels: motion-pack intake [#407](https://github.com/pronane/c_games/issues/407) belongs to #278 per Sprite Forge epic #449; ownership decision [#408](https://github.com/pronane/c_games/issues/408) names both #278 and #329. Both appear once under Shared Engine here; that is a counting convention, not a decision on the engineering owner. With the two unlabelled Gaelic issues, the distinct total is **67 + 57 + 58 + 30 − 2 + 2 = 212**.
- **Area assignment:** used GitHub sub-issue links for Sprite Forge and Aussie Rules, and the cited parents, workstream indexes and issue scope for Arena FC and Shared Engine. For example, #387 and #392 are referenced by Arena FC but are sub-issues of Sprite Forge #449. Each task has one area in the inventory; #404 and #406 are not counted twice for spanning two phases.
- **Source:** all pages of open **and** closed repository issues, excluding pull requests. To refresh the source rows (issue number, state, closure reason, labels, title):

  ```sh
  gh api --paginate 'repos/pronane/c_games/issues?state=all&per_page=100' \
    --jq '.[] | select(has("pull_request") | not) | [.number, .state, (.state_reason // "-"), ([.labels[].name] | join(";")), .title] | @tsv'
  ```
