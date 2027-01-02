# Real Gaelic football in numbers, and how our matches compare

Asked for by the owner on 24 December 2026: use statistics from the last few years as the basis of the game.

## Match-stat scorecard v0.1.0

Status: **exploratory reference, not a calibrated gate**. The published reference
is the GAA Games Intelligence Unit's 2026 championship analysis (84 games),
except where the table explicitly identifies an older study. Those published
figures are aggregate values, not match-level distributions; no target bands or
confidence intervals are inferred from them. The existing 60-match comparison
is historical aggregate output and is not an exact-SHA, per-match baseline.

Metric definitions used by `tools/match_stats.c`:

| Metric | Definition | Unit | Reference status |
|---|---|---|---|
| Possessions | One team's control from gaining possession until the opponent gains it, a shot is taken, or a new ball; frees won keep the possession open | possessions per match / share | 2026 published figures; totals normalized for match length |
| Shot-ending possessions | Possessions closed by a shot ÷ all closed possessions | share | Published comparison value |
| Turnover-ending possessions | Possessions closed without a shot ÷ all closed possessions | share | Published comparison value |
| Passes per possession | Recorded hand-passes plus kick-passes ÷ closed possessions | passes per possession | Published comparison value |
| Hand-pass/kick-pass ratio | Hand-passes ÷ kick-passes | hand-passes per kick-pass | Published comparison value |
| Scoring accuracy | Scores ÷ shots; goals, two-pointers, and points remain distinct outcome values | share | Published comparison values, including shot-type splits |
| Kick-out retention | Kick-outs retained by the kicking side ÷ kick-outs with a recorded receiving side | share | Published comparison value; short/medium/long use the tool's 50 m and 65 m boundaries |
| Frees per possession | Recorded free/foul events ÷ closed possessions | frees per possession | Published comparison value |
| Possession-origin scoring | Scores attributed to an origin ÷ all scores | share by origin | Published comparison for turnover and kick-out origins |
| Possession duration | Seconds from possession start until closure | seconds; distribution currently bucketed at 10-second boundaries | No full reference distribution |
| Territory at possession start | Possessions starting in each of the team's own, middle, and attacking 45 m zones ÷ all starts | share by zone | 2016 study only; not a 2026 reference |

The runner's default seed sequence is `((index + 1) * 2654435761) mod 2^32`;
`--seeds N` changes its length. The terminal summary remains pooled; `--json`
preserves each seed's metrics for descriptive distributions and per-match
percentiles. A missing or zero denominator is not a measured zero.

Not yet measured by this scorecard: solo/bounce events and disposal completion
by type, tackle counts and turnovers separated from inferred possession
endings, marks, restart-origin scores beyond the recorded kick-out/throw-in
categories, and player movement/speed, support runs, role occupancy or team
shape. These remain unmeasured until authoritative event telemetry and
per-match output are available; no target band is assigned.

### Broadcast-facing questions

For a viewer, the score sequence is only part of the story: **did the score
come from a turnover or a kick-out; was the kick-out kept; how many passes
built the attack; and did the shot become a goal, two-pointer or point?**
Those categories are reported in the GAA's 2026 season analysis and are
already represented (with the implementation definitions above) in the match
runner. They make useful commentary/scorebug context without asserting that
every broadcaster publishes the same advanced-stat overlay. Territory at
possession start is explicitly older 2016 evidence; don't present it as a
current-season broadcast benchmark. Keep the 2021 under-20 running study apart
from the senior inter-county comparison.

### Generate an exact-SHA-labelled diagnostic report

From the repository root:

```sh
COMMIT=$(git rev-parse HEAD)
Gaelic_Football_3d/build/match_stats --seeds 60 \
  --commit "$COMMIT" --json /tmp/gaelic-matches.json
python3 -m shared.gameplay_acceptance.scorecard \
  --input /tmp/gaelic-matches.json --sport gaelic --commit "$COMMIT" \
  --out /tmp/gaelic-scorecard.json
```

The native binary is built by `make -C Gaelic_Football_3d match-stats` (or
compile `tools/match_stats.c` against the simulation library to choose report
arguments). Distributions are per configured seed and the normal-approximate
interval is descriptive of that sample only, not a GAA population interval or
a calibrated pass band. Reports are diagnostic-only because the runner does
not verify worktree cleanliness.

Measure ours with `make match-stats`. It is a report, not a gate.

**How to compare.** A real match is 70 minutes. Ours is ten, so compare the shares and rates, not the totals.

## The table

Real figures are the 2026 championship, 84 games [1], unless marked. Ours are 60 whole computer-v-computer matches:
"before" is before the work of 24 December, "now" is main on 25 December 2026.

| | Real | Ours before | Ours now | |
|---|---|---|---|---|
| Goals, share of scores | 8.3% (2.8 a game) | 2.6% | 11.2% | a little high |
| Two-pointers, share of scores | 14.9% (about 5.3 a game) | 17.9% | 17.6% | close |
| Shots from outside the arc | 21.7% | 21.0% | 22.3% | right |
| Two-point shots from play that score | 37% | 45.2% | 39.6% | close |
| Other shots from play that score | 60% | 64.6% | 57.8% | close |
| All shots that score | 57% | 64.5% | 56.8% | right |
| Placed balls that score | 69% | 91.2% | 76.6% | a little high |
| Kick-outs won by the side kicking | 62 to 65% | 16.5% | 66.3% | close |
| Kick-outs short / medium / long | 25 / 29 / 46% | 2 / 93 / 5% | 15 / 34 / 50% | nearer |
| Hand-passes for each kick-pass | 4.2 | 1.6 | 3.3 | nearer |
| Passes in a possession | 6.2 | 2.6 | 3.3 | **far too few** |
| Possessions turned over | 37% | 52.7% | 45.8% | too many |
| Frees for every 100 possessions | about 29 | 6.0 | 11.2 | **far too few** |
| Scores that start from a kick-out | 60% | 47.7% | 34.8% | **too few** |
| Metres a minute, by line | not found by minute, see below | | 235 to 303 | **about twice too far** |

Our edges for short, medium and long are 50 m and 65 m from the goal line. The report does not give its own in metres;
"before" used 45 m for short.

**Running.** Elite under-20 players (29 men, 14 games, two seasons) covered 6.1 to 8.2 km in a match, 1.0 to 1.7 km of it at
17 km/h or more; midfield most, full-backs least [2]. Over about 60 minutes that is roughly 100 to 137 m a minute, our own
sum. No free senior figures by position from the last few seasons were found.

## How plays work

- **Counter-attacks.** The nearer goal the ball is won, the likelier a score [3].
- **Kick-outs.** Short ones are kept about 86% of the time clean, long ones 27% clean and mostly fought for [1].
- **Long possessions.** Half last more than five passes, one in ten has 13 or more [1].
- **Where possessions start (2016, 64 games)** [3]: own end 55.5%, middle 40.3%, attacking end 4.2%. Ours: 30.0, 64.2, 5.8%.
  The 2026 report measures no territory, so this gap is judged against an old season.

## What is left

1. **Frees** and 2. **longer possessions** both need the owner: more stoppages, and fewer scores in a ten-minute match.
3. **Scoring from kick-outs.** Ours win the ball but do too little with it.
4. **Running.** Men past 40 m from the ball already ease off (2.7 m/s against 4.8 beside it). Slowing the rest was
   tried on 25 December: it saved only a tenth and moved the attacking play, so it was not kept.

## Sources

1. GAA Games Intelligence Unit, 2026 Gaelic Football Season Analysis: https://www.gaa.ie/api/images/image/upload/t_q-best/prd/iorl25do96olus5pa2wh.pdf
2. Match running of elite under-20 Gaelic footballers (Sport Sciences for Health, 2021): https://link.springer.com/article/10.1007/s11332-021-00760-9
3. McGuckin and others, successful possession in elite Gaelic football (2016 championship): https://core.ac.uk/download/323303152.pdf

Read through a summary of each page, not every page of each source.
