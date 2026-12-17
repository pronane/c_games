# Tactical quota diagnostic (#964)

This is an **observational headless probe**, not a gameplay-quality or fairness
gate. It captures shared contest-intent decisions during live simulation ticks,
before the adapter applies its movement rules. The adapter separately handles
actual contest/chaser movement; a shared contest selection is **not** a live
contest won or a claim that a team won the ball.

```sh
make -C Gaelic_Football_3d tactical-quota-probe-tests
cd Gaelic_Football_3d
./build/tactical_quota_probe learned ../shared/sports_core/models/tactical_outcome_v1.aai 20 10800 > quota-learned.csv
```

Use `rule`, `learned`, or `hybrid`, a model path, a number of seeds, and a
number of 60 Hz ticks per seed. Seeds start at 1; 10800 ticks is 180 seconds.
The observer is enabled only in this special build. On every tactical adapter
call it records raw score winners, actual quota-processed selections and
conditional demotions by physical team. It then **only observes**, never
applies, a counterfactual selection with the same player states in reversed
team-block order. Physical identities are mapped back before comparison. The
API has no team identity and formation targets can depend on array index;
`swapped_changed` counts contest-kind differences only, not target differences.
A score/rescoring failure terminates the probe instead of silently reporting
incomplete data. Off-field players are omitted by the adapter as usual.

`calls` counts adapter calls; `raw_*`, `final_*`, `demoted_*` and `swapped_*`
are player-call totals. `both_raw`, `over_quota`, `final_over_quota` and
`swapped_changed` count adapter calls. `free_awards` uses `GameState.fouls`,
which includes rule infractions, not just foul tackles. Match summaries can
confirm aggregate parity; a rolling digest of the game's existing per-tick
state hash also helps detect trajectory changes, but cannot prove full-state
identity. Compare the same revision, mode, model and build flags, and do not refresh pinned match reports
to conceal changed behavior.

## Initial sampled observation

On main `0ea80eec`, 20 CPU-v-CPU seeds × 180 seconds, tactical AI enabled,
support disabled, three-v-three enabled, and `tactical_outcome_v1.aai` for
learned and hybrid modes, the following sums were observed. These are counts
of **intent decisions**, not tackles, possession wins, or visual quality.

| mode | calls | raw contest home/away | demotions home/away | calls over quota | swapped selection differs |
|---|---:|---:|---:|---:|---:|
| rule | 193832 | 26177 / 30965 | 0 / 0 | 0 | 0 |
| learned | 181679 | 92818 / 89304 | 36207 / 3510 | 26357 | 24819 |
| hybrid | 183519 | 75914 / 77866 | 23799 / 3875 | 19035 | 16701 |

The learned counterfactual retained 88374 home / 54031 away contest intents,
versus actual 56611 / 85794. Hybrid retained 72749 / 53357 versus actual
52115 / 73991. The actual post-demotion count still exceeded quota on 41
learned and 49 hybrid calls. Rule mode did not exceed the quota in these
samples. Ordering differences occurred in every learned/hybrid seed. These
results demonstrate input-order sensitivity in sampled **live-state intent
inputs**, not causation of live possession asymmetry. Different modes have
different trajectories and call counts; these are not paired treatment
effect estimates.

An independently instrumented adapter yielded the same per-seed quota
counts. Its 20-seed match telemetry (including pickup/tackle and spacing)
matched an uninstrumented build in each mode. The checked-in observer also
matched 20-seed per-tick rolling state hashes against a non-observer build in
all three modes. Its smoke test checks match-summary and rolling-hash parity
and accounting invariants without pinning the bias.
Full-match video, independent model/seed evaluation and a symmetry-safe,
team-aware policy remain necessary before changing production behavior.
