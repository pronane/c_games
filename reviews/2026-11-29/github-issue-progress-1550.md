# Progress check: 14:51 → 15:50 UTC, 29 November 2026

**Yes: Arena FC shipped its shooting model, and two previously failing sports-motion checks now produce usable evidence. The backlog did not shrink.** Two PRs merged to `main` ([#516](https://github.com/pronane/c_games/pull/516) and [#518](https://github.com/pronane/c_games/pull/518)); one task closed and two new tasks opened. Of the previous 175 open tasks, 174 remain open. With the two additions, there are **176 left**.

[Previous report, 14:51](github-issue-progress.md) · [Changes on `main`: `514cc50` → `e497509`](https://github.com/pronane/c_games/compare/514cc5011d00a76c32a7d7b3a45a24d74fe3216f...e49750961ded4c69c12cb3fc66e358ec4db009aa) · [Updated issue inventory, 15:50 (CSV)](issue-inventory-1550.csv)

## Where the counts moved

| Project | All issues: before → now | Completed tasks: before → now | Open tasks: before → now | Open epics now | Task completion now |
|---|---:|---:|---:|---:|---:|
| Arena FC | 66 → 68 | 7 → 8 | 47 → 48 | 7 | 14.3% |
| Shared Sports Engine | 57 → 57 | 0 → 0 | 56 → 56 | 1 | 0% |
| Sprite Forge | 57 → 57 | 1 → 1 | 47 → 47 | 9 | 2.1% |
| Aussie Rules 3D | 30 → 30 | 0 → 0 | 23 → 23 | 7 | 0% |
| Gaelic Football 3D | 2 → 2 | 0 → 0 | 2 → 2 | 0 | 0% |
| **Repository** | **212 → 214** | **8 → 9** | **175 → 176** | **24** | **4.9%** |

Raw GitHub totals moved from **199 open / 13 closed** to **200 open / 14 closed**. All 24 epics are still open. Using the same denominator as before (completed + open tasks, excluding epics and the same five closed duplicates), completion rose from **8/183 (4.4%) to 9/185 (4.9%)**. No issue disappeared or reopened.

### All three changes to the task counts

| Arena FC area | Done / open: before → now | What changed |
|---|---:|---|
| M2 · Football mechanics | 3 / 7 → 4 / 6 | [Shooting and shot selection #352](https://github.com/pronane/c_games/issues/352) closed via [PR #518](https://github.com/pronane/c_games/pull/518). First touch #350 was **already** in the earlier snapshot. |
| M3 · Tactics and controls | 0 / 7 → 0 / 8 | New [#517](https://github.com/pronane/c_games/issues/517): AI crosses target offside runners. Simply skipping those runners reduced offsides in an experiment but raised goals; marking in the box and the defensive line need to change with cross selection. |
| Standalone · Recording QA | 0 / 0 → 0 / 1 | New [#520](https://github.com/pronane/c_games/issues/520): a PR recording reported zero possession changes; a push run passed. Compare actual checkout SHAs and recording inputs before calling it flaky. It surfaced on an Aussie PR but is an Arena FC bug. |

**What improved on the pitch?** In #518’s reported 16-match benchmark, shots per match fell **138 → 93** and shots on target **70 → 43**. But goals stayed high (**9.7 → 9.9**) and offsides rose **42 → 49**. The model is delivered; match balance is not. The [merge discussion](https://github.com/pronane/c_games/pull/518#issuecomment-7258309084) records the accepted offsides and passing trade-offs, with #517 and [passing tempo #351](https://github.com/pronane/c_games/issues/351) as follow-ups.

## Progress that closures miss

| Area | Evidence since 14:51 | What is still missing |
|---|---|---|
| **Gaelic Football 3D — merged measurement fix** | [PR #516](https://github.com/pronane/c_games/pull/516) fixed the scripted check that stopped before kick contact. The [visual run](https://github.com/pronane/c_games/actions/runs/46275563565) now measures **0.13 m** at contact against the unchanged **0.40 m** limit. | This fixes sampling, not the animation. On the open [PR #519](https://github.com/pronane/c_games/pull/519), real-input headless tests found that one of four sampled 30 Hz phases ended the kick on the release tick. [Live contact #510](https://github.com/pronane/c_games/issues/510) and [gait/kit review #511](https://github.com/pronane/c_games/issues/511) still need rendered, full-speed review. |
| **Aussie Rules 3D — evidence on an open PR** | Last time all four pressure captures failed. On [PR #514](https://github.com/pronane/c_games/pull/514), [run 46276907826](https://github.com/pronane/c_games/actions/runs/46276907826) completed **4/4**: kick, handball, tackle and escape, each with 180 paired frames/states. The tackle fixture now demonstrates three contacts from four attempts. | This is a fixture, not a match tackle rate. The [review](https://github.com/pronane/c_games/issues/479#issuecomment-7258030619) found players too small in sampled views and 15 kick frames missing contest context. Continuous human review and camera acceptance remain open; this work was not on `main` at the snapshot. |
| **Shared Sports Engine — diagnostic on an open PR** | The Gaelic follow-up also tests a reusable contact/end-of-action timing diagnostic for `shared/arena_motion` ([#301 evidence](https://github.com/pronane/c_games/issues/301#issuecomment-7258161685)). | It is part of #519, not a merged contact solver or a completed engine task. All 56 engine tasks remain open. |
| **Sprite Forge** | No issue changed state and neither merged PR touched Sprite Forge. | The 47 public-release tasks remain open; the one completed regression fix predates this window. |

**Next checks:** reproduce the possession-gate discrepancy [#520](https://github.com/pronane/c_games/issues/520) without weakening the threshold; benchmark both goals and offsides when addressing [#517](https://github.com/pronane/c_games/issues/517); review the Aussie and Gaelic footage before treating either motion programme as visually accepted.

*Method:* compared all paginated GitHub issue records (PRs excluded) by number with the [14:51 inventory](issue-inventory.csv), retaining its single-project assignments. The new #517 is grouped by its M3 title; #520 has no named workstream and is shown separately. PR merges were checked against the first-parent history of `main`. Test and match figures above are reported PR/CI evidence on the linked revisions, not fresh local playtests.
