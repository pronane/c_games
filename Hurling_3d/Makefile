# make            -> native build (Linux, or MSYS2 UCRT64 shell on Windows)
# make RAYLIB_DIR=/path/to/raylib   (dir containing include/ and lib/, or raylib/src)
# make test (rules-engine unit tests) / make run / make shots (headless screenshot run; needs a display or Xvfb)
CC ?= gcc
AR ?= ar
RAYLIB_DIR ?=
# 827: keep the frontend's headless hash path and the sim bit-identical across
# compilers/platforms. Do not add -ffast-math.
FP_CFLAGS := -ffp-contract=off
CFLAGS := -std=c99 -O2 -Wall -Wextra $(FP_CFLAGS)
SIM_CFLAGS := -std=c99 -O2 -Wall -Wextra $(FP_CFLAGS)
SIM_INC := -Isrc -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion -I../shared/netplay/c
SIM_LIB := build/libhurling_sim.a
FULL_MATCH_BIN := build/hurling_full_match_acceptance
FULL_MATCH_TRACE := evidence/full_match_simulation_seed_20261204.jsonl
SIM_SRCS := src/game.c src/shared_adapter.c src/motion_bridge.c src/motion_meta.c src/ai_bridge.c src/release_visual.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_match_settings.c ../shared/gaa/motion_sidecar.c ../shared/gaa/pad_common.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent_ml.c ../shared/arena_motion/capture_harness.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c ../shared/sports_core/broadcast_director.c ../shared/sports_core/replay_presentation.c ../shared/sports_core/lower_third.c ../shared/sports_core/set_piece.c ../shared/sports_core/period_break.c
SIM_HDRS := src/game.h src/pass_choice.h src/pass_choice_weights.h src/shared_adapter.h src/motion_bridge.h src/motion_meta.h src/release_visual.h ../shared/gaa/gaa_common.h ../shared/gaa/gaa_kernel.h ../shared/gaa/gaa_rules.h ../shared/gaa/gaa_render_tier.h ../shared/gaa/gaa_presentation.h ../shared/gaa/gaa_season.h ../shared/gaa/gaa_match_settings.h ../shared/gaa/gaa_netplay.h ../shared/netplay/c/netplay.h ../shared/arena_motion/arena_motion.h ../shared/arena_motion/capture_harness.h ../shared/sports_core/goal_defence.h ../shared/sports_core/gaelic_keeper.h ../shared/sports_core/sports_sim_adapter.h ../shared/sports_core/ball_physics.h ../shared/sports_core/broadcast_director.h ../shared/sports_core/replay_presentation.h ../shared/sports_core/lower_third.h ../shared/sports_core/set_piece.h ../shared/sports_core/period_break.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h
SIM_OBJS := build/sim/game.o build/sim/shared_adapter.o build/sim/motion_bridge.o build/sim/motion_meta.o build/sim/ai_bridge.o build/sim/release_visual.o build/sim/gaa_common.o build/sim/gaa_kernel.o build/sim/gaa_season.o build/sim/gaa_match_settings.o build/sim/motion_sidecar.o build/sim/pad_common.o build/sim/frame_governor.o build/sim/arena_motion.o build/sim/learned_match.o build/sim/ai_intent.o build/sim/ai_intent_ml.o build/sim/ai_acceptance.o build/sim/capture_harness.o build/sim/goal_defence.o build/sim/gaelic_keeper.o build/sim/sports_sim_adapter.o build/sim/ball_physics.o build/sim/broadcast_director.o build/sim/replay_presentation.o build/sim/lower_third.o build/sim/set_piece.o build/sim/period_break.o
NET_OBJS := build/sim/netplay.o build/sim/netplay_ws.o
# game.c includes ai_bridge.h, which in turn exposes shared tactical types.
SIM_HDRS += src/ai_bridge.h ../shared/sports_core/ai_acceptance.h ../shared/sports_core/tactical_telemetry.h

ifneq ($(RAYLIB_DIR),)
CFLAGS += -I$(RAYLIB_DIR)/include -I$(RAYLIB_DIR)
LDFLAGS += -L$(RAYLIB_DIR)/lib -L$(RAYLIB_DIR)
endif
ifeq ($(OS),Windows_NT)
TARGET := hurling_3d.exe
LIBS := -lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lwinhttp -lm -static-libgcc
NET_EXTRA := -lwinhttp -lopengl32 -lglfw3
else
TARGET := hurling_3d
NET_EXTRA :=
LIBS := -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
endif

$(TARGET): src/main.c ../shared/sports_core/sim_hash_dump.h src/tactical_map.h src/tactical_camera.h src/audio_profile.c src/audio_profile.h $(SIM_LIB) $(NET_OBJS) src/my_club.c src/club_profile.c src/club_profile.h src/stadium.c src/sfx.c src/pad.c $(SIM_HDRS)
	$(CC) $(CFLAGS) $(SIM_INC) src/main.c src/audio_profile.c $(NET_OBJS) $(SIM_LIB) -o $@ $(LDFLAGS) $(LIBS)

build/sim:
	mkdir -p build/sim

build/sim/game.o: src/game.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/game.c -o $@

build/sim/shared_adapter.o: src/shared_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/shared_adapter.c -o $@

build/sim/motion_bridge.o: src/motion_bridge.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/motion_bridge.c -o $@

build/sim/motion_meta.o: src/motion_meta.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/motion_meta.c -o $@

build/sim/release_visual.o: src/release_visual.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/release_visual.c -o $@

build/sim/gaa_common.o: ../shared/gaa/gaa_common.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_common.c -o $@

build/sim/motion_sidecar.o: ../shared/gaa/motion_sidecar.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/motion_sidecar.c -o $@

build/sim/gaa_kernel.o: ../shared/gaa/gaa_kernel.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_kernel.c -o $@

build/sim/gaa_season.o: ../shared/gaa/gaa_season.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_season.c -o $@

build/sim/gaa_match_settings.o: ../shared/gaa/gaa_match_settings.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_match_settings.c -o $@

build/sim/pad_common.o: ../shared/gaa/pad_common.c ../shared/gaa/pad_common.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/pad_common.c -o $@

build/sim/frame_governor.o: ../shared/gaa/frame_governor.c ../shared/gaa/frame_governor.h ../shared/gaa/gaa_render_tier.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/frame_governor.c -o $@

build/sim/netplay.o: ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay.h ../shared/netplay/c/netplay_ws.h | build/sim
	$(CC) $(SIM_CFLAGS) -D_DEFAULT_SOURCE -I../shared/netplay/c -c ../shared/netplay/c/netplay.c -o $@

build/sim/netplay_ws.o: ../shared/netplay/c/netplay_ws.c ../shared/netplay/c/netplay_ws.h | build/sim
	$(CC) $(SIM_CFLAGS) -D_DEFAULT_SOURCE -I../shared/netplay/c -c ../shared/netplay/c/netplay_ws.c -o $@

build/sim/arena_motion.o: ../shared/arena_motion/arena_motion.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/arena_motion.c -o $@

build/sim/learned_match.o: ../shared/arena_motion/learned_match.c ../shared/arena_motion/learned_match.h ../shared/arena_motion/arena_motion.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/learned_match.c -o $@

build/sim/ai_bridge.o: src/ai_bridge.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/ai_bridge.c -o $@

build/sim/ai_intent.o: ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h ../shared/sports_core/ai_acceptance.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_intent.c -o $@

build/sim/ai_intent_ml.o: ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_intent_ml.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_acceptance.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_intent_ml.c -o $@
build/sim/ai_acceptance.o: ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_acceptance.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_acceptance.c -o $@

build/sim/capture_harness.o: ../shared/arena_motion/capture_harness.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/capture_harness.c -o $@

build/sim/goal_defence.o: ../shared/sports_core/goal_defence.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/goal_defence.c -o $@

build/sim/gaelic_keeper.o: ../shared/sports_core/gaelic_keeper.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/gaelic_keeper.c -o $@

build/sim/ball_physics.o: ../shared/sports_core/ball_physics.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ball_physics.c -o $@

build/sim/broadcast_director.o: ../shared/sports_core/broadcast_director.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/broadcast_director.c -o $@

build/sim/replay_presentation.o: ../shared/sports_core/replay_presentation.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/replay_presentation.c -o $@

build/sim/lower_third.o: ../shared/sports_core/lower_third.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/lower_third.c -o $@

build/sim/set_piece.o: ../shared/sports_core/set_piece.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/set_piece.c -o $@

build/sim/period_break.o: ../shared/sports_core/period_break.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/period_break.c -o $@

build/sim/sports_sim_adapter.o: ../shared/sports_core/sports_sim_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/sports_sim_adapter.c -o $@

$(SIM_LIB): $(SIM_OBJS)
	$(AR) rcs $@ $^

sim-lib: $(SIM_LIB)

# #1050: what carriers do over ten seeded AI matches, held to the targets proposed on the issue.
# Report only: AI matches measured the way the GAA measures real ones (REAL_MATCH_STATS.md)
match-stats: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -ffp-contract=off -Isrc -Itools -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion -I../shared/netplay/c tools/match_stats.c $(SIM_LIB) -lm -o build/match_stats && ./build/match_stats

# How the computer players' passing is learned and judged (#831): a tool, not a test.
pass-choice-lab: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -ffp-contract=off -Isrc -Itools -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion -I../shared/netplay/c tools/pass_choice_lab.c $(SIM_LIB) -lm -o build/pass_choice_lab

possession-probe: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -ffp-contract=off -Isrc -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion -I../shared/netplay/c tools/possession_probe.c $(SIM_LIB) -lm -o build/possession_probe && ./build/possession_probe --check

tactical-map-camera-tests: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tests/tactical_map_camera_tests.c $(SIM_LIB) -lm -o build/tactical_map_camera_tests && ./build/tactical_map_camera_tests

core-tests: $(SIM_LIB)
	$(CC) -std=c99 $(SIM_INC) tests/core_tests.c $(SIM_LIB) -lm -o core_tests && ./core_tests

matcher-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/matcher_sim_tests.c $(SIM_LIB) -lm -o matcher_sim_tests && ./matcher_sim_tests

sim-invariance-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/sidecar_sim_invariance_tests.c $(SIM_LIB) -lm -o sidecar_sim_invariance_tests && ./sidecar_sim_invariance_tests

ai-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/ai_sim_tests.c $(SIM_LIB) -lm -o ai_sim_tests && ./ai_sim_tests

ai-match-ab: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra -ffp-contract=off $(SIM_INC) tests/ai_match_ab.c $(SIM_LIB) -lm -o ai_match_ab && ./ai_match_ab
	$(CC) -std=c99 -Wall -Wextra -ffp-contract=off $(SIM_INC) tests/ai_outcome_collect.c $(SIM_LIB) -lm -o ai_outcome_collect && ./ai_outcome_collect --smoke
human-control-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/human_control_tests.c $(SIM_LIB) -lm -o human_control_tests && ./human_control_tests
broadcast-presentation-tests: src/broadcast_presentation.c tests/broadcast_presentation_tests.c src/broadcast_presentation.h src/game.h | build/sim
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) src/broadcast_presentation.c tests/broadcast_presentation_tests.c -o build/sim/broadcast_presentation_tests && build/sim/broadcast_presentation_tests

audio-profile-tests: src/audio_profile.c tests/audio_profile_tests.c src/audio_profile.h src/game.h | build/sim
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) src/audio_profile.c tests/audio_profile_tests.c -o build/sim/audio_profile_tests && build/sim/audio_profile_tests

club-profile-tests: src/club_profile.c tests/club_profile_tests.c src/club_profile.h | build/sim
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) src/club_profile.c tests/club_profile_tests.c -o build/sim/club_profile_tests && build/sim/club_profile_tests

my-club-tests: src/my_club.c src/club_profile.c tests/my_club_tests.c src/club_profile.h | build/sim
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) -Isrc tests/my_club_tests.c -o build/sim/my_club_tests && cd build/sim && ./my_club_tests

full-match-capture-tests: src/full_match_capture.c tests/full_match_capture_tests.c src/full_match_capture.h $(SIM_LIB) | build/sim
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) src/full_match_capture.c tests/full_match_capture_tests.c $(SIM_LIB) -lm -o build/sim/full_match_capture_tests && build/sim/full_match_capture_tests

$(FULL_MATCH_BIN): tools/full_match_acceptance.c $(SIM_LIB) | build/sim
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -ffp-contract=off $(SIM_INC) $< $(SIM_LIB) -lm -o $@

test-full-match: $(FULL_MATCH_BIN)
	@set -eu; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; $(FULL_MATCH_BIN) --seed 20261204 --trace "$$tmp/first.jsonl"; $(FULL_MATCH_BIN) --seed 20261204 --trace "$$tmp/second.jsonl"; cmp "$$tmp/first.jsonl" "$$tmp/second.jsonl"; python3 tools/validate_full_match_trace.py "$$tmp/first.jsonl"; cmp "$$tmp/first.jsonl" "$(FULL_MATCH_TRACE)"; echo "full-match trace matches the checked-in deterministic fixture"

asset-provenance-tests:
	python3 tools/asset_provenance_audit.py
	python3 -m unittest tests/test_photogrammetry_preflight.py
	python3 tools/photogrammetry_preflight.py --json

sidecar-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror $(SIM_INC) tests/motion_sidecar_tests.c src/motion_meta.c ../shared/gaa/motion_sidecar.c -lm -o motion_sidecar_tests && ./motion_sidecar_tests

difficulty-tests: $(SIM_LIB)
	$(CC) -std=c99 $(SIM_INC) tests/difficulty_tier_tests.c $(SIM_LIB) -lm -o difficulty_tests && ./difficulty_tests

pad-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa ../shared/gaa/tests/pad_common_tests.c ../shared/gaa/pad_common.c -lm -o pad_common_tests && ./pad_common_tests

gov-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa ../shared/gaa/tests/frame_governor_tests.c ../shared/gaa/frame_governor.c -lm -o frame_governor_tests && ./frame_governor_tests

gov-guard-tests: $(SIM_LIB)
	$(CC) -std=c99 $(SIM_INC) tests/governor_sim_guard_tests.c $(SIM_LIB) -lm -o governor_sim_guard_tests && ./governor_sim_guard_tests

fixed-step-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/fixed_step_tests.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c -lm -o fixed_step_tests && ./fixed_step_tests

director-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/broadcast_director_tests.c ../shared/sports_core/broadcast_director.c -lm -o broadcast_director_tests && ./broadcast_director_tests

replay-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/replay_presentation_tests.c ../shared/sports_core/replay_presentation.c -lm -o replay_presentation_tests && ./replay_presentation_tests

presentation-cost:
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/presentation_cost.c ../shared/sports_core/broadcast_director.c ../shared/sports_core/replay_presentation.c ../shared/sports_core/lower_third.c ../shared/sports_core/set_piece.c ../shared/sports_core/period_break.c -lm -o presentation_cost && ./presentation_cost

period-break-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/period_break_tests.c ../shared/sports_core/period_break.c -lm -o period_break_tests && ./period_break_tests

set-piece-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/set_piece_tests.c ../shared/sports_core/set_piece.c -lm -o set_piece_tests && ./set_piece_tests

lower-third-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/lower_third_tests.c ../shared/sports_core/lower_third.c -lm -o lower_third_tests && ./lower_third_tests

test: core-tests sidecar-tests sim-invariance-tests fixed-step-tests difficulty-tests pad-tests gov-tests gov-guard-tests director-tests replay-tests lower-third-tests set-piece-tests period-break-tests presentation-cost matcher-tests ai-tests ai-match-ab broadcast-presentation-tests audio-profile-tests club-profile-tests my-club-tests full-match-capture-tests asset-provenance-tests possession-probe test-full-match human-control-tests tactical-map-camera-tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa -I../shared/sports_core ../shared/gaa/tests/gaa_tests.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_match_settings.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c -lm -o gaa_tests && ./gaa_tests
	python3 ../shared/arena_motion/tests/test_budget_audit.py
	python3 ../shared/arena_motion/budget_audit.py
	python3 ../shared/sports_core/tests/check_no_rule_leakage.py
	python3 ../shared/sports_core/tests/check_portable_sim_math.py
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/grip_contact_tests.c -lm -o grip_contact_tests && ./grip_contact_tests
	python3 tests/settings_screen_contract_tests.py

RAYLIB55_SRC := ../TurboTumble64/deps/raylib-5.5/src
motion_headless: tools/motion_headless.c ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_acceptance.h tools/raylib_headless_support.c src/main.c src/audio_profile.c src/game.c src/shared_adapter.c src/motion_bridge.c src/motion_meta.c src/ai_bridge.c src/release_visual.c $(wildcard src/*.h) src/my_club.c src/club_profile.c src/club_profile.h src/stadium.c src/sfx.c src/pad.c $(RAYLIB55_SRC)/rmodels.c $(RAYLIB55_SRC)/raylib.h $(RAYLIB55_SRC)/raymath.h ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_kernel.h ../shared/gaa/gaa_common.h ../shared/gaa/gaa_season.c ../shared/gaa/gaa_season.h ../shared/gaa/gaa_match_settings.c ../shared/gaa/gaa_match_settings.h ../shared/gaa/pad_common.c ../shared/gaa/pad_common.h ../shared/gaa/frame_governor.c ../shared/gaa/frame_governor.h ../shared/gaa/gaa_rules.h ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay_ws.c ../shared/netplay/c/netplay.h ../shared/arena_motion/arena_motion.c ../shared/arena_motion/arena_motion.h ../shared/arena_motion/learned_match.c ../shared/arena_motion/learned_match.h ../shared/arena_motion/capture_harness.c ../shared/arena_motion/capture_harness.h ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c ../shared/sports_core/broadcast_director.c ../shared/sports_core/replay_presentation.c ../shared/gaa/motion_sidecar.c
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter -D_DEFAULT_SOURCE -DHURLING_HEADLESS -DEXTERNAL_CONFIG_FLAGS -DSUPPORT_MODULE_RMODELS -DSUPPORT_FILEFORMAT_GLTF -ffunction-sections -fdata-sections -I$(RAYLIB55_SRC) -Isrc -I../shared/gaa -I../shared/netplay/c -I../shared/arena_motion -I../shared/sports_core tools/motion_headless.c tools/raylib_headless_support.c $(RAYLIB55_SRC)/rmodels.c ../shared/sports_core/ai_acceptance.c src/audio_profile.c src/game.c src/shared_adapter.c src/motion_bridge.c src/motion_meta.c src/ai_bridge.c src/release_visual.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_match_settings.c ../shared/gaa/pad_common.c ../shared/gaa/frame_governor.c ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay_ws.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent_ml.c ../shared/arena_motion/capture_harness.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c ../shared/sports_core/broadcast_director.c ../shared/sports_core/replay_presentation.c ../shared/sports_core/lower_third.c ../shared/sports_core/set_piece.c ../shared/sports_core/period_break.c -Wl,--gc-sections -lm $(NET_EXTRA) -o $@ ../shared/gaa/motion_sidecar.c

test-motion-model: motion_headless
	$(CC) -std=c99 -O2 -Wall -Wextra -ffp-contract=off -I../shared/arena_motion ../shared/arena_motion/tests/test_portable_math.c ../shared/arena_motion/arena_motion.c -lm -o test_portable_math
	./test_portable_math
	./motion_headless assets/hurler_squad.glb
	./motion_headless assets/hurler_home.glb
	python3 tests/squad_model_tests.py

run: $(TARGET)
	./$(TARGET)

shots: $(TARGET)
	./$(TARGET) --screenshots

clean:
	rm -rf build/sim $(SIM_LIB) hurling_3d hurling_3d.exe core_tests core_tests.exe motion_sidecar_tests motion_sidecar_tests.exe sidecar_sim_invariance_tests sidecar_sim_invariance_tests.exe matcher_sim_tests matcher_sim_tests.exe ai_sim_tests ai_sim_tests.exe ai_match_ab ai_match_ab.exe ai_outcome_collect ai_outcome_collect.exe fixed_step_tests fixed_step_tests.exe broadcast_director_tests broadcast_director_tests.exe replay_presentation_tests replay_presentation_tests.exe lower_third_tests lower_third_tests.exe set_piece_tests set_piece_tests.exe period_break_tests period_break_tests.exe presentation_cost presentation_cost.exe gaa_tests gaa_tests.exe difficulty_tests difficulty_tests.exe pad_common_tests pad_common_tests.exe frame_governor_tests frame_governor_tests.exe governor_sim_guard_tests governor_sim_guard_tests.exe grip_contact_tests grip_contact_tests.exe motion_headless motion_headless.exe v2_*.png $(FULL_MATCH_BIN) human_control_tests human_control_tests.exe

.PHONY: sim-lib run shots test core-tests matcher-tests ai-tests human-control-tests sidecar-tests fixed-step-tests test-motion-model test-full-match full-match-capture-tests broadcast-presentation-tests audio-profile-tests club-profile-tests my-club-tests asset-provenance-tests match-stats pass-choice-lab clean tactical-map-camera-tests
