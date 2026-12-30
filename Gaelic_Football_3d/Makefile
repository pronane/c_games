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
SIM_LIB := build/libgaelic_sim.a
SIM_HDRS := src/game.h src/shared_adapter.h src/motion_match.h src/motion_cache.h src/action_motion.h src/release_visual.h src/gaelic_motion_traj.h ../shared/gaa/gaa_common.h ../shared/gaa/gaa_kernel.h ../shared/gaa/gaa_rules.h ../shared/gaa/gaa_render_tier.h ../shared/gaa/gaa_presentation.h ../shared/gaa/gaa_season.h ../shared/gaa/gaa_match_settings.h ../shared/gaa/gaa_netplay.h ../shared/netplay/c/netplay.h ../shared/arena_motion/arena_motion.h ../shared/arena_motion/capture_harness.h ../shared/sports_core/broadcast_director.h ../shared/sports_core/lower_third.h ../shared/sports_core/set_piece.h ../shared/sports_core/period_break.h ../shared/sports_core/goal_defence.h ../shared/sports_core/gaelic_keeper.h ../shared/sports_core/sports_sim_adapter.h
# shared AI headers are struct-layout inputs (#969): every object that includes
# ai_adapter.h (which includes ai_intent.h) must rebuild when they change.
SIM_HDRS += ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h ../shared/sports_core/ai_acceptance.h ../shared/sports_core/tactical_telemetry.h
SIM_OBJS := build/sim/game.o build/sim/shared_adapter.o build/sim/motion_match.o build/sim/motion_cache.o build/sim/action_motion.o build/sim/release_visual.o build/sim/ai_adapter.o build/sim/ai_intent.o build/sim/ai_intent_ml.o build/sim/ai_acceptance.o build/sim/ball_presentation.o build/sim/gaa_common.o build/sim/gaa_kernel.o build/sim/gaa_season.o build/sim/gaa_match_settings.o build/sim/pad_common.o build/sim/frame_governor.o build/sim/motion_sidecar.o build/sim/arena_motion.o build/sim/learned_match.o build/sim/capture_harness.o build/sim/goal_defence.o build/sim/gaelic_keeper.o build/sim/sports_sim_adapter.o build/sim/ball_physics.o build/sim/contest_impulse.o build/sim/broadcast_director.o build/sim/lower_third.o build/sim/set_piece.o build/sim/period_break.o
NET_OBJS := build/sim/netplay.o build/sim/netplay_ws.o

ifneq ($(RAYLIB_DIR),)
CFLAGS += -I$(RAYLIB_DIR)/include -I$(RAYLIB_DIR)
LDFLAGS += -L$(RAYLIB_DIR)/lib -L$(RAYLIB_DIR)
endif
ifeq ($(OS),Windows_NT)
TARGET := gaelic_football.exe
LIBS := -lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lwinhttp -lm -static-libgcc
NET_EXTRA := -lwinhttp -lopengl32 -lglfw3
else
TARGET := gaelic_football
NET_EXTRA :=
LIBS := -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
endif

$(TARGET): src/main.c ../shared/sports_core/sim_hash_dump.h src/meshy_clips.h src/tactical_map.h src/tactical_camera.h $(SIM_LIB) $(NET_OBJS) $(SIM_HDRS) ../shared/arena_motion/run_gait.h ../shared/arena_motion/jump_arc.h ../shared/arena_motion/body_pose.h ../shared/arena_motion/strike_moves.h src/stadium.c src/sfx.c src/pad.c src/contact_ik.c src/contact_ik.h
	$(CC) $(CFLAGS) $(SIM_INC) src/main.c src/contact_ik.c $(NET_OBJS) $(SIM_LIB) -o $@ $(LDFLAGS) $(LIBS)

build/sim:
	mkdir -p build/sim

build/sim/game.o: src/game.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/game.c -o $@

build/sim/shared_adapter.o: src/shared_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/shared_adapter.c -o $@

build/sim/motion_match.o: src/motion_match.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/motion_match.c -o $@

build/sim/learned_match.o: ../shared/arena_motion/learned_match.c ../shared/arena_motion/learned_match.h ../shared/arena_motion/arena_motion.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/learned_match.c -o $@

build/sim/motion_cache.o: src/motion_cache.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/motion_cache.c -o $@

build/sim/action_motion.o: src/action_motion.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/action_motion.c -o $@

build/sim/release_visual.o: src/release_visual.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/release_visual.c -o $@

build/sim/ai_adapter.o: src/ai_adapter.c src/ai_adapter.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/ai_adapter.c -o $@

build/sim/ball_presentation.o: src/ball_presentation.c src/ball_presentation.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/ball_presentation.c -o $@

build/sim/ai_intent.o: ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h ../shared/sports_core/ai_acceptance.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_intent.c -o $@

build/sim/ai_intent_ml.o: ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_intent_ml.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_acceptance.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_intent_ml.c -o $@
build/sim/ai_acceptance.o: ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_acceptance.h ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent_ml.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ai_acceptance.c -o $@

build/sim/gaa_common.o: ../shared/gaa/gaa_common.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_common.c -o $@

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

build/sim/motion_sidecar.o: ../shared/gaa/motion_sidecar.c ../shared/gaa/motion_sidecar.h | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/motion_sidecar.c -o $@

build/sim/netplay.o: ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay.h ../shared/netplay/c/netplay_ws.h | build/sim
	$(CC) $(SIM_CFLAGS) -D_DEFAULT_SOURCE -I../shared/netplay/c -c ../shared/netplay/c/netplay.c -o $@

build/sim/netplay_ws.o: ../shared/netplay/c/netplay_ws.c ../shared/netplay/c/netplay_ws.h | build/sim
	$(CC) $(SIM_CFLAGS) -D_DEFAULT_SOURCE -I../shared/netplay/c -c ../shared/netplay/c/netplay_ws.c -o $@

build/sim/arena_motion.o: ../shared/arena_motion/arena_motion.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/arena_motion.c -o $@

build/sim/capture_harness.o: ../shared/arena_motion/capture_harness.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/capture_harness.c -o $@

build/sim/broadcast_director.o: ../shared/sports_core/broadcast_director.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/broadcast_director.c -o $@

build/sim/lower_third.o: ../shared/sports_core/lower_third.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/lower_third.c -o $@

build/sim/set_piece.o: ../shared/sports_core/set_piece.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/set_piece.c -o $@

build/sim/period_break.o: ../shared/sports_core/period_break.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/period_break.c -o $@

build/sim/goal_defence.o: ../shared/sports_core/goal_defence.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/goal_defence.c -o $@

build/sim/gaelic_keeper.o: ../shared/sports_core/gaelic_keeper.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/gaelic_keeper.c -o $@

build/sim/sports_sim_adapter.o: ../shared/sports_core/sports_sim_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/sports_sim_adapter.c -o $@

build/sim/ball_physics.o: ../shared/sports_core/ball_physics.c ../shared/sports_core/ball_physics.h $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/ball_physics.c -o $@

build/sim/contest_impulse.o: ../shared/sports_core/contest_impulse.c ../shared/sports_core/contest_impulse.h $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/contest_impulse.c -o $@

$(SIM_LIB): $(SIM_OBJS)
	$(AR) rcs $@ $^

sim-lib: $(SIM_LIB)

tactical-map-camera-tests: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tests/tactical_map_camera_tests.c $(SIM_LIB) -lm -o build/tactical_map_camera_tests && ./build/tactical_map_camera_tests

# Observation-only adapter build; normal builds do not compile the observer.
tactical-quota-probe: $(SIM_LIB)
	$(CC) $(SIM_CFLAGS) -Werror $(SIM_INC) -DGA_AI_QUOTA_PROBE tools/tactical_quota_probe.c src/ai_adapter.c $(SIM_LIB) -lm -o build/tactical_quota_probe

tactical-quota-probe-tests: tactical-quota-probe
	$(CC) $(SIM_CFLAGS) -Werror $(SIM_INC) tools/tactical_quota_probe.c $(SIM_LIB) -lm -o build/tactical_quota_probe_ref
	python3 tests/tactical_quota_probe_tests.py

tactical-ownership-probe: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(SIM_INC) tools/tactical_ownership_probe.c $(SIM_LIB) -lm -o tactical_ownership_probe

tactical-ownership-full-update-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/tactical_ownership_full_update_tests.c $(SIM_LIB) -lm -o tactical_ownership_full_update_tests && ./tactical_ownership_full_update_tests

team-spacing-probe: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tools/team_spacing_probe.c $(SIM_LIB) -lm -o team_spacing_probe

core-tests: $(SIM_LIB)
	$(CC) -std=c99 $(SIM_INC) tests/core_tests.c $(SIM_LIB) -lm -o core_tests && ./core_tests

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
human-control-tests: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra $(SIM_INC) tests/human_control_tests.c $(SIM_LIB) -lm -o human_control_tests && ./human_control_tests

ai-match-ab: $(SIM_LIB)
	$(CC) -std=c99 -Wall -Wextra -ffp-contract=off -Isrc $(SIM_INC) tests/ai_match_ab.c $(SIM_LIB) -lm -o ai_match_ab && ./ai_match_ab

# #1050: carriers run through catches, pickups, kicks and hand-passes.
carry-motion-tests: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tests/carry_motion_tests.c $(SIM_LIB) -lm -o build/carry_motion_tests && ./build/carry_motion_tests

# What carriers do over ten seeded AI matches; --check holds it to the targets proposed on #1050.
possession-probe: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tools/possession_probe.c $(SIM_LIB) -lm -o build/possession_probe && ./build/possession_probe --check

# What a person playing the home side meets: his tackles land on the man, and no frees for a shape he cannot see.
played-match-probe: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tools/played_match_probe.c $(SIM_LIB) -lm -o build/played_match_probe && ./build/played_match_probe --check

# Who gets a computer player's kick-pass (#1188): most find their man, and he takes them in the air.
kick-pass-probe: $(SIM_LIB)
	$(CC) $(SIM_CFLAGS) -Werror $(SIM_INC) tools/kick_pass_probe.c $(SIM_LIB) -lm -o build/kick_pass_probe && ./build/kick_pass_probe --check

# A second referee over twenty whole matches: every playing rule kept or whistled (GAA Official Guide, March 2026).
rules-probe: $(SIM_LIB)
	$(CC) $(SIM_CFLAGS) -Werror $(SIM_INC) tools/rules_probe.c $(SIM_LIB) -lm -o build/rules_probe && ./build/rules_probe --check 20

# Twelve whole matches, throw-in to final whistle (#698): nothing breaks or gets stuck, and either side can win.
# Our matches next to the GAA's own figures for 2026: a report, not a gate.
match-stats: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tools/match_stats.c $(SIM_LIB) -lm -o build/match_stats && ./build/match_stats

full-match-probe: $(SIM_LIB)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror $(FP_CFLAGS) $(SIM_INC) tools/full_match_probe.c $(SIM_LIB) -lm -o build/full_match_probe && ./build/full_match_probe --check

# #1045: planted feet do not slide, strides stay human, at every running speed.
run-gait-tests:
	mkdir -p build && $(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/run_gait_tests.c -lm -o build/run_gait_tests && ./build/run_gait_tests
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/ball_spin_tests.c -lm -o build/ball_spin_tests && ./build/ball_spin_tests

# A leap leaves the ground, follows gravity, peaks when the hands need it and lands on planted feet.
jump-arc-tests:
	mkdir -p build && $(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/jump_arc_tests.c -lm -o build/jump_arc_tests && ./build/jump_arc_tests

# Hands, feet and trunk put where a move needs them, and the kicks in Sprite Forge's recipes: shared by every C game.
body-pose-tests:
	mkdir -p build && $(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/body_pose_tests.c -lm -o build/body_pose_tests && ./build/body_pose_tests
	python3 ../shared/arena_motion/tests/test_strike_moves.py

ai-intent-contract-tests:
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ai_intent_ml_tests.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_intent.c -lm -o ai_intent_ml_tests && ./ai_intent_ml_tests

test: core-tests fixed-step-tests difficulty-tests pad-tests gov-tests gov-guard-tests human-control-tests ai-match-ab carry-motion-tests possession-probe played-match-probe kick-pass-probe rules-probe full-match-probe run-gait-tests jump-arc-tests body-pose-tests ai-intent-contract-tests tactical-quota-probe-tests tactical-ownership-full-update-tests tactical-map-camera-tests
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc src/ball_presentation.c tests/ball_presentation_tests.c -lm -o ball_presentation_tests && ./ball_presentation_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa ../shared/gaa/tests/gaa_creation_suite_tests.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_match_settings.c -lm -o gaa_creation_suite_tests && ./gaa_creation_suite_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa -I../shared/sports_core ../shared/gaa/tests/gaa_tests.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_match_settings.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c -lm -o gaa_tests && ./gaa_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ball_physics_tests.c ../shared/sports_core/ball_physics.c -lm -o ball_physics_tests && ./ball_physics_tests --check ../shared/sports_core/contracts/ball_physics_vectors.json && ./ball_physics_tests --params ../shared/sports_core/params
	python3 ../shared/sports_core/tests/test_ball_physics_vectors.py
	python3 ../shared/sports_core/tests/check_no_rule_leakage.py
	python3 ../shared/sports_core/tests/check_portable_sim_math.py
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/contest_impulse_tests.c ../shared/sports_core/contest_impulse.c -lm -o contest_impulse_tests && ./contest_impulse_tests --check ../shared/sports_core/contracts/contest_impulse_vectors.json && ./contest_impulse_tests --params ../shared/sports_core/params/contest_gaelic.txt
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/goal_defence_tests.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/aussie_goal_line.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c -lm -o goal_defence_tests && ./goal_defence_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc -I../shared/gaa tests/motion_tests.c src/motion_match.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c -lm -o motion_tests && ./motion_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc -I../shared/gaa tests/motion_cache_tests.c src/motion_cache.c src/motion_match.c src/action_motion.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c -lm -o motion_cache_tests
	python3 tests/run_motion_cache_tests.py ./motion_cache_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc -I../shared/gaa tests/action_motion_tests.c src/action_motion.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c -lm -o action_motion_tests && ./action_motion_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc -I../shared/gaa tests/release_visual_tests.c src/release_visual.c -lm -o release_visual_tests && ./release_visual_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc tests/contact_ik_tests.c src/contact_ik.c -lm -o contact_ik_tests && ./contact_ik_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/grip_contact_tests.c -lm -o grip_contact_tests && ./grip_contact_tests
	$(CC) -std=c99 -Wall -Wextra ../shared/arena_motion/tests/arena_motion_tests.c ../shared/arena_motion/arena_motion.c -lm -o arena_motion_tests && ./arena_motion_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/learned_match_tests.c ../shared/arena_motion/learned_match.c ../shared/arena_motion/arena_motion.c -lm -o learned_match_tests && ./learned_match_tests
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/learned_match_ab.c ../shared/arena_motion/learned_match.c ../shared/arena_motion/arena_motion.c -lm -o learned_match_ab && ./learned_match_ab ../shared/arena_motion/tests/data/mm_scenarios.amsc ../shared/arena_motion/models/gait_v1.amlm learned_match_ab_report.json
	$(CC) -std=c99 -Wall -Wextra -Isrc $(SIM_INC) tests/matcher_sim_tests.c $(SIM_LIB) -lm -o matcher_sim_tests && ./matcher_sim_tests
	$(CC) -std=c99 -Wall -Wextra -Isrc $(SIM_INC) tests/ai_sim_tests.c $(SIM_LIB) -lm -o ai_sim_tests && ./ai_sim_tests
	$(CC) -std=c99 -Wall -Wextra -ffp-contract=off -Isrc $(SIM_INC) tests/ai_outcome_collect.c $(SIM_LIB) -lm -o ai_outcome_collect && ./ai_outcome_collect --smoke
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ai_intent_ml_tests.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_intent.c -lm -o ai_intent_ml_tests && ./ai_intent_ml_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ai_acceptance_tests.c ../shared/sports_core/ai_acceptance.c -lm -o ai_acceptance_tests && ./ai_acceptance_tests
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ai_intent_ml_ab.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_intent.c -lm -o ai_intent_ml_ab && ./ai_intent_ml_ab ../shared/sports_core/models/tactical_v1.aai ai_ab_report.json
	$(CC) -std=c99 -O0 -Wall -Wextra -Werror -I../shared/sports_core ../shared/sports_core/tests/ai_intent_ml_ab.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_intent.c -lm -o ai_intent_ml_ab_O0 && ./ai_intent_ml_ab_O0 ../shared/sports_core/models/tactical_v1.aai ai_ab_report_O0.json
	grep -v cpu_us ai_ab_report.json > aiml_o2.txt && grep -v cpu_us ai_ab_report_O0.json > aiml_o0.txt && diff aiml_o2.txt aiml_o0.txt
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/arena_motion ../shared/arena_motion/tests/capture_harness_tests.c ../shared/arena_motion/capture_harness.c -o capture_harness_tests && ./capture_harness_tests
	python3 ../shared/arena_motion/tests/test_manifest.py
	python3 tools/gen_gaelic_motion_traj.py --check
	python3 tests/motion_coverage_tests.py
	python3 tests/contact_provenance_tests.py
	python3 tests/contact_pose_compare_tests.py
	python3 tools/gen_action_root_path.py --check
	python3 ../shared/arena_motion/tests/test_parity_vectors.py
	python3 ../shared/arena_motion/tests/test_corpus_audit.py
	python3 ../shared/arena_motion/tests/test_sprite_forge_export_alignment.py
	python3 ../shared/arena_motion/tests/test_budget_audit.py
	python3 ../shared/arena_motion/budget_audit.py
	python3 ../shared/arena_motion/tests/test_capture_harness.py
	python3 ../shared/arena_motion/tests/test_trace_validator.py
	python3 tests/shorts_skin_tests.py
	python3 tests/shorts_motion_tests.py
	python3 tests/review_frames_tests.py
	python3 tests/review_video_tests.py
	python3 tests/hand_reference_tests.py
	python3 tests/model_import_tests.py
	python3 tests/glb_image_format_tests.py
	python3 tests/foot_probe_tests.py
	python3 tests/pbr_render_tests.py
	python3 tests/kick_lean_audit_tests.py
	python3 tests/kick_release_alignment_tests.py
	python3 tests/action_path_tests.py
	python3 tests/frontend_baseline_tests.py
	python3 tests/docs_contract_tests.py
	python3 tests/settings_screen_contract_tests.py
	python3 ../docs/architecture/baselines/test_ball_ab.py
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa tests/motion_sidecar_tests.c ../shared/gaa/motion_sidecar.c -lm -o motion_sidecar_tests && ./motion_sidecar_tests
# Headless raylib 5.5 animation-only tool: GNU ld discards all draw code.
# Uses the vendored raylib source, not an installed renderer; no display needed.
RAYLIB55_SRC := ../TurboTumble64/deps/raylib-5.5/src
motion_headless: tools/motion_headless.c tools/raylib_headless_support.c src/main.c src/contact_ik.c src/game.c src/shared_adapter.c src/motion_match.c src/motion_cache.c src/action_motion.c src/release_visual.c src/ai_adapter.c src/ai_adapter.h $(wildcard src/*.h) src/stadium.c src/sfx.c src/pad.c src/ball_presentation.c src/ball_presentation.h $(RAYLIB55_SRC)/rmodels.c $(RAYLIB55_SRC)/raylib.h $(RAYLIB55_SRC)/raymath.h ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_kernel.h ../shared/gaa/gaa_common.h ../shared/gaa/gaa_season.c ../shared/gaa/gaa_season.h ../shared/gaa/gaa_match_settings.c ../shared/gaa/gaa_match_settings.h ../shared/gaa/pad_common.c ../shared/gaa/pad_common.h ../shared/gaa/frame_governor.c ../shared/gaa/frame_governor.h ../shared/gaa/motion_sidecar.c ../shared/gaa/motion_sidecar.h ../shared/arena_motion/learned_match.c ../shared/arena_motion/learned_match.h ../shared/arena_motion/run_gait.h ../shared/arena_motion/jump_arc.h ../shared/arena_motion/body_pose.h ../shared/arena_motion/strike_moves.h ../shared/gaa/gaa_rules.h ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay_ws.c ../shared/netplay/c/netplay.h ../shared/arena_motion/arena_motion.c ../shared/arena_motion/arena_motion.h ../shared/arena_motion/capture_harness.c ../shared/arena_motion/capture_harness.h ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ai_intent.h ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_acceptance.c ../shared/sports_core/ai_acceptance.h ../shared/sports_core/ai_intent_ml.h
	$(CC) -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter -D_DEFAULT_SOURCE -DEXTERNAL_CONFIG_FLAGS -DSUPPORT_MODULE_RMODELS -DSUPPORT_FILEFORMAT_GLTF -ffunction-sections -fdata-sections -I$(RAYLIB55_SRC) -Isrc -I../shared/gaa -I../shared/arena_motion -I../shared/netplay/c -I../shared/sports_core tools/motion_headless.c tools/raylib_headless_support.c $(RAYLIB55_SRC)/rmodels.c src/game.c src/ball_presentation.c src/shared_adapter.c src/motion_match.c src/motion_cache.c src/action_motion.c src/release_visual.c src/ai_adapter.c ../shared/sports_core/ai_intent.c ../shared/sports_core/ai_intent_ml.c ../shared/sports_core/ai_acceptance.c src/contact_ik.c ../shared/gaa/gaa_common.c ../shared/gaa/gaa_kernel.c ../shared/gaa/gaa_season.c ../shared/gaa/gaa_match_settings.c ../shared/gaa/pad_common.c ../shared/gaa/frame_governor.c ../shared/gaa/motion_sidecar.c ../shared/netplay/c/netplay.c ../shared/netplay/c/netplay_ws.c ../shared/arena_motion/arena_motion.c ../shared/arena_motion/learned_match.c ../shared/arena_motion/capture_harness.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/ball_physics.c ../shared/sports_core/contest_impulse.c ../shared/sports_core/broadcast_director.c ../shared/sports_core/replay_presentation.c ../shared/sports_core/lower_third.c ../shared/sports_core/set_piece.c ../shared/sports_core/period_break.c -Wl,--gc-sections -lm $(NET_EXTRA) -o $@
test-motion-model: motion_headless
	$(CC) -std=c99 -O2 -Wall -Wextra -ffp-contract=off -I../shared/arena_motion ../shared/arena_motion/tests/test_portable_math.c ../shared/arena_motion/arena_motion.c -lm -o test_portable_math
	./test_portable_math
	python3 tests/ame_pose_parity_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/run_motion_model_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/shorts_runtime_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/hand_mesh_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/hand_transition_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/hand_grip_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 tests/ground_ball_hands_tests.py ./motion_headless assets/models/gaelic_player.glb
	python3 ../shared/arena_motion/tests/test_capture_harness.py

run: $(TARGET)
	./$(TARGET)

shots: $(TARGET)
	./$(TARGET) --screenshots

package-linux-x64: gaelic_football
	python3 tools/package_desktop.py --platform linux-x64 --binary ./gaelic_football --out ./dist --smoke

package-windows-x64: gaelic_football.exe
	python tools/package_desktop.py --platform windows-x64 --binary ./gaelic_football.exe --out ./dist --raylib-dir "$(RAYLIB_DIR)" --smoke

clean:
	rm -f tactical_ownership_probe tactical_ownership_probe.exe build/tactical_quota_probe build/tactical_quota_probe_ref
	rm -rf build/sim $(SIM_LIB) gaelic_football gaelic_football.exe core_tests core_tests.exe fixed_step_tests fixed_step_tests.exe gaa_tests gaa_tests.exe goal_defence_tests goal_defence_tests.exe motion_tests motion_tests.exe arena_motion_tests arena_motion_tests.exe motion_cache_tests motion_cache_tests.exe action_motion_tests action_motion_tests.exe release_visual_tests release_visual_tests.exe contact_ik_tests contact_ik_tests.exe motion_sidecar_tests motion_sidecar_tests.exe learned_match_tests learned_match_tests.exe learned_match_ab learned_match_ab.exe learned_match_ab_report.json matcher_sim_tests matcher_sim_tests.exe ai_intent_ml_tests ai_intent_ml_tests.exe ai_intent_ml_ab ai_intent_ml_ab.exe ai_intent_ml_ab_O0 ai_intent_ml_ab_O0.exe ai_acceptance_tests ai_acceptance_tests.exe ai_ab_report.json ai_ab_report_O0.json aiml_o2.txt aiml_o0.txt ai_sim_tests ai_sim_tests.exe ai_match_ab ai_match_ab.exe ai_outcome_collect ai_outcome_collect.exe motion_headless motion_headless.exe team_spacing_probe team_spacing_probe.exe v2_*.png human_control_tests human_control_tests.exe
.PHONY: body-pose-tests sim-lib match-stats run shots test core-tests fixed-step-tests test-motion-model team-spacing-probe clean human-control-tests tactical-ownership-probe tactical-quota-probe tactical-quota-probe-tests ai-match-ab carry-motion-tests possession-probe played-match-probe kick-pass-probe rules-probe full-match-probe run-gait-tests ai-intent-contract-tests tactical-ownership-full-update-tests tactical-map-camera-tests package-linux-x64 package-windows-x64
