# make            -> native build (Linux, or MSYS2 UCRT64 shell on Windows)
# make RAYLIB_DIR=/path/to/raylib   (dir containing include/ and lib/, or raylib/src)
# make test (rules-engine unit tests) / make run / make shots (headless screenshot run; needs a display or Xvfb)
CC ?= gcc
AR ?= ar
RAYLIB_DIR ?=
CFLAGS := -std=c99 -O2 -Wall -Wextra
SIM_CFLAGS := -std=c99 -O2 -Wall -Wextra
SIM_INC := -Isrc -I../shared/gaa -I../shared/sports_core -I../shared/arena_motion
SIM_LIB := build/libhurling_sim.a
SIM_SRCS := src/game.c src/shared_adapter.c src/motion_bridge.c ../shared/gaa/gaa_common.c ../shared/arena_motion/arena_motion.c ../shared/sports_core/goal_defence.c ../shared/sports_core/gaelic_keeper.c ../shared/sports_core/sports_sim_adapter.c
SIM_HDRS := src/game.h src/shared_adapter.h src/motion_bridge.h ../shared/gaa/gaa_common.h ../shared/gaa/gaa_rules.h ../shared/gaa/gaa_render_tier.h ../shared/gaa/gaa_presentation.h ../shared/arena_motion/arena_motion.h ../shared/sports_core/goal_defence.h ../shared/sports_core/gaelic_keeper.h ../shared/sports_core/sports_sim_adapter.h
SIM_OBJS := build/sim/game.o build/sim/shared_adapter.o build/sim/motion_bridge.o build/sim/gaa_common.o build/sim/arena_motion.o build/sim/goal_defence.o build/sim/gaelic_keeper.o build/sim/sports_sim_adapter.o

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

build/sim:
	mkdir -p build/sim

build/sim/game.o: src/game.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/game.c -o $@

build/sim/shared_adapter.o: src/shared_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/shared_adapter.c -o $@

build/sim/motion_bridge.o: src/motion_bridge.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c src/motion_bridge.c -o $@

build/sim/gaa_common.o: ../shared/gaa/gaa_common.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/gaa/gaa_common.c -o $@

build/sim/arena_motion.o: ../shared/arena_motion/arena_motion.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/arena_motion/arena_motion.c -o $@

build/sim/goal_defence.o: ../shared/sports_core/goal_defence.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/goal_defence.c -o $@

build/sim/gaelic_keeper.o: ../shared/sports_core/gaelic_keeper.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/gaelic_keeper.c -o $@

build/sim/sports_sim_adapter.o: ../shared/sports_core/sports_sim_adapter.c $(SIM_HDRS) | build/sim
	$(CC) $(SIM_CFLAGS) $(SIM_INC) -c ../shared/sports_core/sports_sim_adapter.c -o $@

$(SIM_LIB): $(SIM_OBJS)
	$(AR) rcs $@ $^

sim-lib: $(SIM_LIB)

$(TARGET): src/main.c $(SIM_LIB) src/stadium.c src/sfx.c src/pad.c $(SIM_HDRS)
	$(CC) $(CFLAGS) $(SIM_INC) src/main.c $(SIM_LIB) -o $@ $(LDFLAGS) $(LIBS)

test: $(SIM_LIB)
	$(CC) -std=c99 $(SIM_INC) tests/core_tests.c $(SIM_LIB) -lm -o core_tests && ./core_tests
	$(CC) -std=c99 -Wall -Wextra -Werror -I../shared/gaa ../shared/gaa/tests/gaa_tests.c ../shared/gaa/gaa_common.c -lm -o gaa_tests && ./gaa_tests

run: $(TARGET)
	./$(TARGET)

shots: $(TARGET)
	./$(TARGET) --screenshots

clean:
	rm -rf build/sim $(SIM_LIB) hurling_3d hurling_3d.exe core_tests core_tests.exe gaa_tests gaa_tests.exe v2_*.png

.PHONY: sim-lib run shots test clean
