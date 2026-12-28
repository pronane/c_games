# The real AFL in numbers, and the game beside it

The owner asked on 24 December 2026 for the game to be based on statistics from the last few years.
Real numbers are per team per match unless stated. "Per disposal" makes our short matches comparable.

**Sources**
- Season averages 2024 to 2026: [AFL Tables, yearly totals and averages](https://afltables.com/afl/stats/yearly.html)
- Set-shot accuracy by distance and angle, 2013 to 2024: [AFL.com.au](https://www.afl.com.au/news/1372051/is-goalkicking-getting-better-or-worse-we-look-at-angle-and-distance-trends-from-the-past-10-years)
- What changed in 2026: [One Percenters, how footy changed](https://www.onepercenters.net.au/p/how-did-footy-change-in-2026) and [ball movement](https://www.onepercenters.net.au/p/how-did-ball-movement-change-in-2026)

## Season averages

| | Kicks | Handballs | Marks | Contested marks | Marks inside 50 | Tackles | Frees for | Hit-outs | Inside 50s | Goals | Behinds | Bounces | One-percenters |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 2024 | 212.7 | 142.4 | 92.4 | 9.6 | 11.8 | 60.0 | 17.7 | 37.7 | 51.8 | 12.3 | 8.5 | 6.2 | 43.4 |
| 2025 | 208.2 | 146.6 | 88.5 | 9.4 | 11.8 | 60.2 | 19.4 | 39.3 | 51.7 | 12.3 | 8.8 | 7.0 | 42.5 |
| 2026 | 212.6 | 154.9 | 91.7 | 9.1 | 12.4 | 57.4 | 18.7 | 35.8 | 53.1 | 12.9 | 9.5 | 8.1 | 42.6 |

## Targets, and the game

40 computer-v-computer matches of 10 minutes, the same seeds each time. "Before" is main on 25 December 2026.

| | Real, 2024 to 2026 | Before | Now | |
|---|---|---|---|---|
| Kicks per handball | 1.37 to 1.49 | 1.39 | 1.36 | close |
| Marks per kick | 0.43 | 0.40 | 0.41 | close |
| Tackles per disposal | 0.156 to 0.170 | 0.164 | 0.157 | good |
| Frees per disposal | 0.050 to 0.055 | 0.053 | 0.046 | a little low |
| Hit-outs per disposal | 0.097 to 0.111 | 0.103 | 0.103 | good |
| Inside 50s per disposal | 0.144 to 0.146 | 0.149 | 0.153 | close |
| Goals per disposal | 0.035 | 0.037 | 0.036 | good |
| Goals per inside 50 | 0.24 | 0.25 | 0.23 | good |
| Goals, share of goals and behinds | 0.58 to 0.59 | 0.63 | 0.62 | a little high |
| **Bounces per disposal** | 0.017 to 0.022 | **0.27** | **0.037** | was 13 times too many |
| Marks inside 50 per inside 50 | 0.23 | 0.32 | 0.27 | nearer, still high |
| Contested marks, share of marks | 0.10 to 0.11 | 0.14 | 0.13 | a little high |
| Disposals a live minute | about 9 | 21.0 | 21.6 | see Pace |

"Contested" in the game means an opponent within 2.4 m, which is not exactly Champion Data's definition.
Measure it with `tools/real_numbers.ts`.

**What changed.** A runner looks for a man once he has gone 9 m, and bounces it at 14 m of the 15 m the law allows. He keeps
95% of his pace as he kicks on the run (85% before). Defenders spoil deep marks more often. Set shots are truer; kicks in play
are as before.

## Set shots

The chance of a goal from the spots computer players really kick from, 20 matches or more.

| | 0-15 m | 15-30 m | 30-40 m | 40-50 m | 50 m+ |
|---|---|---|---|---|---|
| Real, 2022 to 2024 | 87 to 91% | 75 to 77% | 58 to 59% | 45 to 47% | 27 to 30% |
| Game before | 77% (few) | 58% | 49% | 46% | none taken |
| Game now | 80% (few) | 63% | 55% | 51% | none taken |

`tests/shot.spec.ts` holds the straight 30 m shot at 0.70, give or take 0.05. The game now sits at 0.75, the top of that range. The
AFL figures would allow a little more, but that is an agreed number, so moving it is the owner's decision.

## Pace

2026 teams averaged 4.28 s between disposals in the same chain (4.41 s in 2025). A match has about 720 disposals in
80 minutes of clock, or 9 a minute.

On 26 December 2026 the owner watched the game beside slower versions and chose the slower one. Computer players now stand
over a crowded mark for 4 s (0.7 s before), look for 3.5 s before running on from one in space (0.45 s), and take 1.35 s to
settle after a gather (0.8 s). The match is also shown in real time unless the player picks 1.25x or 1.5x; 1.25x was the default.

40 matches, except the first column of game figures, which is 24.

| | Real | Before slowing | Now | |
|---|---|---|---|---|
| Seconds between a team's disposals | 4.28 | 2.99 | 4.02 | close |
| Disposals a minute, whole match | about 9 | 16.9 | 13.4 | still quick: more changes of hands |
| Kicks per handball | 1.37 to 1.49 | 1.38 | 1.43 | good |
| Marks per kick | 0.43 | 0.40 | 0.43 | good |
| Tackles per disposal | 0.156 to 0.170 | 0.181 | 0.174 | close |
| Frees per disposal | 0.050 to 0.055 | 0.049 | 0.049 | close |
| Goals per disposal | 0.035 | 0.034 | 0.042 | high |
| Bounces per disposal | 0.017 to 0.022 | 0.036 | 0.070 | high |
| Marks inside 50 per inside 50 | 0.23 | 0.27 | 0.35 | high |
| Ball live, share of the clock | not found | 0.80 | 0.65 | men stand over marks |

On 28 December 2026 steps taken on a mark stopped counting as running with the ball, which had made a player bounce it the
moment he played on, and kicks on the run were made to spray a little more. 48 matches, against the "Now" column just above:
bounces 0.029 a disposal, goals 0.034, frees 0.062 (a little high), marks inside 50 0.34 an entry (still high), tackles 0.174,
kicks per handball 1.45, 4.03 s between a team's disposals. Results over 24 matches can differ by 10% or more, so compare changes over
at least 48.

These replace the "Now" column above where they differ. The game's gap ends at a stoppage or a set shot, so it is close to the
published measure but not the same.
