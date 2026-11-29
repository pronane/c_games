# Daily issue progress

Open **[Actions → Daily issue progress](https://github.com/pronane/c_games/actions/workflows/daily-issue-progress.yml)** and select a successful scheduled run. Its **Summary** shows task completion by project and work area, issue changes, the latest 14 sampled days, and open/merged PRs (kept separate from issue counts).

- **When:** every day at **08:17 UTC** (08:17 UK winter / 09:17 UK summer). GitHub runs schedules from the default branch and may delay a busy runner. Use **Run workflow → main** for an on-demand refresh. A PR touching the monitor runs a preview, not the schedule.
- **Download:** the `issue-progress` artifact contains `report.md`, `issue-inventory.csv` (one row per issue), `changes.csv`, `snapshot.json` (UTC time and default-branch SHA), and `history.csv`. Filter history by `scope = repository`, `project`, or `area` and chart `done` / `left` by date. Do not sum across scopes. Area rows describe tasks only.
- **Retention:** individual artifacts request 90 days, subject to repository policy. Each new successful default-branch run copies the previous available report’s **entire history** into its own artifact, replacing that UTC day if rerun. Missing days aren’t interpolated. If no usable predecessor is found among recent successful runs (first run, deleted or expired artifacts), the summary says so and starts again from the [reviewed 20:21 UTC inventory](../2026-11-29/issue-inventory-2021.csv). Download `history.csv` for an independent archive. GitHub may disable schedules in inactive public repositories.
- **No writes to the repo or tracker:** no daily commits, bot issues, external service, PAT, or new credentials. The workflow uses its built-in read-only `GITHUB_TOKEN` and publishes only the run summary/artifact. No report is posted to chat.

## Counting rules

The monitor paginates GitHub’s **issues** connection (both states; excludes PRs). Each issue has one project and one area. Epics/programmes and duplicates are shown but never counted as completed tasks. **Done = non-epic closed as `completed`; completion = done / (done + open tasks).** Other closed outcomes (e.g. `not_planned` or unspecified) are shown separately. PRs are links to activity on the default branch, not proof of feature acceptance.

Project attribution follows `proj:` labels. Shared Engine wins cross-label ties (e.g. #407/#408); otherwise the first sorted project label wins and the inventory preserves all of them. Unlabelled `Gaelic:` tickets go to Gaelic Football 3D. New sub-issues can inherit their native parent’s project/workstream. The seed inventory preserves reviewed assignments where there is no native link. New unambiguous `M#:` tasks can use a known project phase; unknown items are kept under `Unclassified` / `Untriaged`, never discarded. The history is a series of observations, not retroactively relabelled counts.

## Local run

With Python 3.10+ and an authenticated `gh`:

```sh
python3 -m unittest discover -s reviews/issue-monitor
python3 reviews/issue-monitor/monitor.py --out /tmp/issue-progress
# To compare and carry history forward, point --previous at an unpacked artifact:
python3 reviews/issue-monitor/monitor.py --previous /tmp/issue-progress --out /tmp/next-progress
```
