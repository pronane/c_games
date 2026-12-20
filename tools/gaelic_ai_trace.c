/* #989: cross-runner trace of the exact ai_match_ab setup; observational only.
 * Hash covers the fields in game_state_hash, not the complete simulation.
 * Run from Gaelic_Football_3d so the same model path is used as ai_match_ab.
 */
#include "game.h"
#include "ai_adapter.h"
#include "gaa_kernel.h"
#include "gaa_netplay.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>

/* First differing player groups observed in run 50319337516. These fixed
 * snapshots are follow-up evidence, not an adaptive earliest-difference gate. */
typedef struct { int mode; unsigned seed; int tick, team, player; } Snapshot;
static const Snapshot snapshots[] = {
    {0, 11741u, 979, 1, 10},
    {1, 3822u, 2431, 1, 13}, {1, 19660u, 807, 0, 2}, {1, 27579u, 2596, 0, 7},
    {2, 3822u, 3248, 0, 0},
    {2, 27579u, 1525, 0, 4}, {2, 27579u, 1525, 0, 9},
    {2, 27579u, 1526, 0, 4}, {2, 27579u, 1526, 0, 9}
};

#ifdef GA_AI_CHASER_PROBE
static FILE *chaser_log, *history_log, *clearance_log, *state_log;
static int probe_mode, probe_tick;
static unsigned probe_seed;

void ga_ai_chaser_observe(const GameState *game, int team, int player,
                          float target_x, float target_z, float distance,
                          int previous, float previous_distance)
{
    if (!chaser_log || probe_mode != AI_ML_MODE_HYBRID || probe_seed != 27579u ||
        probe_tick != 1526 || team != 0) return;
    const GamePlayer *p = &game->players[team][player];
    fprintf(chaser_log, "%d,%a,%a,%a,%a,%a,%d,%a,%d\n", player,
            (double)p->x, (double)p->z, (double)target_x, (double)target_z,
            (double)distance, previous, (double)previous_distance, distance < previous_distance);
}

void ga_ai_clearance_observe(const GameState *game, int team, int player,
                             float cx, float cz, float px, float pz,
                             float radius, int pushed, float nx, float nz)
{
    float dx, dz, distance, angle, cosine, sine, radial, raw_x, raw_z;
    float unit_x, unit_z, vector_raw_x, vector_raw_z, replay_x, replay_z;
    int replay_pushed, replay_matches_actual;
    if (!clearance_log || probe_mode != AI_ML_MODE_HYBRID || probe_seed != 27579u ||
        !((probe_tick == 900 && team == 0 && player == 2) ||
          (probe_tick == 1483 && team == 0 && player == 9))) return;
    /* Record the libm intermediates as a diagnostic reference. Production may
     * use portable math instead, so these values are not a replay oracle. */
    dx = px - cx;
    dz = pz - cz;
    distance = sqrtf(dx * dx + dz * dz);
    angle = distance > 0.01f ? atan2f(dz, dx) : 0.0f;
    cosine = cosf(angle);
    sine = sinf(angle);
    radial = radius + 1.0f;
    raw_x = cx + cosine * radial;
    raw_z = cz + sine * radial;
    /* Candidate only: normalize the already-recorded displacement vector
     * instead of routing it through atan2f/cosf/sinf. Keep production untouched. */
    if (distance > 0.01f) {
        unit_x = dx / distance;
        unit_z = dz / distance;
    } else {
        unit_x = 1.0f;
        unit_z = 0.0f;
    }
    vector_raw_x = cx + unit_x * radial;
    vector_raw_z = cz + unit_z * radial;
    /* clear_radius uses gaa_profile_gaelic through sport_profile(). Call the
     * production kernel itself: duplicating its transcendental implementation
     * here would silently stale when that kernel changes. */
    replay_x = px;
    replay_z = pz;
    replay_pushed = gaa_clearance_push(gaa_profile_gaelic(), cx, cz, px, pz,
                                       radius, &replay_x, &replay_z);
    replay_matches_actual = replay_pushed == pushed && replay_x == nx && replay_z == nz;
    fprintf(clearance_log,
            "%d,%d,%d,%d,%d,%d,%a,%a,%a,%a,%a,%d,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%a,%d\n",
            probe_tick, game->restart_type, (int)game->event, game->restart_pending,
            team, player, (double)cx, (double)cz, (double)px, (double)pz,
            (double)radius, pushed, (double)dx, (double)dz, (double)distance,
            (double)angle, (double)cosine, (double)sine, (double)raw_x, (double)raw_z,
            (double)unit_x, (double)unit_z, (double)vector_raw_x, (double)vector_raw_z,
            (double)nx, (double)nz, replay_matches_actual);
}

static void state_int(FILE *out, int tick, const char *field, int value)
{
    fprintf(out, "%d,%s,i,%d\n", tick, field, value);
}

static void state_uint(FILE *out, int tick, const char *field, unsigned value)
{
    fprintf(out, "%d,%s,u,%u\n", tick, field, value);
}

static void state_float(FILE *out, int tick, const char *field, float value)
{
    fprintf(out, "%d,%s,f,%a\n", tick, field, (double)value);
}

static void state_string(FILE *out, int tick, const char *field, const char *value)
{
    fprintf(out, "%d,%s,s,\"", tick, field);
    if (value) {
        for (const char *p = value; *p; ++p) {
            if (*p == '\"') fputc('\"', out);
            fputc(*p, out);
        }
    } else {
        fputs("<null>", out);
    }
    fputs("\"\n", out);
}

static void write_semantic_state(FILE *out, int tick, const GameState *s)
{
    char field[64];
    int team, player, index;
#define STATE_I(name) state_int(out, tick, #name, (int)s->name)
#define STATE_F(name) state_float(out, tick, #name, s->name)
    STATE_I(selected_player); STATE_I(home_team); STATE_I(away_team);
    STATE_I(ball_team); STATE_I(ball_player);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_goals[%d]", team); state_int(out, tick, field, s->team_goals[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_points[%d]", team); state_int(out, tick, field, s->team_points[team]);
    }
    STATE_F(player_x); STATE_F(player_z); STATE_F(facing_x); STATE_F(facing_z);
    STATE_F(step_time); STATE_F(event_time); STATE_F(pickup_delay);
    STATE_F(cpu_possession_time); STATE_F(cpu_tackle_time); STATE_F(pickup_time);
    STATE_I(steps_carried); STATE_I(has_ball); STATE_I(last_was_bounce);
    STATE_I(last_touch_team); STATE_I(restart_pending); STATE_I(kickout_in_progress);
    STATE_I(kickout_team); STATE_I(pickup_team); STATE_I(pickup_player);
    STATE_I(last_release_team); STATE_I(last_release_player); STATE_I(points);
    STATE_I(goals); STATE_I(fouls); STATE_I(event);
    STATE_F(ball.x); STATE_F(ball.z); STATE_F(ball.height);
    STATE_F(ball.velocity_x); STATE_F(ball.velocity_z); STATE_F(ball.velocity_y);
    STATE_F(ball.curve); STATE_I(ball.in_flight); STATE_F(ball.tumble);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_two_pointers[%d]", team); state_int(out, tick, field, s->team_two_pointers[team]);
    }
    STATE_I(restart_type); STATE_F(restart_time); STATE_I(kick_clean);
    STATE_F(kick_origin_x); STATE_F(kick_origin_z); STATE_I(kick_no_two);
    STATE_I(prev_ball_team); STATE_I(prev_ball_player); STATE_F(protect_time);
    STATE_I(penalty_active); STATE_I(keeper_guess); STATE_I(half); STATE_I(event_team);
    state_uint(out, tick, "rng", s->rng);
    STATE_F(three_v_three_time); STATE_I(enforce_three_v_three);
    STATE_F(referee.x); STATE_F(referee.z); STATE_F(referee.facing_x);
    STATE_F(referee.facing_z); STATE_F(referee.movement); STATE_I(referee.signal);
    STATE_F(referee.signal_time); STATE_F(referee.signal_dir);
    STATE_I(card_type); STATE_I(card_team); STATE_I(card_player); STATE_I(card_second_yellow);
    STATE_F(card_time); STATE_F(sin_bin_seconds); STATE_F(dissent_chance);
    STATE_I(last_foul_type); STATE_I(from_kickout); STATE_I(mark_play_on);
    for (team = 0; team < 2; ++team) for (index = 0; index < 4; ++index) {
        snprintf(field, sizeof field, "cards_given[%d][%d]", team, index);
        state_int(out, tick, field, s->cards_given[team][index]);
    }
    STATE_I(ai_support); STATE_I(assist_target); STATE_F(mark_clock);
    STATE_I(kickout_plan); STATE_I(press_height); STATE_I(contest_grade);
    STATE_F(contest_time); STATE_I(solo_rhythm); STATE_I(cpu_tackle_plan);
    for (team = 0; team < 2; ++team) {
#define TUNE_F(member) do { snprintf(field, sizeof field, "cpu_tuning[%d].%s", team, #member); state_float(out, tick, field, s->cpu_tuning[team].member); } while (0)
        TUNE_F(reaction); TUNE_F(tackle_commit); TUNE_F(error); TUNE_F(pressing); TUNE_F(stamina_drain);
#undef TUNE_F
    }
    STATE_I(assist_profile); STATE_I(square_ball_team); STATE_I(square_ball_set_play);
    STATE_I(use_shared_contracts);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_selected[%d]", team); state_int(out, tick, field, s->team_selected[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "human_team[%d]", team); state_int(out, tick, field, s->human_team[team]);
    }
    STATE_I(pass_assist_mode); STATE_I(use_role_profiles); STATE_I(two_v_two_throw_in);
    STATE_I(keeper_sweeper); STATE_I(shoulder_barge); STATE_I(contest_physics);
    for (index = 0; index < 3; ++index) {
#define CONTEST_F(member) do { snprintf(field, sizeof field, "contest_params[%d].%s", index, #member); state_float(out, tick, field, s->contest_params[index].member); } while (0)
        CONTEST_F(restitution); CONTEST_F(friction); CONTEST_F(brace_mass_gain);
        CONTEST_F(min_closing_speed); CONTEST_F(max_impulse); CONTEST_F(stumble_speed_ref);
        CONTEST_F(default_mass_kg);
#undef CONTEST_F
    }
    STATE_I(advantage_enabled); STATE_I(advantage_team); STATE_F(advantage_time);
    STATE_F(advantage_x); STATE_F(advantage_z); STATE_I(advantage_foul);
    STATE_I(penalty_keeper_rush);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "subs_used[%d]", team); state_int(out, tick, field, s->subs_used[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "blood_subs_used[%d]", team); state_int(out, tick, field, s->blood_subs_used[team]);
    }
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "blood_sub_active[%d][%d]", team, player);
        state_int(out, tick, field, s->blood_sub_active[team][player]);
    }
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "sub_generation[%d][%d]", team, player);
        state_int(out, tick, field, s->sub_generation[team][player]);
    }
    STATE_I(auto_subs_enabled); STATE_I(throw_in_enforce); STATE_I(throw_in_active);
    STATE_I(extra_time_enabled); STATE_I(shootout_active); STATE_I(shootout_round); STATE_I(shootout_turn);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "shootout_score[%d]", team); state_int(out, tick, field, s->shootout_score[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "shootout_kicks[%d]", team); state_int(out, tick, field, s->shootout_kicks[team]);
    }
    STATE_I(shootout_winner); STATE_I(tactical_ai);
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "tactical_shape[%d]", team); state_int(out, tick, field, s->tactical_shape[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_possession_time[%d]", team); state_float(out, tick, field, s->team_possession_time[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_tackle_time[%d]", team); state_float(out, tick, field, s->team_tackle_time[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "team_tackle_plan[%d]", team); state_int(out, tick, field, s->team_tackle_plan[team]);
    }
    for (team = 0; team < 2; ++team) {
        snprintf(field, sizeof field, "cpu_wides[%d]", team); state_int(out, tick, field, s->cpu_wides[team]);
    }
    STATE_I(wind_enabled); STATE_F(wind_x); STATE_F(wind_z);
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "player_goals[%d][%d]", team, player);
        state_int(out, tick, field, s->player_goals[team][player]);
    }
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "player_points[%d][%d]", team, player);
        state_int(out, tick, field, s->player_points[team][player]);
    }
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "player_two_pointers[%d][%d]", team, player);
        state_int(out, tick, field, s->player_two_pointers[team][player]);
    }
    state_int(out, tick, "on_release_present", s->on_release != NULL);
    state_int(out, tick, "user_present", s->user != NULL);
    STATE_I(sim_paused); STATE_I(sim_dropped_steps); STATE_I(sim_last_dropped_steps);
    STATE_F(sim_dropped_seconds);
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "players[%d][%d].ai_reason", team, player);
        state_string(out, tick, field, s->players[team][player].ai_reason);
    }
    for (team = 0; team < 2; ++team) for (player = 0; player < GAME_TEAM_SIZE; ++player) {
        snprintf(field, sizeof field, "ai_handled[%d][%d]", team, player);
        state_int(out, tick, field, game_ai_handled(s, team, player));
    }
    for (index = 0; index < GAME_ACT_COUNT; ++index) {
        snprintf(field, sizeof field, "action_contact[%d]", index);
        state_float(out, tick, field, game_action_contact(index));
    }
    for (index = 0; index < GAME_ACT_COUNT; ++index) {
        snprintf(field, sizeof field, "action_duration[%d]", index);
        state_float(out, tick, field, game_action_duration(index));
    }
#undef STATE_I
#undef STATE_F
}
#endif

int main(int argc, char **argv)
{
    static const char *const names[] = {"rule", "learned", "hybrid"};
    AiMlModel model;
    FILE *details = NULL;
#ifdef GA_AI_CHASER_PROBE
    if (argc != 6) { fputs("usage: gaelic_ai_trace snapshots.csv chasers.csv history.csv clearance.csv state.csv\n", stderr); return 2; }
    chaser_log = fopen(argv[2], "w");
    history_log = fopen(argv[3], "w");
    clearance_log = fopen(argv[4], "w");
    state_log = fopen(argv[5], "w");
    if (!chaser_log || !history_log || !clearance_log || !state_log) { perror("diagnostic file"); return 1; }
    fputs("player,x,z,target_x,target_z,distance2,previous_player,previous_distance2,selected\n", chaser_log);
    fputs("tick,team,player,x,z,facing_x,facing_z,movement,jump_time,action,action_time,action_released,release_dx,release_dz,release_speed,release_lift,release_curve,release_event,tackle_cooldown,yellow,black,off,sin_bin,fouls_committed,stamina,stumble_time,shielding,give_and_go_time,ai_intent,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event,target_x,target_z\n", history_log);
    fputs("tick,restart_type,event,restart_pending,team,player,cx,cz,px,pz,radius,pushed,dx,dz,distance,angle,cos_angle,sin_angle,raw_x,raw_z,unit_x,unit_z,vector_raw_x,vector_raw_z,out_x,out_z,replay_matches_actual\n", clearance_log);
    fputs("tick,field,kind,value\n", state_log);
#else
    if (argc > 2) { fputs("usage: gaelic_ai_trace [snapshots.csv]\n", stderr); return 2; }
#endif
    if (argc >= 2) {
        details = fopen(argv[1], "w");
        if (!details) { perror("snapshot file"); return 1; }
        fputs("mode,seed,tick,team,player,hash,x,z,facing_x,facing_z,stamina,action,action_time,off,movement,stumble_time,ai_intent,carrier_x,carrier_z,carrier_dist2\n", details);
    }
    if (!ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model)) {
        fputs("model load failed\n", stderr);
        return 1;
    }
    puts("mode,seed,tick,hash,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event,players");
    for (int m = 0; m < 3; ++m) {
        for (int match = 0; match < 4; ++match) {
            GameState game;
            unsigned seed = 3822u + (unsigned)match * 7919u;
            game_init(&game);
            game.rng = seed;
            game.team_selected[0] = 9;
            game.team_selected[1] = 10;
            game.selected_player = 9;
            game.tactical_ai = 1;
            ga_ai_matcher(m == AI_ML_MODE_RULE ? NULL : &model, (AiMlMode)m);
            for (int tick = 1; tick <= 3600; ++tick) {
#ifdef GA_AI_CHASER_PROBE
                probe_mode = m;
                probe_seed = seed;
                probe_tick = tick;
#endif
                game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
#ifdef GA_AI_CHASER_PROBE
                if (history_log && m == AI_ML_MODE_HYBRID && seed == 27579u && tick <= 1526) {
                    float tx = game.ball.x, tz = game.ball.z;
                    if (game.ball_team >= 0 && game.ball_team < 2 &&
                        game.ball_player >= 0 && game.ball_player < GAME_TEAM_SIZE) {
                        const GamePlayer *carrier = &game.players[game.ball_team][game.ball_player];
                        tx = carrier->x;
                        tz = carrier->z;
                    }
                    for (int team = 0; team < 2; ++team) {
                        for (int player = 0; player < GAME_TEAM_SIZE; ++player) {
                            const GamePlayer *p = &game.players[team][player];
                            fprintf(history_log,
                                    "%d,%d,%d,%a,%a,%a,%a,%a,%a,%d,%a,%d,%a,%a,%a,%a,%a,%d,%a,%d,%d,%d,%a,%d,%a,%a,%d,%a,%d,%d,%d,%a,%a,%a,%" PRIu32 ",%d,%a,%a\n",
                                    tick, team, player, (double)p->x, (double)p->z,
                                    (double)p->facing_x, (double)p->facing_z,
                                    (double)p->movement, (double)p->jump_time, (int)p->action,
                                    (double)p->action_time, p->action_released,
                                    (double)p->release_dx, (double)p->release_dz,
                                    (double)p->release_speed, (double)p->release_lift,
                                    (double)p->release_curve, p->release_event,
                                    (double)p->tackle_cooldown, p->yellow, p->black, p->off,
                                    (double)p->sin_bin, p->fouls_committed, (double)p->stamina,
                                    (double)p->stumble_time, p->shielding,
                                    (double)p->give_and_go_time, p->ai_intent,
                                    game.ball_team, game.ball_player, (double)game.ball.x,
                                    (double)game.ball.z, (double)game.ball.height,
                                    (uint32_t)game.rng, (int)game.event, (double)tx, (double)tz);
                        }
                    }
                    write_semantic_state(state_log, tick, &game);
                }
#endif
                if (details) {
                    for (size_t s = 0; s < sizeof snapshots / sizeof snapshots[0]; ++s) {
                        const Snapshot *target = &snapshots[s];
                        if (target->mode == m && target->seed == seed && target->tick == tick) {
                            const GamePlayer *p = &game.players[target->team][target->player];
                            float cx = game.ball.x, cz = game.ball.z;
                            if (game.ball_team >= 0 && game.ball_team < 2 &&
                                game.ball_player >= 0 && game.ball_player < GAME_TEAM_SIZE) {
                                const GamePlayer *carrier = &game.players[game.ball_team][game.ball_player];
                                cx = carrier->x;
                                cz = carrier->z;
                            }
                            float dx = p->x - cx, dz = p->z - cz;
                            fprintf(details, "%s,%u,%d,%d,%d,%08" PRIx32 ",%a,%a,%a,%a,%a,%d,%a,%d,%a,%a,%d,%a,%a,%a\n",
                                    names[m], seed, tick, target->team, target->player, game_state_hash(&game),
                                    (double)p->x, (double)p->z, (double)p->facing_x, (double)p->facing_z,
                                    (double)p->stamina, (int)p->action, (double)p->action_time, p->off,
                                    (double)p->movement, (double)p->stumble_time, p->ai_intent,
                                    (double)cx, (double)cz, (double)(dx * dx + dz * dz));
                        }
                    }
                }
                printf("%s,%u,%d,%08" PRIx32 ",%d,%d,%a,%a,%a,%" PRIu32 ",%d,",
                       names[m], seed, tick, game_state_hash(&game), game.ball_team,
                       game.ball_player, (double)game.ball.x, (double)game.ball.z,
                       (double)game.ball.height, (uint32_t)game.rng, (int)game.event);
                /* Same quantised fields as game_state_hash, grouped per player.
                 * These fingerprints are diagnostic and may collide too. */
                for (int team = 0; team < 2; ++team) {
                    for (int player = 0; player < GAME_TEAM_SIZE; ++player) {
                        const GamePlayer *p = &game.players[team][player];
                        uint32_t h = 2166136261u;
                        h = gaa_fnv_f32(h, p->x);
                        h = gaa_fnv_f32(h, p->z);
                        h = gaa_fnv_f32(h, p->facing_x);
                        h = gaa_fnv_f32(h, p->facing_z);
                        h = gaa_fnv_f32(h, p->stamina);
                        h = gaa_fnv_i32(h, p->action);
                        h = gaa_fnv_f32(h, p->action_time);
                        h = gaa_fnv_i32(h, p->off);
                        printf("%08" PRIx32, h);
                    }
                }
                putchar('\n');
            }
        }
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
    if (details && fclose(details) != 0) return 1;
#ifdef GA_AI_CHASER_PROBE
    {
        int failed = 0;
        if (fclose(chaser_log) != 0) failed = 1;
        if (fclose(history_log) != 0) failed = 1;
        if (fclose(clearance_log) != 0) failed = 1;
        if (fclose(state_log) != 0) failed = 1;
        if (failed) return 1;
    }
#endif
    return ferror(stdout) ? 1 : 0;
}
