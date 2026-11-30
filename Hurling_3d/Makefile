# make            -> native build (Linux, or MSYS2 UCRT64 shell on Windows)
# make RAYLIB_DIR=/path/to/raylib   (dir containing include/ and lib/, or raylib/src)
# make test (rules-engine unit tests) / make run / make shots (headless screenshot run; needs a display or Xvfb)
CC ?= gcc
RAYLIB_DIR ?=
CFLAGS := -std=c99 -O2 -Wall -Wextra
ifneq ($(RAYLIB_DIR),)
CFLAGS += -I$(RAYLIB_DIR)/include -I$(RAYLIB_DIR)
LDFLAGS += -L$(RAYLIB_DIR)/lib -L$(RAYLIB_DIR)
endif
ifeq ($(OS),Windows_NT)
TARGET := hurling_3d.exe
LIBS := -lraylib -lglfw3 -lopengl32 -lgdi32 -lwinmm -lm -static-libgcc
else
TARGET := hurling_3d
LIBS := -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
endif

$(TARGET): src/main.c src/game.c src/shared_adapter.c src/shared_adapter.h src/motion_bridge.c src/motion_bridge.h ../shared/gaa/gaa_common.c ../shared/gaa/gaa_common.h ../shared/gaa/gaa_rules.h ../shared/arena_motion/arena_motion.c ../shared/arena_motion/arena_motion.h ../shared/sports_core/goal_defence.c ../shared/sports_core/goal_defence.h ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/gaelic_keeper.h ../shared/sports_core/sports_sim_adapter.c ../shared/sports_core/sports_sim_adapter.h src/game.h src/stadium.c src/sfx.c src/pad.c
	$(CC) $(CFLAGS) -Isrc -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion src/main.c src/game.c src/shared_adapter.c src/motion_bridge.c ../shared/gaa/gaa_common.c ../shared/arena_motion/arena_motion.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c -o $@ $(LDFLAGS) $(LIBS)

test:
	$(CC) -std=c99 -Isrc -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion tests/core_tests.c src/game.c src/shared_adapter.c src/motion_bridge.c ../shared/gaa/gaa_common.c ../shared/arena_motion/arena_motion.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c -lm -o core_tests && ./core_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa ../shared/gaa/tests/gaa_tests.c ../shared/gaa/gaa_common.c -lm -o gaa_tests && ./gaa_tests

run: $(TARGET)
	./$(TARGET)

shots: $(TARGET)
	./$(TARGET) --screenshots

clean:
	rm -f hurling_3d hurling_3d.exe core_tests core_tests.exe gaa_tests gaa_tests.exe v2_*.png

.PHONY: run shots test clean
