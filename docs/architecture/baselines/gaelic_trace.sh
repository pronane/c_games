#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
export LC_ALL=C
printf 'commit=%s\n' "$(git rev-parse HEAD)"
${CC:-cc} -std=c99 -O2 -Wall -Wextra -Werror -IGaelic_Football_3d/src -Ishared/gaa -Ishared/sports_core \
  docs/architecture/baselines/gaelic_trace.c Gaelic_Football_3d/src/game.c Gaelic_Football_3d/src/ai_adapter.c \
  shared/gaa/gaa_common.c shared/gaa/gaa_kernel.c shared/gaa/gaa_match_settings.c shared/sports_core/goal_defence.c shared/sports_core/gaelic_keeper.c \
  shared/sports_core/sports_sim_adapter.c shared/sports_core/ball_physics.c \
  shared/sports_core/contest_impulse.c shared/sports_core/ai_intent.c shared/sports_core/ai_intent_ml.c \
  -lm -o "$out/trace"
for scenario in kickout open-play high-field tackle goal; do
  "$out/trace" "$scenario" > "$out/reference"
  for run in {2..10}; do
    "$out/trace" "$scenario" > "$out/repeat"
    diff -u "$out/reference" "$out/repeat"
  done
  if [[ $scenario == kickout ]]; then grep -q '^release,' "$out/reference"; fi
  printf '%s: 10 identical traces, %s\n' "$scenario" "$(sha256sum < "$out/reference" | cut -d' ' -f1)"
  if [[ -n ${TRACE_DIR:-} ]]; then mkdir -p "$TRACE_DIR"; cp "$out/reference" "$TRACE_DIR/gaelic-$scenario.csv"; fi
done
