# What changed in the last 24 hours?

**Window: 2026-11-29 10:18:45 UTC → 2026-11-30 10:18:45 UTC.** Pulled `origin/main` to [`78b7e72`](https://github.com/pronane/c_games/commit/78b7e72cc5b1d24ae563c9faca997e4b362a73f6) before collecting the tracker. [Compare the two ends of `main`](https://github.com/pronane/c_games/compare/f67c0540683401bdb54797e001899b04322f4f2b...78b7e72cc5b1d24ae563c9faca997e4b362a73f6) · [All 220 issues with start/end states (CSV)](issue-inventory-1018.csv).

**32 PRs merged and 11 tasks closed as completed.** The open task queue nevertheless grew **153 → 174**: 32 tasks were filed, including the 23-task Aussie Rules programme. Eight new parent issues brought the total filed to **40 issues**. No issue reopened, no epic closed, and no closure in the window was a duplicate or “not planned”. Two new tasks, [#535](https://github.com/pronane/c_games/issues/535) and [#538](https://github.com/pronane/c_games/issues/538), were both filed and completed within the window.

## Issue status

| Project | All issues now | Filed: tasks / epics | Completed in 24h | Completed total | Open tasks: start → end | Open epics now | Complete | Δ vs 20:21 (pp) | Relative change (%) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Arena FC | 70 | 3 / 1 | 7 | 11 | 50 → 46 | 8 | 19.30% | +3.23 | +20.08 |
| Shared Sports Engine | 60 | 3 / 0 | 4 | 4 | 56 → 55 | 1 | 6.78% | +6.78 | — |
| Sprite Forge | 58 | 1 / 0 | 0 | 1 | 47 → 48 | 9 | 2.04% | -0.04 | -2.04 |
| Aussie Rules 3D | 30 | 23 / 7 | 0 | 0 | 0 → 23 | 7 | 0.00% | 0.00 | — |
| Gaelic Football 3D | 2 | 2 / 0 | 0 | 0 | 0 → 2 | 0 | 0.00% | 0.00 | — |
| **Repository** | **220** | **32 / 8** | **11** | **16** | **153 → 174** | **25** | **8.42%** | **+3.02** | **+55.79** |

At the start: **180 issues, 170 open / 10 closed**. At the end: **220 issues, 199 open / 21 closed**. The open issues are 174 tasks and 25 epics; the closed issues are 16 completed tasks and five older duplicates. Task completion rose **5/158 (3.2%) → 16/190 (8.4%)**. This measures issue closure, not percentage of a game built. All 199 open issues have GitHub planning status `Backlog`, with no assignee or milestone; those fields do not distinguish active from untouched work.

The [29 November 20:21 report](../2026-11-29/github-issue-progress-2021.md) is a different comparison point. **Since that report**, six issues were filed and six completed, so the headline stayed at **199 open**. Open tasks fell **175 → 174** as one of the new issues was an epic. The new Aussie backlog was already in the evening snapshot, but not at the start of the 24-hour window.

## Running completion by analysis

These are the four reviewed analyses (UTC), not four independent 24-hour windows. The first two were recorded to the minute. Each percentage uses all completed and open tasks at that time. Point changes (**pp**) are differences in completion rates. **Relative change** compares that difference to the previous rate (`—` if it was zero). Both are calculated before rounding; the **Total** pools all tasks. [Download the timestamped project and total history (CSV)](completion-history-1018.csv).

| Project | 2026-11-29 14:51:00 | 2026-11-29 15:50:00 | 2026-11-29 20:21:56 | 2026-11-30 10:18:45 | Net change (pp) |
|---|---:|---:|---:|---:|---:|
| Arena FC | 12.96% | 14.29% | 16.07% | 19.30% | +6.34 |
| Aussie Rules 3D | 0.00% | 0.00% | 0.00% | 0.00% | 0.00 |
| Gaelic Football 3D | 0.00% | 0.00% | 0.00% | 0.00% | 0.00 |
| Shared Sports Engine | 0.00% | 0.00% | 0.00% | 6.78% | +6.78 |
| Sprite Forge | 2.08% | 2.08% | 2.08% | 2.04% | -0.04 |
| **Total** | **4.37%** | **4.86%** | **5.41%** | **8.42%** | **+4.05** |

Sprite Forge went from 1 of 48 tasks complete to 1 of 49: the rate fell because a task was added, not because a completion was lost.

## What shipped, and what is still open

- **Arena FC — seven completions.** Tackles [#353](https://github.com/pronane/c_games/issues/353), keepers [#354](https://github.com/pronane/c_games/issues/354), first touch [#350](https://github.com/pronane/c_games/issues/350), finishing [#352](https://github.com/pronane/c_games/issues/352), defending [#363](https://github.com/pronane/c_games/issues/363), dribble separation [#349](https://github.com/pronane/c_games/issues/349) and ground-ball physics [#401](https://github.com/pronane/c_games/issues/401) are closed. [#469](https://github.com/pronane/c_games/pull/469) delivered the last two. [#540](https://github.com/pronane/c_games/pull/540) and [#543](https://github.com/pronane/c_games/pull/543) put two pace profiles on `main`, each with its own benchmark: FC 25 is the default (six-minute halves), with real football selectable. The latter is not tuned yet: #543 reports **9 goals and 92 shots per match** across 64 real-pace matches. The [movement issue](https://github.com/pronane/c_games/issues/348) remains **open** for acceleration, inertia and turning; passing tempo [#351](https://github.com/pronane/c_games/issues/351), offside crosses [#517](https://github.com/pronane/c_games/issues/517) and recording QA [#520](https://github.com/pronane/c_games/issues/520) also remain open. The new parity tracker [#539](https://github.com/pronane/c_games/issues/539) is an epic, not another completed feature.
- **Shared Sports Engine — four completions.** Inventory [#279](https://github.com/pronane/c_games/issues/279) and deterministic baselines [#280](https://github.com/pronane/c_games/issues/280) are closed, as are the Gaelic frontend-clock/render follow-up [#535](https://github.com/pronane/c_games/issues/535) and Aussie 36-player live-loop measurement [#538](https://github.com/pronane/c_games/issues/538). The **latest merge, [#545](https://github.com/pronane/c_games/pull/545) at 10:16 UTC**, fixed the timing run. [The PR-head run](https://github.com/pronane/c_games/actions/runs/46390757129) sampled 180 frames after warmup: median/p95 CPU frame work was **16.6/21.9 ms** on software WebGL. That is neither time between displayed frames nor a hardware GPU benchmark or visual sign-off. The [epic’s latest direction](https://github.com/pronane/c_games/issues/278#issuecomment-7275363099) narrows the next task to **[#548](https://github.com/pronane/c_games/issues/548): a sport-neutral motion contract** with C/TypeScript conformance tests. Sport rules stay with the clients; this is not approval for a new gameplay simulation core or an Arena FC migration. Ownership [#408](https://github.com/pronane/c_games/issues/408) and the motion-specific WebAssembly decision [#405](https://github.com/pronane/c_games/issues/405) remain open.
- **Aussie Rules — new tracked scope, not 30 new defects.** Programme [#479](https://github.com/pronane/c_games/issues/479) added one root, six workstream epics and 23 tasks. Owned motion clips, pressure fixtures, camera changes and repeatable A/B captures landed. [The final fixed-tick check](https://github.com/pronane/c_games/issues/491#issuecomment-7272679409) matched **36 frames over 18 simulated seconds**; it did not establish smooth camera motion or readable contact in continuous play. Disposal [#481](https://github.com/pronane/c_games/issues/481), tackle diagnostics [#486](https://github.com/pronane/c_games/issues/486) and camera acceptance [#491](https://github.com/pronane/c_games/issues/491) are still open.
- **Gaelic Football 3D — better evidence, not sign-off.** [#530](https://github.com/pronane/c_games/pull/530) and [#534](https://github.com/pronane/c_games/pull/534) added an experimental, default-off kick handoff and measured real-input kick, carry and handpass. The [frontend baseline run](https://github.com/pronane/c_games/actions/runs/46318820528) verified halftime at frame 18,002 and full time at 36,004, with render timings measured separately under the shared programme. Contact/timing [#510](https://github.com/pronane/c_games/issues/510) and gait/kit deformation [#511](https://github.com/pronane/c_games/issues/511) both remain **open**.
- **Sprite Forge — one task added, none completed in this window.** [#546](https://github.com/pronane/c_games/issues/546) is the new asset-side player-look handoff (skin and kit textures, hair and material detail). Its Arena FC rendering counterpart is [#547](https://github.com/pronane/c_games/issues/547). Both are **open**. The one completed Sprite Forge task, [#474](https://github.com/pronane/c_games/issues/474), predates the window.

**Open PR at the cutoff:** [#544](https://github.com/pronane/c_games/pull/544) was the only one. GitHub reported merge conflicts; the [PR update](https://github.com/pronane/c_games/pull/544#issuecomment-7275362567) notes that [#545](https://github.com/pronane/c_games/pull/545) already delivered overlapping timing work. Compare it with `main` for any distinct improvements rather than counting it as another delivery. The [historical reports PR](https://github.com/pronane/c_games/pull/533) did merge.

## All merges to `main` in this window

| Work | Count | Pull requests |
|---|---:|---|
| Arena FC gameplay and recording QA | 9 | [#478](https://github.com/pronane/c_games/pull/478), [#512](https://github.com/pronane/c_games/pull/512), [#515](https://github.com/pronane/c_games/pull/515), [#518](https://github.com/pronane/c_games/pull/518), [#521](https://github.com/pronane/c_games/pull/521), [#522](https://github.com/pronane/c_games/pull/522), [#540](https://github.com/pronane/c_games/pull/540), [#469](https://github.com/pronane/c_games/pull/469), [#543](https://github.com/pronane/c_games/pull/543) |
| Shared sports measurement and client baselines | 8 | [#509](https://github.com/pronane/c_games/pull/509), [#525](https://github.com/pronane/c_games/pull/525), [#526](https://github.com/pronane/c_games/pull/526), [#529](https://github.com/pronane/c_games/pull/529), [#531](https://github.com/pronane/c_games/pull/531), [#536](https://github.com/pronane/c_games/pull/536), [#542](https://github.com/pronane/c_games/pull/542), [#545](https://github.com/pronane/c_games/pull/545) |
| Aussie Rules motion, camera and review tooling | 7 | [#476](https://github.com/pronane/c_games/pull/476), [#514](https://github.com/pronane/c_games/pull/514), [#524](https://github.com/pronane/c_games/pull/524), [#527](https://github.com/pronane/c_games/pull/527), [#532](https://github.com/pronane/c_games/pull/532), [#537](https://github.com/pronane/c_games/pull/537), [#541](https://github.com/pronane/c_games/pull/541) |
| Gaelic motion and real-input review (including the shared timing helper) | 6 | [#513](https://github.com/pronane/c_games/pull/513), [#516](https://github.com/pronane/c_games/pull/516), [#519](https://github.com/pronane/c_games/pull/519), [#523](https://github.com/pronane/c_games/pull/523), [#530](https://github.com/pronane/c_games/pull/530), [#534](https://github.com/pronane/c_games/pull/534) |
| Issue monitoring and archived reports | 2 | [#528](https://github.com/pronane/c_games/pull/528), [#533](https://github.com/pronane/c_games/pull/533) |

## All 36 work areas

Tasks only; epics and duplicate closures are excluded from the counts. Open issue numbers are grouped into inclusive ranges. The [inventory](issue-inventory-1018.csv) includes every title, state, planning status and URL. These are tracker groupings; older shared-gameplay tickets remaining open are not authorisation to build that scope.

### Arena FC

| Work area | Completed in 24h | Done total | Open tasks: start → end | Open issue numbers |
|---|---:|---:|---:|---|
| M0: Baselines and architecture | 0 | 4 | 3 → 3 | [#337](https://github.com/pronane/c_games/issues/337), [#383](https://github.com/pronane/c_games/issues/383), [#403](https://github.com/pronane/c_games/issues/403) |
| M1: Motion and animation | 0 | 0 | 11 → 11 | [#340](https://github.com/pronane/c_games/issues/340)–[#347](https://github.com/pronane/c_games/issues/347), [#384](https://github.com/pronane/c_games/issues/384)–[#386](https://github.com/pronane/c_games/issues/386) |
| M2: Football mechanics | 6 | 6 | 10 → 4 | [#348](https://github.com/pronane/c_games/issues/348), [#351](https://github.com/pronane/c_games/issues/351), [#355](https://github.com/pronane/c_games/issues/355), [#388](https://github.com/pronane/c_games/issues/388) |
| M3: Tactics and controls | 1 | 1 | 7 → 7 | [#361](https://github.com/pronane/c_games/issues/361)–[#362](https://github.com/pronane/c_games/issues/362), [#364](https://github.com/pronane/c_games/issues/364)–[#366](https://github.com/pronane/c_games/issues/366), [#389](https://github.com/pronane/c_games/issues/389), [#517](https://github.com/pronane/c_games/issues/517) |
| M4: Presentation and platforms | 0 | 0 | 9 → 10 | [#367](https://github.com/pronane/c_games/issues/367)–[#372](https://github.com/pronane/c_games/issues/372), [#390](https://github.com/pronane/c_games/issues/390)–[#391](https://github.com/pronane/c_games/issues/391), [#402](https://github.com/pronane/c_games/issues/402), [#547](https://github.com/pronane/c_games/issues/547) |
| M5: Modes, online and release | 0 | 0 | 10 → 10 | [#373](https://github.com/pronane/c_games/issues/373)–[#378](https://github.com/pronane/c_games/issues/378), [#393](https://github.com/pronane/c_games/issues/393)–[#396](https://github.com/pronane/c_games/issues/396) |
| Standalone: Gameplay recording QA | 0 | 0 | 0 → 1 | [#520](https://github.com/pronane/c_games/issues/520) |

### Shared Sports Engine

| Work area | Completed in 24h | Done total | Open tasks: start → end | Open issue numbers |
|---|---:|---:|---:|---|
| M0/M4: Hurling client and shared GAA layer | 0 | 0 | 1 → 1 | [#404](https://github.com/pronane/c_games/issues/404) |
| M0/M5: Netplay | 0 | 0 | 3 → 3 | [#315](https://github.com/pronane/c_games/issues/315), [#327](https://github.com/pronane/c_games/issues/327), [#406](https://github.com/pronane/c_games/issues/406) |
| M0: Discovery and ownership | 4 | 4 | 5 → 3 | [#281](https://github.com/pronane/c_games/issues/281), [#328](https://github.com/pronane/c_games/issues/328), [#408](https://github.com/pronane/c_games/issues/408) |
| M1: Contracts and simulation | 0 | 0 | 8 → 8 | [#282](https://github.com/pronane/c_games/issues/282)–[#286](https://github.com/pronane/c_games/issues/286), [#318](https://github.com/pronane/c_games/issues/318), [#405](https://github.com/pronane/c_games/issues/405), [#409](https://github.com/pronane/c_games/issues/409) |
| M2: Shared gameplay and AI | 0 | 0 | 10 → 10 | [#287](https://github.com/pronane/c_games/issues/287)–[#295](https://github.com/pronane/c_games/issues/295), [#319](https://github.com/pronane/c_games/issues/319) |
| M3: Animation and motion | 0 | 0 | 9 → 10 | [#296](https://github.com/pronane/c_games/issues/296)–[#303](https://github.com/pronane/c_games/issues/303), [#407](https://github.com/pronane/c_games/issues/407), [#548](https://github.com/pronane/c_games/issues/548) |
| M4: Aussie client | 0 | 0 | 4 → 4 | [#305](https://github.com/pronane/c_games/issues/305), [#308](https://github.com/pronane/c_games/issues/308)–[#309](https://github.com/pronane/c_games/issues/309), [#311](https://github.com/pronane/c_games/issues/311) |
| M4: Cross-client and sport systems | 0 | 0 | 4 → 4 | [#312](https://github.com/pronane/c_games/issues/312), [#320](https://github.com/pronane/c_games/issues/320)–[#322](https://github.com/pronane/c_games/issues/322) |
| M4: Gaelic client | 0 | 0 | 4 → 4 | [#304](https://github.com/pronane/c_games/issues/304), [#306](https://github.com/pronane/c_games/issues/306)–[#307](https://github.com/pronane/c_games/issues/307), [#310](https://github.com/pronane/c_games/issues/310) |
| M5: CI and release QA | 0 | 0 | 2 → 2 | [#316](https://github.com/pronane/c_games/issues/316)–[#317](https://github.com/pronane/c_games/issues/317) |
| M5: Presentation, competitions and saves | 0 | 0 | 6 → 6 | [#313](https://github.com/pronane/c_games/issues/313)–[#314](https://github.com/pronane/c_games/issues/314), [#323](https://github.com/pronane/c_games/issues/323)–[#326](https://github.com/pronane/c_games/issues/326) |

### Sprite Forge

| Work area | Completed in 24h | Done total | Open tasks: start → end | Open issue numbers |
|---|---:|---:|---:|---|
| 1: Extraction and output contracts | 0 | 0 | 5 → 5 | [#414](https://github.com/pronane/c_games/issues/414)–[#418](https://github.com/pronane/c_games/issues/418) |
| 2: Install and onboarding | 0 | 0 | 4 → 4 | [#420](https://github.com/pronane/c_games/issues/420)–[#423](https://github.com/pronane/c_games/issues/423) |
| 3: Packaging and distribution | 0 | 0 | 5 → 5 | [#425](https://github.com/pronane/c_games/issues/425)–[#429](https://github.com/pronane/c_games/issues/429) |
| 4: Documentation and positioning | 0 | 0 | 5 → 5 | [#431](https://github.com/pronane/c_games/issues/431)–[#435](https://github.com/pronane/c_games/issues/435) |
| 5: Licensing, provenance and trust | 0 | 0 | 6 → 6 | [#437](https://github.com/pronane/c_games/issues/437)–[#442](https://github.com/pronane/c_games/issues/442) |
| 6: Quality and robustness | 0 | 0 | 5 → 5 | [#444](https://github.com/pronane/c_games/issues/444)–[#448](https://github.com/pronane/c_games/issues/448) |
| 7: Motion and content pipeline | 0 | 0 | 9 → 9 | [#387](https://github.com/pronane/c_games/issues/387), [#392](https://github.com/pronane/c_games/issues/392), [#450](https://github.com/pronane/c_games/issues/450)–[#456](https://github.com/pronane/c_games/issues/456) |
| 8: Donations and sustainability | 0 | 0 | 8 → 8 | [#458](https://github.com/pronane/c_games/issues/458)–[#465](https://github.com/pronane/c_games/issues/465) |
| Standalone: Arena FC player asset handoff | 0 | 0 | 0 → 1 | [#546](https://github.com/pronane/c_games/issues/546) |
| Standalone: Shipped-pack regression | 0 | 1 | 0 → 0 | — |

### Aussie Rules 3D

| Work area | Completed in 24h | Done total | Open tasks: start → end | Open issue numbers |
|---|---:|---:|---:|---|
| A: Action and motion | 0 | 0 | 0 → 4 | [#481](https://github.com/pronane/c_games/issues/481)–[#484](https://github.com/pronane/c_games/issues/484) |
| B: Contests and team play | 0 | 0 | 0 → 4 | [#486](https://github.com/pronane/c_games/issues/486)–[#489](https://github.com/pronane/c_games/issues/489) |
| C: Camera, control and feedback | 0 | 0 | 0 → 3 | [#491](https://github.com/pronane/c_games/issues/491)–[#493](https://github.com/pronane/c_games/issues/493) |
| D: Laws and restarts | 0 | 0 | 0 → 3 | [#495](https://github.com/pronane/c_games/issues/495)–[#497](https://github.com/pronane/c_games/issues/497) |
| E: Shared contracts and tooling | 0 | 0 | 0 → 3 | [#499](https://github.com/pronane/c_games/issues/499)–[#501](https://github.com/pronane/c_games/issues/501) |
| F: Match acceptance and release | 0 | 0 | 0 → 6 | [#503](https://github.com/pronane/c_games/issues/503)–[#508](https://github.com/pronane/c_games/issues/508) |

### Gaelic Football 3D

| Work area | Completed in 24h | Done total | Open tasks: start → end | Open issue numbers |
|---|---:|---:|---:|---|
| Action timing and contact | 0 | 0 | 0 → 1 | [#510](https://github.com/pronane/c_games/issues/510) |
| Gait, foot planting and kit deformation | 0 | 0 | 0 → 1 | [#511](https://github.com/pronane/c_games/issues/511) |

## Source and attribution

- Reconstructed the opening position from issue creation times and GitHub close/reopen events, not by treating last evening’s report as 24 hours ago. Fetched all pages, checked the endpoint states against GitHub, and matched each merge to a first-parent commit on `main`. No game or device tests were rerun for this report.
- Each issue appears once. At the cutoff, the automated monitor left five unlabelled issues unclassified. This review assigns **#535, #538 and #548 to Shared Sports Engine** (their bodies name #278/#280), **#546 to Sprite Forge** (asset handoff) and **#547 to Arena FC** (rendering handoff under #539). Thus the two client timing completions are not counted again under Gaelic or Aussie. The CSV retains both `project` and `monitor_project` so the totals can be reconciled.
- The [daily monitor](https://github.com/pronane/c_games/actions/workflows/daily-issue-progress.yml) is configured for **08:17 UTC**. No `schedule`-triggered run was listed at the cutoff. I triggered a [successful on-demand refresh](https://github.com/pronane/c_games/actions/runs/46399093466) after the cutoff; GitHub published the [30 November `issue-progress` artifact](https://github.com/pronane/c_games/actions/runs/46399093466/artifacts/15369027531). That dashboard compares with its previous successful run; this report uses the exact 24-hour window above.
