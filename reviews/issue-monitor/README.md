# Issue progress over time

Open **[Actions → Daily issue progress](https://github.com/pronane/c_games/actions/workflows/daily-issue-progress.yml)** and select a successful run on `main`. The **Summary** gives each project's completed and open tasks, completion percentage, change since the previous analysis, and net change since its first observation. The **Total** row is for the whole repository. The next table shows the last five observations side by side.

## Which percentage?

- **Complete** = `100 × completed tasks / (completed tasks + open tasks)`. A completed task is a non-epic issue closed as `completed`. Epics/programmes, duplicates and other closures are tracked separately. PRs are activity, not task completions.
- **Δ vs previous (pp)** is the difference between the current rate and the immediately preceding analysis. **Δ since first (pp)** is the difference from the first measured rate for that project. **Relative change (%)** divides the point change by the previous rate and multiplies by 100; it is undefined if the previous rate was zero. Deltas use the unrounded rates, then round to two decimals. A move from 10% to 12% is **+2 percentage points**, or **+20% relative change**.
- When an existing issue moves project or changes kind (for example, a completed task is identified as a closed epic), the summary also shows a **classification correction**. It holds the previous inventory and issue states fixed, applies the current owners and kinds, then compares that baseline with the new inventory. This separates reporting changes from issue openings/closures without rewriting the recorded history.
- **Total** uses pooled task counts, **not the average of project percentages**. A new task or reassignment can lower a rate even if no completed work was undone. A first measurement has no previous delta; a project with zero eligible tasks has no rate. Missing comparisons display `—` (empty numeric cell in the CSV), not 0%. A valid unchanged rate has a 0.00-point delta.

## How the running record is kept

- **Scheduled:** every day at **08:17 UTC** (08:17 UK winter / 09:17 UK summer). Schedules run from the default branch and GitHub can delay them. **On demand:** use **Run workflow → main** for a new observation in the *same* history. PR previews are separate; they never become production predecessors.
- **`progress.csv`** in the `issue-progress` artifact is the running ledger. At each `captured_at` (UTC) there is one `project` row per observed project, followed by a `repository` / **Total** row. Columns are `done`, `left` (open tasks), `completion_pct`, `change_pp`, `relative_change_pct`, and `since_first_pp`. It keeps *every* available analysis, including unchanged runs and multiple runs on the same day. Reimporting the exact same timestamp doesn't double-count it. To chart a project, filter by its name; never sum the project rows and the Total row together.
- **Other artifact files:** `report.md`, `issue-inventory.csv` (one row per issue), `changes.csv`, `snapshot.json` (time and default-branch SHA), and the existing `history.csv`. The latter is still the **last observation per UTC day**, including work-area counts; it isn't the per-analysis ledger.
- **Starting history:** [reviewed.csv](reviewed.csv) indexes the four archived, reviewed analyses from 29–30 November. The first two reports have minute precision. The [backfilled table and CSV](../2026-11-30/github-issue-progress-24h-1018.md#running-completion-by-analysis) show their rates. To include a new independently reviewed analysis in the workflow history, archive its inventory in the same schema and add its UTC timestamp and repo-relative path to the index. Do not add a row for a day that wasn't measured.
- **Carry-forward:** each successful default-branch run copies forward the preceding available report's full ledger. When upgrading an old artifact that has only `history.csv`, its surviving timestamps are imported alongside the reviewed analyses. For the last legacy run only, its inventory allows previously `Unclassified`, unlabelled tasks to use their *already reviewed* project assignments; counts and issue states don't change. Older aggregate-only observations stay as recorded. Lost intermediate samples are not inferred. Individual artifacts request 90-day retention; if no recent unexpired predecessor exists the report starts from the reviewed inventories and says so. Download `progress.csv` to keep an independent copy.
- **Read-only:** no daily commits, tracker edits, bot issues or credentials to configure. The workflow uses `GITHUB_TOKEN` and writes only a run summary and artifact.

## Issue attribution

Use `proj:gaelic-football` for Gaelic Football 3D work, `proj:hurling` for Hurling 3D, and `proj:shared-gaa` for work owned jointly by the two GAA games. The shared GAA row belongs in the total **once**, not once per client. Reusable multi-sport motion tooling stays under `proj:shared-engine`. Add `epic` to umbrella trackers and use GitHub’s native sub-issue links; a written “Parent: #…” reference alone does not establish a relationship.

The monitor paginates GitHub's **issues** connection (both states, no PRs). Every issue is counted once. `proj:` labels take precedence; Shared Sports Engine wins cross-project label ties, and the inventory retains all original labels. Unlabelled `Gaelic:` tickets go to Gaelic Football 3D. Native relations can supply the project and workstream. Without a live label or parent, an explicitly reviewed **unlabelled** assignment from the latest reviewed inventory is retained; a removed project label is not. Unambiguous `M#:` phases can supply a work area. Otherwise items stay `Unclassified` / `Untriaged`, never discarded.

## Local analyses

With Python 3.10+ and an authenticated `gh`:

```sh
python3 -m unittest discover -s reviews/issue-monitor
python3 reviews/issue-monitor/monitor.py --out "$HOME/issue-progress"
```

Reuse the **same output directory** for subsequent local analyses: its snapshot and ledger are read before a new result is written. To continue from an unpacked Actions artifact instead, pass `--previous /path/to/artifact --out /path/to/output`. A local verification or PR preview does not append to the hosted `main` history; dispatch the workflow on `main` for an official on-demand analysis.
