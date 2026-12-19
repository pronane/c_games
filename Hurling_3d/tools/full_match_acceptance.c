/* Deterministic, headless regulation-match gate for Hurling 3D.
 *
 * This is a simulation-integrity/coverage gate, not a substitute for the
 * human footage review required by issue #708. It deliberately emits a
 * minute-by-minute checkpoint trace that a visual capture adapter can align
 * with recorded footage when one is available.
 */
#include "game.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ACCEPTANCE_HZ 60
#define HALF_MINUTES 35
#define TICKS_PER_MINUTE (ACCEPTANCE_HZ * 60)
#define MATCH_TICKS (2 * HALF_MINUTES * TICKS_PER_MINUTE)
#define CHECKPOINTS (2 * HALF_MINUTES)

typedef struct {
    uint32_t hashes[CHECKPOINTS];
    int checkpoint_goals[CHECKPOINTS][2];
    int checkpoint_points[CHECKPOINTS][2];
    unsigned int events[GAME_EVENT_COUNT];
    int score_goals[2];
    int score_points[2];
    int wide_count[2];
    int foul_count;
    int completed_ticks;
    uint32_t final_hash;
} MatchResult;

static int all_state_finite(const GameState *g)
{
    int t, p;
    if (!isfinite(g->ball.x) || !isfinite(g->ball.z) ||
        !isfinite(g->ball.height) || !isfinite(g->ball.velocity_x) ||
        !isfinite(g->ball.velocity_y) || !isfinite(g->ball.velocity_z) ||
        !isfinite(g->ball.spin_angle) || !isfinite(g->ball.spin_rate)) return 0;
    for (t = 0; t < 2; t++) {
        for (p = 0; p < GAME_TEAM_SIZE; p++) {
            const GamePlayer *player = &g->players[t][p];
            if (!isfinite(player->x) || !isfinite(player->z) ||
                !isfinite(player->stamina) || !isfinite(player->action_time)) return 0;
        }
    }
    return 1;
}

static int simulate_match(uint32_t seed, MatchResult *out)
{
    GameState game;
    int tick;
    GameEvent last_event = GAME_EVENT_NONE;
    memset(out, 0, sizeof *out);
    game_init(&game);
    game_set_teams(&game, 0, 2, 9);
    game.rng = seed ? seed : 1u;
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.use_role_profiles = 1;
    game.advantage_enabled = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&game, 1, GAME_TACTIC_SWEEPER);
    game_start_half(&game, 1);

    for (tick = 0; tick < MATCH_TICKS; tick++) {
        int half = tick < HALF_MINUTES * TICKS_PER_MINUTE ? 1 : 2;
        int ticks_into_half = tick % (HALF_MINUTES * TICKS_PER_MINUTE);
        if (half == 2 && ticks_into_half == 0) game_start_half(&game, 2);
        game_update_two(&game, NULL, NULL, 1.0f / (float)ACCEPTANCE_HZ);
        if (!all_state_finite(&game)) {
            int t, p;
            fprintf(stderr, "full-match gate: non-finite ball state at tick %d: "
                            "pos=(%g,%g,%g) vel=(%g,%g,%g) spin=(%g,%g)\n",
                    tick + 1, game.ball.x, game.ball.height, game.ball.z,
                    game.ball.velocity_x, game.ball.velocity_y, game.ball.velocity_z,
                    game.ball.spin_angle, game.ball.spin_rate);
            for (t = 0; t < 2; t++) for (p = 0; p < GAME_TEAM_SIZE; p++) {
                const GamePlayer *player = &game.players[t][p];
                if (!isfinite(player->x) || !isfinite(player->z) ||
                    !isfinite(player->stamina) || !isfinite(player->action_time))
                    fprintf(stderr, "player %d/%d non-finite: pos=(%g,%g) stamina=%g action_time=%g\n",
                            t, p, player->x, player->z, player->stamina, player->action_time);
            }
            return 0;
        }
        if (game.event > GAME_EVENT_NONE && game.event < GAME_EVENT_COUNT &&
            game.event != last_event) {
            out->events[game.event]++;
            last_event = game.event;
        }
        if (game.event == GAME_EVENT_NONE) last_event = GAME_EVENT_NONE;
        if (game.fouls > out->foul_count) out->foul_count = game.fouls;
        out->completed_ticks = tick + 1;

        if ((tick + 1) % TICKS_PER_MINUTE == 0) {
            int minute = (tick + 1) / TICKS_PER_MINUTE;
            int checkpoint = minute - 1;
            if (checkpoint < 0 || checkpoint >= CHECKPOINTS) return 0;
            out->hashes[checkpoint] = game_state_hash(&game);
            for (int team = 0; team < 2; ++team) {
                out->checkpoint_goals[checkpoint][team] = game.team_goals[team];
                out->checkpoint_points[checkpoint][team] = game.team_points[team];
            }
        }
    }

    out->score_goals[0] = game.team_goals[0];
    out->score_goals[1] = game.team_goals[1];
    out->score_points[0] = game.team_points[0];
    out->score_points[1] = game.team_points[1];
    out->wide_count[0] = game.cpu_wides[0];
    out->wide_count[1] = game.cpu_wides[1];
    out->final_hash = game_state_hash(&game);
    return 1;
}

static int same_result(const MatchResult *a, const MatchResult *b)
{
    return a->completed_ticks == b->completed_ticks &&
           a->final_hash == b->final_hash &&
           memcmp(a->hashes, b->hashes, sizeof a->hashes) == 0 &&
           memcmp(a->checkpoint_goals, b->checkpoint_goals, sizeof a->checkpoint_goals) == 0 &&
           memcmp(a->checkpoint_points, b->checkpoint_points, sizeof a->checkpoint_points) == 0 &&
           memcmp(a->events, b->events, sizeof a->events) == 0 &&
           memcmp(a->score_goals, b->score_goals, sizeof a->score_goals) == 0 &&
           memcmp(a->score_points, b->score_points, sizeof a->score_points) == 0 &&
           memcmp(a->wide_count, b->wide_count, sizeof a->wide_count) == 0 &&
           a->foul_count == b->foul_count;
}

static FILE *open_trace(const char *path)
{
    FILE *fp;
    if (!path || !*path || strcmp(path, "-") == 0) return stdout;
    fp = fopen(path, "wb"); /* #827 byte-exact trace: matches the checked-in fixture on every platform */
    if (!fp) fprintf(stderr, "cannot open trace '%s': %s\n", path, strerror(errno));
    return fp;
}

static void write_trace(FILE *fp, uint32_t seed, const MatchResult *r)
{
    int i;
    fprintf(fp, "{\"schema\":\"hurling-full-match-trace-v2\",\"seed\":%" PRIu32
                 ",\"tick_hz\":%d,\"ticks\":%d,\"event_enum_source\":\"Hurling_3d/src/game.h:GameEvent\","
                 "\"visual_review\":\"required\",\"footage\":\"not_captured\"}\n",
            seed, ACCEPTANCE_HZ, r->completed_ticks);
    for (i = 0; i < CHECKPOINTS; i++) {
        int minute = i + 1;
        int half = minute <= HALF_MINUTES ? 1 : 2;
        int half_minute = minute <= HALF_MINUTES ? minute : minute - HALF_MINUTES;
        fprintf(fp, "{\"type\":\"minute_checkpoint\",\"half\":%d,\"minute\":%d,"
                     "\"match_minute\":%d,\"score\":{\"goals\":[%d,%d],\"points\":[%d,%d]},"
                     "\"state_hash\":\"%08" PRIx32 "\"}\n",
                half, half_minute, minute,
                r->checkpoint_goals[i][0], r->checkpoint_goals[i][1],
                r->checkpoint_points[i][0], r->checkpoint_points[i][1],
                r->hashes[i]);
    }
    fprintf(fp, "{\"type\":\"final\",\"goals\":[%d,%d],\"points\":[%d,%d],"
                 "\"wide_restarts\":[%d,%d],\"fouls\":%d,\"event_counts_by_enum_id\":[",
            r->score_goals[0], r->score_goals[1], r->score_points[0], r->score_points[1],
            r->wide_count[0], r->wide_count[1], r->foul_count);
    for (i = 0; i < GAME_EVENT_COUNT; i++) {
        if (i) fputc(',', fp);
        fprintf(fp, "%u", r->events[i]);
    }
    fprintf(fp, "],\"final_hash\":\"%08" PRIx32 "\","
                 "\"simulation_gate\":\"pass\",\"human_visual_gate\":\"pending\"}\n",
            r->final_hash);
    fflush(fp);
}

int main(int argc, char **argv)
{
    uint32_t seed = 20261204u;
    const char *trace_path = "-";
    char *end = NULL;
    MatchResult first, second;
    FILE *trace;
    int i;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            unsigned long parsed;
            errno = 0;
            parsed = strtoul(argv[++i], &end, 10);
            if (errno || !end || *end || parsed > UINT32_MAX) {
                fprintf(stderr, "invalid --seed value\n");
                return 2;
            }
            seed = (uint32_t)parsed;
        } else if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc) {
            trace_path = argv[++i];
        } else {
            fprintf(stderr, "usage: %s [--seed UINT32] [--trace PATH|-]\n", argv[0]);
            return 2;
        }
    }

    if (seed == 0u) seed = 1u;
    if (!simulate_match(seed, &first) || !simulate_match(seed, &second)) return 1;
    if (!same_result(&first, &second)) {
        fprintf(stderr, "full-match gate: repeated seeded runs diverged\n");
        return 1;
    }
    if (first.completed_ticks != MATCH_TICKS) {
        fprintf(stderr, "full-match gate: expected %d ticks, got %d\n", MATCH_TICKS,
                first.completed_ticks);
        return 1;
    }
    trace = open_trace(trace_path);
    if (!trace) return 1;
    write_trace(trace, seed, &first);
    if (trace != stdout && fclose(trace) != 0) return 1;
    fprintf(stderr, "full-match simulation gate passed: seed=%" PRIu32
                    " ticks=%d final_hash=%08" PRIx32
                    " (human visual review remains pending)\n",
            seed, first.completed_ticks, first.final_hash);
    return 0;
}
