#!/usr/bin/env bash
# Gaelic ball A/B: the five baseline scenarios, played with each candidate ball
# (#781 S2).
#
# This is the same trace harness the determinism baseline uses, given a ball
# parameter file. "shipped" is the ball the game actually plays with; since S2 was
# decided (2026-11-29) that is Cd 0.20 with a bounce, and the vacuum ball it
# replaced is the "vacuum" column, so the capture still shows before and after.
#
#   bash docs/architecture/baselines/gaelic_ball_ab.sh [OUT_DIR]
#
# Writes <scenario>__<variant>.csv per cell, verifies each cell is deterministic
# over three runs, and prints the summary table plus a trajectory chart when
# python3 is available.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
out=${1:-${BALL_AB_DIR:-build/ball-ab}}
mkdir -p "$out"
export LC_ALL=C

params_dir=shared/sports_core/params
variants=(
  "shipped:$params_dir/ball_gaelic.txt"
  "vacuum:$params_dir/ball_gaelic_vacuum.txt"
  "drag:$params_dir/ball_gaelic_drag.txt"
  "drag_cd020:$params_dir/ball_gaelic_drag_cd020.txt"
  "bounce:$params_dir/ball_gaelic_bounce.txt"
  "drag_bounce:$params_dir/ball_gaelic_drag_bounce.txt"
)
# The two strikes first: identical conditions, so the columns differ only by
# the ball. Then the gameplay scenarios, which answer what that ball does to a match.
scenarios=(strike strike-curve kickout open-play high-field tackle goal)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

${CC:-cc} -std=c99 -O2 -Wall -Wextra -Werror \
  -IGaelic_Football_3d/src -Ishared/gaa -Ishared/sports_core \
  docs/architecture/baselines/gaelic_trace.c Gaelic_Football_3d/src/game.c Gaelic_Football_3d/src/ai_adapter.c \
  shared/gaa/gaa_common.c shared/gaa/gaa_kernel.c shared/gaa/gaa_match_settings.c shared/sports_core/goal_defence.c \
  shared/sports_core/gaelic_keeper.c shared/sports_core/sports_sim_adapter.c \
  shared/sports_core/ball_physics.c shared/sports_core/contest_impulse.c shared/sports_core/ai_intent.c shared/sports_core/ai_intent_ml.c \
  -lm -o "$work/trace"
printf 'commit=%s\n' "$(git rev-parse HEAD)"

for cell in "${variants[@]}"; do
  variant=${cell%%:*}
  params=${cell#*:}
  for scenario in "${scenarios[@]}"; do
    "$work/trace" "$scenario" --ball-params "$params" > "$out/${scenario}__${variant}.csv"
    # Same ball, same seed, same ticks: a candidate that is not deterministic is
    # not a candidate, and this is the cheapest place to find that out.
    for run in 2 3; do
      "$work/trace" "$scenario" --ball-params "$params" > "$work/repeat"
      diff -q "$out/${scenario}__${variant}.csv" "$work/repeat" > /dev/null
    done
    printf '%-22s %s: 3 identical traces, %s\n' "$variant" "$scenario" \
      "$(sha256sum < "$out/${scenario}__${variant}.csv" | cut -d' ' -f1 | cut -c1-16)"
  done
done

if command -v python3 > /dev/null; then
  python3 docs/architecture/baselines/ball_ab.py --runs "$out" \
    --png "$out/ball-ab.png" --markdown "$out/ball-ab.md" > /dev/null
  printf '\nchart:  %s\n' "$out/ball-ab.png"
  printf 'table:  %s\n\n' "$out/ball-ab.md"
  cat "$out/ball-ab.md"
fi
