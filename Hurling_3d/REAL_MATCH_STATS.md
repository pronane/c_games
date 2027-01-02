# Real hurling in numbers, and how our matches compare

Asked for by the owner on 24 Dec 2026: use research on recent seasons to build statistics, and how plays work, that feed the game.

## Match-stat scorecard v0.1.0

Status: **exploratory reference, not a calibrated gate**. The primary reference
is the GAA Games Intelligence Unit's 2026 senior inter-county analysis (92
games); alternate years/studies are labelled in the source notes below. These
are published aggregate values, not match-level distributions. No target bands
or confidence intervals are inferred from a single aggregate. The existing
before/now table is historical aggregate evidence, not an exact-SHA baseline.

Metric definitions used by `tools/match_stats.c`:

| Metric | Definition | Unit | Reference status |
|---|---|---|---|
| Possessions | One team's unbroken control until a score, wide, dead ball for the other side, or opponent possession | possessions per match / share | 2026 published comparison |
| Shot-ending possessions | Shot-taking possessions ÷ all possessions | share | 2026 published comparison |
| Shot conversion | Goals plus points ÷ shots; open play and placed balls reported separately | share | 2026 published comparison |
| Puck-out length | First-touch distance from the restart end: short inside 45 m, medium 45–65 m, long past 65 m | share by band | 2026 report gives categories; distances are this tool's interpretation |
| Puck-out retention | Puck-outs retained by the kicking side ÷ puck-outs with a first touch | share overall and by length | 2026 published comparison |
| Pass completion | Same-team possession following a recorded hurley pass or hand pass ÷ recorded passes of that type | share by pass type | No published completion reference identified |
| Passes per possession | Recorded hurley passes plus hand passes ÷ possessions | passes per possession | 2026 published comparison |
| Free frequency | Recorded free awards ÷ possessions | free awards per possession | 2026 published comparison; awards are counted, not deduplicated to possessions |
| Score origin | Scores attributed to a puck-out or to the runner's non-puck-out possession category ÷ all scores | share by origin | 2026 analysis distinguishes puck-outs and turnovers; the current runner's non-puck-out category is only a proxy and can include other restart origins |
| Running distance | Summed sampled player displacement ÷ active player-minutes, grouped by the tool's line mapping | metres per player-minute | Published positional study; simulation line mapping is an approximation |
| High-speed running | Sampled displacement at or above 17 km/h ÷ active player-minutes | metres per player-minute | Published positional study |
| Peak speed | Maximum 0.33-second-smoothed sampled speed | km/h | Published positional study |

The current C runner defaults to 100 matches of 600 seconds, with seeds
`424242 + index * 7919`; it accepts match count, duration, and first seed as
arguments. Its terminal summary remains pooled; `--json` preserves each seed's
metrics for descriptive distributions and per-match percentiles. The
puck-out distances and line/role mapping are implementation-specific and must
not be presented as exact reproductions of the reference study's coding.
Its source accounting distinguishes puck-out from non-puck-out; do not call the
latter a verified turnover-only score source.

Not yet measured by this scorecard: solo/lift/strike event mix, hooks and
blocks, shot-type and shot-distance distributions beyond current internal
zones, support runs, role occupancy or team shape. These remain explicitly
unmeasured; no target band is assigned without suitable reference data and
reviewed telemetry.

### Broadcast-facing questions

The report prioritizes match narratives spectators can follow: **who is ahead
on the scoreboard; where are puck-outs going and who wins the first ball; are
scores coming from puck-outs or turnovers; and how do shot location, wides and
placed balls shape conversion?** The GAA's 2026 analysis and the cited match
reports discuss puck-out length/retention, scoring origin, turnovers, shot
zones and late scoring, so these measures connect to real match analysis.
They are broadcast-context measures, not a claim that all telecasts expose
them as on-screen stats. Preserve the 45/65 m length-cut interpretation and
simulation line mapping caveats: reference reporting doesn't specify those
same measurement boundaries. Keep the 2017–2020 running study distinct from
2026 inter-county match statistics.

### Generate an exact-SHA-labelled diagnostic report

From the repository root, after building the simulation library:

```sh
COMMIT=$(git rev-parse HEAD)
Hurling_3d/build/match_stats 100 600 424242 \
  --commit "$COMMIT" --json /tmp/hurling-matches.json
python3 -m shared.gameplay_acceptance.scorecard \
  --input /tmp/hurling-matches.json --sport hurling --commit "$COMMIT" \
  --out /tmp/hurling-scorecard.json
```

The native target is built by `make -C Hurling_3d match-stats` (or compile
`tools/match_stats.c` against the simulation library to choose report
arguments). Distributions are per configured seed and the normal-approximate
interval is descriptive of that sample only, not a GAA population interval or
a calibrated pass band. Reports are diagnostic-only because the runner does
not verify worktree cleanliness.

Measure ours with `make match-stats`. It is a report, not a gate.

**How to compare.** A real match is 70 minutes. Ours is two five-minute halves on a sped-up clock, so totals differ on purpose. Compare the shares and rates, not the totals.

## The table

Real figures are senior inter-county, 2026 season, 92 games [1], unless marked. Ours are computer-v-computer matches of ten minutes: 150 before (24 December), 200 now (2 January 2027, with learned passing and defending).

| | Real | Ours before | Ours now | |
|---|---|---|---|---|
| Puck-outs that go long | 55.4% | 9.9% | 54.2% | right |
| Puck-outs that go short | 36.4% | 46.8% | 34.2% | right |
| Own puck-outs kept, all | 70.7% | 81.4% | 70.0% | right |
| Own long puck-outs kept | 50.4% | 46.5% | 61.6% | too high |
| Scored after keeping a long one | 44.0% | 39.1% | 48.3% | a little high |
| Scored after keeping a short one | 24.2% | 42.0% | 33.4% | still high |
| Shots that score | 60.2% | 61.7% | 63.8% | close |
| Open-play shots that score | 54.9% | 59.7% | 57.6% | close |
| Frees: possessions that win one | about 18% | 2.3% | 21.1% | a little high |
| Shots from placed balls | 26.5% | 0.8% | 14.4% | nearer |
| Passes struck with the hurley | 63% | 12.6% | 61.5% | right |
| Passes in a possession | 1.87 | 2.73 | 2.00 | close |
| Possessions that end in a shot | about 53% | 72.2% | 59.2% | nearer |
| Goals as a share of scores | about 7% | 10.5% | 12.2% | a little high |
| Metres a minute, by line [2] | 98 to 125 | 242 to 290 | 143 to 181 | nearer, midfielders 181 against 123 |
| Top speed [2] | about 31 km/h | about 32 km/h | 32.4 to 33.1 km/h | close |

"About" marks a figure worked out from the report's own averages: possessions 145 a game for both teams, 77 shots, 25.9 frees, 3.06 goals. Top speed was first given here as 39.6 km/h: the report was counting men being set on their spots at restarts. Short, medium and long are not given in metres in the report. We read short as inside the 45 m line and long as past the 65 m line.

## How plays work

- **Where scores start.** 52.5% from a turnover, 47.5% from a puck-out [1]. A team's own puck-outs give 31 to 35% of its scores, the other side's 13 to 15% [1].
- **Long against short.** A long puck-out is a coin toss, but the winner scores 44% of the time. A short one is kept, but scores 24% of the time, because there is a whole side to play through [1]. An earlier study found the same: 0.59 points for each long puck-out, 0.41 mid-range, 0.24 short [3].
- **Pressed or not.** Limerick, pressed high, went short to a back to play through the lines, then long to a tall half-forward when space opened. A team-mate switched wings to pull the marker out of his way [4].
- **The breaking ball decides it.** In the first half of the 2024 final Clare won 13 of Cork's 14 long puck-outs, 11 of 12 on the break. Cork scored nothing from puck-outs in that half [5].
- **A sweeper kills direct ball.** In the 2025 final Tipperary played a spare man in front of goal behind tight full-backs. In the second half Cork had 36 possessions, lost 29 and scored 0-2; Tipperary took 3-8 straight from those turnovers [6].
- **How the ball is lost.** Misplaced struck passes and tackles make up almost half, 50-50 balls 11.8%, sidelines 7.5% [1]. Just over half of all possessions end in a turnover [1].
- **Long deliveries get riskier the further back they start.** Kept 33% from behind the 45, 42% from 45 to 55 m, 58% from 55 to 65 m, 73% between the 65s (5,297 passes, 2017 to 2019) [3].
- **Shooting.** 72 to 78% score from the best central zone at the top level, 54 to 64% from the next one out [1]. In 2020 six of ten counties took over 40% of their shots from outside the 65 [3].
- **Winners.** 42 shots to 34, two goals to one, half their possessions lost against 57.5% [1].
- **Late goals.** 60% come after half-time and over a third in the last quarter [1].
- **Running.** Half-backs and midfield cover most, about 9.1 km. Full-backs and full-forwards about 7.1 km. About one metre in six is above 17 km/h [2].

## How it has changed

| | |
|---|---|
| 2010 final | 48 hand passes tried, 36 struck passes [7] |
| 2020 final | 85 hand passes tried, 104 struck passes [7] |
| 2020 championship | 2.4 goals a game [7] |
| 2023 championship | 3.55 goals a game [7] |
| 2026, 92 games | 100 hand passes, 169 struck passes, 3.06 goals [1] |

Rucks fell from 18.5 a game in January 2026 to 6.3 in July [1], so summer hurling is the one to copy.

## What to change next, in order

1. **Frees.** Done on 26 December, agreed by the owner. The fouls were there already: the referee waved play on for nearly all of them. He now plays advantage only for a man running clear, and computer defenders foul a little more. Points are tried from as far out as the 65; four in five go over.
2. **Struck passes.** Done on 26 December, agreed by the owner. He strikes one more often than not when it is on, 14 m or more. Passes under that still go by hand. Struck passes kept went up, from 66% to 78%: nobody running to meet a hard-hit ball could catch it, and now they can.
3. **Pace.** Done in part on 25 December: men more than about 35 m from the ball now jog, and those by it or under its flight still go flat out. Running fell by a quarter, and running over 17 km/h by over half in the full lines. Again on 28 December, agreed by the owner: a man off the ball eases right down when the other side has it or nobody does, and nobody sprints to a dead ball. The side with the ball keeps moving. When its men jogged too, they hung back as free men in midfield and everything got easier to score from. Then on 2 January, asked for by the owner, midfielders: over a third of their running was chasing loose balls that two team-mates were nearer to. Now the two nearest go and the rest ease back into place. Midfielders went from 211 m a minute to 173, and ran 88 m of it over 17 km/h where they had run 137.
4. **Building from a short puck-out.** Done in part on 28 December, agreed by the owner: scored from 32% of the time, was 37%, real 24%. The side without the ball drops off to get men behind it while it is in the other half, and a second man fills the gap goal-side of the carrier. Struck passes kept fell from 78% to 75% with it. Players go for goal only from in front now, and take the point from a tighter angle, which keeps goals at about two a match.
5. **Shooting.** Done on 28 December, asked for by the owner: 56% of shots from play score (real 55), 75% of placed balls (real 75). That costs two points a match, about 15 now where there were 17 or 18. It also brought scores from puck-outs, short and long, nearer the real rates. A player's own point attempts and frees now drift by the same odds, also asked for by the owner; a low shot at goal still goes where he aims it.
6. **Choosing a pass.** Done on 2 January, asked for by the owner (#831): computer players learned it. Two passes in five were picked at random in 5,000 of our own matches, and two small networks learned what each was worth on the scoreboard 20 seconds later. A side that uses them beats a side that uses the old rules about 60 times in 100 when they don't draw, over 800 matches neither had seen. Struck passes kept went from 75% to 81%. What moved the wrong way: both sides now work more shots, and score too often from a short puck-out.
7. **Defending.** Done on 2 January, asked for by the owner (#831). Each side was given its own way of defending at random in 4,380 of our matches, and the score said what was worth having. Opponents are now picked up all over the field and not only within 50 m of goal, the marker stands on the ball's side of his man to cut the pass out, the second man comes from further away and waits deeper, and the first man gets well in front of a carrier before he tackles. Possessions that end in a shot fell from 63% to 59%, and struck passes kept from 81% to 77%. Teaching the passing again against the new defending made no difference.

## Sources

1. GAA Games Intelligence Unit, 2026 Hurling Season Analysis: https://www.gaa.ie/api/images/image/upload/t_q-best/prd/q9e6wx6oqfsl0m7yel8z.pdf
2. The Between-Competition Running Demands of Elite Hurling Match-Play (50 players, 34 games, 2017 to 2020): https://pmc.ncbi.nlm.nih.gov/articles/PMC8621312/
3. Irish Examiner on studies by S. Flynn (2017 to 2019) and by O'Brien, Martin and Bradley (77 games, 2018 to 2020): https://www.irishexaminer.com/sport/gaa/arid-40318484.html
4. Irish Times, Munster final 2025: https://www.irishtimes.com/sport/gaelic-games/2025/06/03/munster-final-tactical-analysis-cork-must-be-sharper-with-puckouts-against-limerick/
5. Irish Times, All-Ireland final 2024: https://www.irishtimes.com/sport/gaelic-games/2024/07/23/tactical-analysis-clare-got-their-numbers-right-but-its-hard-to-measure-sheer-magic/
6. Irish Times, All-Ireland final 2025: https://www.irishtimes.com/sport/gaelic-games/2025/07/22/how-tipperary-capitalised-on-corks-chronic-lack-of-flexibility-to-take-all-ireland-title/
7. Irish Times, scoring rates, May 2024: https://www.irishtimes.com/sport/gaelic-games/2024/05/18/buckle-up-dont-blink-how-hurling-scoring-rates-continue-to-rise/

Read through a summary of each page, not every page of each source. Three more academic papers could not be opened.
