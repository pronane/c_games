#include "game.h"
#include "gaa_common.h"
#include "gaa_kernel.h"
#include "gaa_netplay.h"
#include "gaelic_keeper.h"
#include "sports_sim_adapter.h"
#include "ball_physics.h"
#include "ai_adapter.h"

#include "../../shared/sports_core/portable_math.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#ifdef GA_AI_CHASER_PROBE
/* Diagnostic callback is absent from normal builds and must not mutate state. */
void ga_ai_chaser_observe(const GameState *, int, int, float, float, float, int, float);
void ga_ai_clearance_observe(const GameState *, int, int, float, float, float, float,
                             float, int, float, float);
#endif

/* #781: the ball model is shared (shared/sports_core/ball_physics.c). Gaelic
 * ships with the parameter set that reproduces its previous flight exactly; the
 * data file can override it without a rebuild, and a rejected file leaves the
 * defaults in place rather than half-applying. */
static SportsBallParams gameBallParams;
static int gameBallParamsReady;
static unsigned game_ball_params_generation;
/* Planner-owned, not observation state: reset for each game and CPU planner tick.
 * ai_composite identifies marks made by the shared adapter. Its formation
 * waypoint remains in the original planner order but belongs to the same
 * explicit composite decision rather than becoming a second owner. */
static int ai_handled[2][GAME_TEAM_SIZE];
static int ai_composite[2][GAME_TEAM_SIZE];

const SportsBallParams *game_ball_params(void)
{
    if (!gameBallParamsReady) {
        gameBallParams = sports_ball_params_gaelic();
        gameBallParamsReady = 1;
    }
    return &gameBallParams;
}

int game_set_ball_params_from_text(const char *text)
{
    SportsBallParams next = *game_ball_params();
    int applied = sports_ball_params_parse(&next, text);
    if (applied < 0) return -1;
    gameBallParams = next;
    gameBallParamsReady = 1;
    game_ball_params_generation++;      /* the AI's cached shots are stale now */
    return applied;
}

int game_set_contest_params_from_text(GameState *game, const char *text)
{
    SportsContestParams next[3];
    int applied;
    if (!game || !text) return -1;
    for (int kind = 0; kind < 3; kind++)
        next[kind] = game->contest_params[kind];
    applied = sports_contest_params_parse(next, text);
    if (applied < 0) return -1;
    for (int kind = 0; kind < 3; kind++)
        game->contest_params[kind] = next[kind];
    return applied;
}

#define PLAYER_SPEED 7.0f      /* run with/without ball (m/s) */
#define SPRINT_SPEED 9.0f      /* v3: inter-county sprint ~9 m/s */
#define AI_SPEED 8.2f
#define AI_JOG_SPEED 5.8f
#define RUN_ACCEL 7.0f          /* m/s^2: standing to a sprint in a little over a second */
#define RUN_BRAKE 10.0f         /* m/s^2: braking, and bending a run */
#define RESTART_RUN_SPEED 7.5f  /* m/s: getting to a free without hanging about */
#define RUN_ARRIVE_BRAKE 5.0f   /* m/s^2: easing into a position */
#define CPU_CARRY_SPEED 7.6f
#define MEET_HURRY 1.1f         /* and he leaves himself this much in hand to be under a dropping ball */
#define HANDPASS_SPEED 10.0f    /* m/s off the fist, plus a little with distance */
#define CUT_OFF_TIME 0.5f
#define CARRY_MIN_TIME 1.05f    /* get the ball in, look up, then choose */
#define TACTICAL_TACKLE_COMMIT 0.20f
#define KICK_EARLY_SCORE 12.0f
#define AI_CHASE_FAR 7.25f          /* closing on a human carrier, still not a sprint past him */
#define AI_CHASE_NEAR 6.35f         /* inside 8 m: hold, do not outrun the man on the ball */
#define STRIDE_CATCH_RADIUS 0.95f
#define STRIDE_CATCH_LOW 0.55f
#define STRIDE_CATCH_HIGH 2.05f
#define BOUNCE_CLEAR 0.27f          /* metres: it is up off the grass, not just rolling along it (owner, 28 Dec: any bouncing ball is his to take in his hands) */
#define STRIDE_CATCH_BOUNCE 0.27f   /* a ball coming up off the grass is his to take in his hands, no boot needed */
#define HIGH_FIELD_RADIUS 2.1f
#define HIGH_FIELD_REACH 4.2f
#define KICKER_PICKUP_GUARD 3.5f
#define CPU_TACKLE_RANGE 2.05f
#define CPU_TACKLE_COMMIT_TIME 0.70f
#define JOCKEY_SPEED 5.4f
#define STAMINA_DRAIN 0.048f        /* full bar lasts about 20 s of sprinting */
#define PICKUP_ANIMATION_TIME 0.45f
#define PICKUP_TOE 0.17f            /* s: bent over it with his toe under it; until then it is on the grass where it lay */
#define PICKUP_STAND 0.34f          /* metres he stands off it to do that */
#define PICKUP_RUN 5.5f
#define CHIP_PACE 4.0f             /* m/s: going this fast on to it he digs his toe under it and chips it up, and keeps running */
#define CHIP_STAND 0.44f           /* metres in front of him it is when his toe gets to it */
#define CHIP_KEEPS 0.94f           /* share of his pace he keeps */
#define FOOT_PICKUP_RADIUS 1.6f

static const GaaSportProfile *sport_profile(void)
{
    return gaa_profile_gaelic();
}

static float clampf(float value, float low, float high)
{
    return gaa_clampf(value, low, high);
}

static float distance_squared(float x1, float z1, float x2, float z2)
{
    return gaa_distance_squared(x1, z1, x2, z2);
}

static float segment_closest_fraction(float x1, float z1, float x2, float z2,
                                      float px, float pz)
{
    return gaa_segment_closest_fraction(x1, z1, x2, z2, px, pz);
}

static void ball_landing_position(const GameState *game,
                                 float *landing_x, float *landing_z)
{
    gaa_ball_landing(sport_profile(), game->ball.x, game->ball.z, game->ball.height,
                     game->ball.velocity_x, game->ball.velocity_z, game->ball.velocity_y,
                     landing_x, landing_z);
}

static float nearest_defender_distance(const GameState *game, int team,
                                       float x, float z);

static void set_event(GameState *game, GameEvent event)
{
    GameOfficial *ref = &game->referee;
    game->event = event;
    game->event_time = 2.0f;
    switch (event) {
    case GAME_EVENT_FREE: case GAME_EVENT_FOUL_TACKLE: case GAME_EVENT_FOUR_STEPS:
    case GAME_EVENT_ILLEGAL_BOUNCE: case GAME_EVENT_KICKOUT_SHORT:
    case GAME_EVENT_KICKOUT_TOUCHED: case GAME_EVENT_THREE_V_THREE:
    case GAME_EVENT_PENALTY: case GAME_EVENT_TACKLE_BEHIND:
    case GAME_EVENT_TACKLE_SHOULDER: case GAME_EVENT_SQUARE_BALL:
    case GAME_EVENT_HAND_GOAL: case GAME_EVENT_MARK_EXPIRED: case GAME_EVENT_GROUND_HAND:
    case GAME_EVENT_PUSHED: case GAME_EVENT_OVERHELD:
    case GAME_EVENT_THROW_IN_FOUL: case GAME_EVENT_ADVANTAGE_CALLBACK:
        ref->signal = GAME_SIGNAL_FREE; break;
    case GAME_EVENT_ADVANTAGE:
        ref->signal = GAME_SIGNAL_FREE;
        ref->signal_time = 1.2f;
        ref->signal_dir = game->event_team == 0 ? 1.0f : -1.0f;
        return;
    case GAME_EVENT_POINT: ref->signal = GAME_SIGNAL_POINT; break;
    case GAME_EVENT_TWO_POINT: ref->signal = GAME_SIGNAL_TWO_POINT; break;
    case GAME_EVENT_GOAL: ref->signal = GAME_SIGNAL_GOAL; break;
    case GAME_EVENT_WIDE: ref->signal = GAME_SIGNAL_WIDE; break;
    case GAME_EVENT_THROW_IN: case GAME_EVENT_EXTRA_TIME: case GAME_EVENT_SHOOTOUT:
        ref->signal = GAME_SIGNAL_THROW; break;
    case GAME_EVENT_BACK_PASS: case GAME_EVENT_DISSENT: case GAME_EVENT_TOO_CLOSE:
        ref->signal = GAME_SIGNAL_FREE; break;
    case GAME_EVENT_YELLOW_CARD: case GAME_EVENT_BLACK_CARD: case GAME_EVENT_RED_CARD:
    case GAME_EVENT_SECOND_YELLOW: case GAME_EVENT_BLACK_PENALTY:
        game->event_time = 3.0f;
        ref->signal = GAME_SIGNAL_CARD;
        ref->signal_time = game->card_time > 0.0f ? game->card_time : 2.5f;
        ref->signal_dir = game->event_team == 0 ? 1.0f : -1.0f;
        return;
    case GAME_EVENT_ADVANCED_MARK: case GAME_EVENT_KICKOUT_MARK:
        ref->signal = GAME_SIGNAL_MARK; break;
    default: return;
    }
    ref->signal_time = event == GAME_EVENT_THROW_IN ? 0.8f : 1.6f;
    ref->signal_dir = game->event_team == 0 ? 1.0f : -1.0f;
}

void game_select_player(GameState *game, int player_index);

static void sync_selected_player(GameState *game)
{
    GamePlayer *player;
    game->team_selected[0] = game->selected_player;
    if (game->selected_player < 0 || game->selected_player >= GAME_TEAM_SIZE) {
        game->has_ball = 0;
        return;
    }
    player = &game->players[0][game->selected_player];
    game->player_x = player->x;
    game->player_z = player->z;
    game->facing_x = player->facing_x;
    game->facing_z = player->facing_z;
    game->has_ball = game->ball_team == 0 &&
                     game->ball_player == game->selected_player;
}

GaelicRoleProfile game_role_profile(int player_index)
{
    if (player_index == 0) return (GaelicRoleProfile){ 0.94f, 1.10f, 0.15f, 0.92f };
    if (player_index <= 3) return (GaelicRoleProfile){ 0.97f, 1.00f, 0.06f, 1.12f };
    if (player_index <= 6) return (GaelicRoleProfile){ 1.02f, 1.02f, 0.06f, 1.06f };
    if (player_index <= 8) return (GaelicRoleProfile){ 1.04f, 1.05f, 0.14f, 1.04f };
    if (player_index <= 11) return (GaelicRoleProfile){ 1.03f, 1.03f, 0.08f, 0.96f };
    return (GaelicRoleProfile){ 1.01f, 1.06f, 0.10f, 0.94f };
}

GaelicCountyProfile game_county_profile(int county_index)
{
    static const GaelicCountyProfile kCounties[GAME_TEAM_COUNT] = {
        { 1.01f, 1.00f, 0.96f },  /* North Coast: balanced pace & deep engine */
        { 0.99f, 1.03f, 0.98f },  /* River County: heavy kickers & long range */
        { 1.03f, 0.98f, 1.03f },  /* Red Valley: fast running counter-attackers */
        { 0.98f, 1.01f, 0.94f },  /* Highland: durable high-stamina grinders */
    };
    if (county_index < 0 || county_index >= GAME_TEAM_COUNT)
        return (GaelicCountyProfile){ 1.0f, 1.0f, 1.0f };
    return kCounties[county_index];
}

static float role_speed_scale(const GameState *game, int team, int player_index)
{
    int county = team == 0 ? game->home_team : game->away_team;
    if (!game->use_role_profiles) return 1.0f;
    return game_role_profile(player_index).speed_scale *
           game_county_profile(county).speed_scale;
}

static float role_kick_scale(const GameState *game, int team, int player_index)
{
    int county = team == 0 ? game->home_team : game->away_team;
    if (!game->use_role_profiles) return 1.0f;
    return game_role_profile(player_index).kick_power_scale *
           game_county_profile(county).kick_power_scale;
}

static void reset_positions(GameState *game)
{
    int team;
    int player;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            float fx, fz;
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            gaa_team_formation(team, player, &fx, &fz);
            member->x = fx;
            member->z = fz;
            member->facing_x = team == 0 ? 1.0f : -1.0f;
            member->facing_z = 0.0f;
            member->movement = 0.0f;
            member->jump_time = 0.0f;
            member->action = GAME_ACT_NONE;
            member->action_time = 0.0f;
            member->action_released = 1;
            member->tackle_cooldown = 0.0f;
            member->tackle_style = GAME_TACKLE_HAND;
            member->tackle_due = 0;
            member->stop_time = member->sold_time = member->push_time = member->punch_time = member->bowled_time = 0.0f;
            member->push_with = member->up_for = member->punch_down = member->comes_down = 0;
            member->shoulder_with = member->shoulder_due = 0;
            member->shoulder_time = member->shoulder_press = 0.0f;
            member->shoulder_end = 0;
            member->shove_x = member->shove_z = 0.0f;
            member->held_time = 0.0f;
            member->stamina = 1.0f;
            member->stumble_time = 0.0f;
            member->shielding = 0;
            member->give_and_go_time = 0.0f;
            member->dart_x = member->dart_z = member->dart_time = 0.0f;
            tactical_observation_reset(&member->tactical_observation, game->tactical_tick,
                                       member->x, member->z);
            tactical_observation_set_enabled(&member->tactical_observation,
                                             game->tactical_observations_enabled);
        }
    }
}

static void reset_ball(GameState *game, int team, int player)
{
    game->ball_team = team;
    game->ball_player = player;
    game->ball.x = GAME_PITCH_LENGTH * 0.5f;
    game->ball.z = GAME_PITCH_WIDTH * 0.5f;
    game->ball.height = 0.25f;
    game->ball.velocity_x = 0.0f;
    game->ball.velocity_z = 0.0f;
    game->ball.velocity_y = 0.0f;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 0;
    game->ball.tumble = 0.0f;
    game->pickup_delay = 0.0f;
    game->cpu_possession_time = 0.0f;
    game->cpu_tackle_time = 0.0f;
    game->pickup_time = 0.0f;
    game->restart_pending = 0;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->pickup_team = -1;
    game->pickup_player = -1;
    game->last_release_team = -1;
    game->last_release_player = -1;
    game->restart_type = GAME_RESTART_NONE;
    game->restart_time = 0.0f;
    game->restart_walk_team = game->restart_walk_player = -1;
    game->restart_wait = 0.0f;
    game->restart_clear = 1;
    game->prev_ball_team = team;
    game->prev_ball_player = player;
    game->penalty_active = 0;
    game->kick_clean = 0;
    game->kick_no_two = 0;
    game->cross_to = 0;
    game->kick_touched = 0;
    game->release_by_hand = 0;
    game->set_play_taker = -1;
    game->square_ball_men = 0;
    game->cross_z[0] = game->cross_z[1] = GAME_PITCH_WIDTH * 0.5f;
    game->protect_time = 0.0f;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
}

void game_init(GameState *game)
{
    memset(game, 0, sizeof *game);
    memset(ai_handled, 0, sizeof ai_handled);
    memset(ai_composite, 0, sizeof ai_composite);
    game->sin_bin_seconds = 600.0f;
    game->card_team = game->card_player = -1;
    game->selected_player = 9;
    game->home_team = 0;
    game->away_team = 1;
    game->step_time = 0.0f;
    game->event_time = 0.0f;
    game->pickup_delay = 0.0f;
    game->cpu_possession_time = 0.0f;
    game->steps_carried = 0;
    game->solo_rhythm = 0;          /* T turns the step-4 solo / bounce helper on */
    game->assist_profile = GAA_ASSISTS_STANDARD;    /* #825: today's defaults */
    game->cpu_tackle_plan = 0;
    game->last_was_bounce = 0;
    game->last_touch_team = 0;
    game->restart_pending = 0;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->points = 0;
    game->goals = 0;
    game->team_goals[0] = 0;
    game->team_goals[1] = 0;
    game->team_points[0] = 0;
    game->team_points[1] = 0;
    game->fouls = 0;
    game->event = GAME_EVENT_NONE;
    game->team_two_pointers[0] = game->team_two_pointers[1] = 0;
    game->keeper_guess = 1;
    game->half = 1;
    game->event_team = 0;
    game->rng = 12345u;
    game->three_v_three_time = 0.0f;
    game->enforce_three_v_three = 0;
    game->ai_support = 0;
    game->assist_target = -1;
    game->kickout_plan = 2;         /* long middle until the taker picks */
    game->press_height = 1;         /* zonal */
    game->mark_clock = 0.0f;
    game->contest_grade = 0;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
    game->use_shared_contracts = 1;
    game->team_selected[0] = game->selected_player;
    game->team_selected[1] = 9;
    game->human_team[0] = 1;
    game->human_team[1] = 0;
    game->pass_assist_mode = 0;
    game->use_role_profiles = 0;
    game->two_v_two_throw_in = 0;
    game->keeper_sweeper = 0;
    game->shoulder_barge = 0;
    game->contest_physics = 0;
    for (int contest_kind = 0; contest_kind < 3; contest_kind++)
        game->contest_params[contest_kind] = sports_contest_params((SportsContestKind)contest_kind);
    game->advantage_enabled = 0;
    game->advantage_team = -1;
    game->advantage_time = 0.0f;
    game->advantage_x = 0.0f;
    game->advantage_z = 0.0f;
    game->advantage_foul = GAME_FOUL_NONE;
    game->penalty_keeper_rush = 0;
    game->shootout_winner = -1;
    game->tactical_ai = 0;
    game->counter_on = 0;
    game->poss_team = -1;
    game->poss_time = 0.0f;
    game->kickout_to = 0;
    game->arc_time = game->arc_drive = game->arc_look = game->arc_looked = 0.0f;
    game->arc_had = 0;
    game->tactical_shape[0] = GAME_TACTIC_TRADITIONAL;
    game->tactical_shape[1] = GAME_TACTIC_TRADITIONAL;
    game->team_possession_time[0] = 0.0f;
    game->team_possession_time[1] = 0.0f;
    game->team_tackle_time[0] = 0.0f;
    game->team_tackle_time[1] = 0.0f;
    game->team_tackle_plan[0] = 0;
    game->team_tackle_plan[1] = 0;
    game->cpu_wides[0] = 0;
    game->cpu_wides[1] = 0;
    game->wind_enabled = 0;
    game->wind_x = 0.0f;
    game->wind_z = 0.0f;
    for (int t = 0; t < 2; t++)
        game->cpu_tuning[t] = *gaa_difficulty_tuning(GAA_DIFFICULTY_AFL);   /* #825: identity = today */
    memset(game->player_goals, 0, sizeof game->player_goals);
    memset(game->player_points, 0, sizeof game->player_points);
    memset(game->player_two_pointers, 0, sizeof game->player_two_pointers);
    game->referee.x = GAME_PITCH_LENGTH * 0.5f;
    game->referee.z = GAME_PITCH_WIDTH * 0.5f + 12.0f;
    game->referee.facing_x = 0.0f;
    game->referee.facing_z = -1.0f;
    game->referee.movement = 0.0f;
    game->referee.signal = GAME_SIGNAL_NONE;
    game->referee.signal_time = 0.0f;
    game->referee.signal_dir = 1.0f;
    game->on_release = NULL;
    game->user = NULL;
    game->tactical_observations_enabled = 1;
    reset_positions(game);
    reset_ball(game, 0, game->selected_player);
    sync_selected_player(game);
}

void game_set_tactical_observations_enabled(GameState *game, int enabled)
{
    int team, player;
    game->tactical_observations_enabled = enabled;
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            tactical_observation_set_enabled(&game->players[team][player].tactical_observation,
                                             enabled);
}

void game_set_tactical_shape(GameState *game, int team, int shape)
{
    if (!game || team < 0 || team > 1) return;
    if (shape < GAME_TACTIC_TRADITIONAL || shape > GAME_TACTIC_HIGH_PRESS)
        shape = GAME_TACTIC_TRADITIONAL;
    game->tactical_shape[team] = shape;
}

const char *game_tactical_shape_name(int shape)
{
    switch (shape) {
    case GAME_TACTIC_ZONAL_12: return "ZONAL12";
    case GAME_TACTIC_HIGH_PRESS: return "PRESS";
    default: return "BALANCED";
    }
}

void game_set_teams(GameState *game, int home_team, int away_team, int starting_player)
{
    if (home_team < 0 || home_team >= GAME_TEAM_COUNT) home_team = 0;
    if (away_team < 0 || away_team >= GAME_TEAM_COUNT) away_team = 1;
    if (home_team == away_team) away_team = (home_team + 1) % GAME_TEAM_COUNT;
    if (starting_player < 0 || starting_player >= GAME_TEAM_SIZE) starting_player = 9;

    game_init(game);
    game->home_team = home_team;
    game->away_team = away_team;
    game->selected_player = starting_player;
    reset_ball(game, 0, starting_player);
    sync_selected_player(game);
}

void game_select_player(GameState *game, int player_index)
{
    if (player_index < 0 || player_index >= GAME_TEAM_SIZE) return;
    if (game->players[0][player_index].off) return;
    game->selected_player = player_index;
    sync_selected_player(game);
}

void game_select_next_player(GameState *game, int direction)
{
    int next = game->selected_player, tries;
    for (tries = 0; tries < GAME_TEAM_SIZE; tries++) {
        next += direction < 0 ? -1 : 1;
        if (next < 0) next = GAME_TEAM_SIZE - 1;
        if (next >= GAME_TEAM_SIZE) next = 0;
        if (!game->players[0][next].off) break;
    }
    game_select_player(game, next);
}

void game_select_nearest_player(GameState *game)
{
    int player;
    int nearest = game->selected_player;
    float nearest_distance = 1000000.0f;
    int alternate = game->selected_player;
    float alternate_distance = 1000000.0f;
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[0][player].off) continue;
        GamePlayer *member = &game->players[0][player];
        float distance = distance_squared(member->x, member->z,
                                          game->ball.x, game->ball.z);
        if (distance < nearest_distance) {
            alternate = nearest;
            alternate_distance = nearest_distance;
            nearest_distance = distance;
            nearest = player;
        } else if (distance < alternate_distance) {
            alternate_distance = distance;
            alternate = player;
        }
    }
    game_select_player(game, nearest != game->selected_player ?
                       nearest : alternate);
}

/* ------------------------------------------------------------------------
 * Timed actions (ball released on the animation's contact frame)
 * ---------------------------------------------------------------------- */
static float action_contact[GAME_ACT_COUNT];
static float action_duration[GAME_ACT_COUNT];
static const float DEFAULT_DURATION[GAME_ACT_COUNT] = {
    0.0f, 0.75f, 1.0f, 1.2f, 0.8f, 0.35f, 0.4f, 0.45f, 0.45f, 0.4f, 1.2f, 0.7f,
    0.9f, 0.8f, 0.9f, 1.3f
};

void game_set_action_timing(int action, float contact, float duration)
{
    if (action <= GAME_ACT_NONE || action >= GAME_ACT_COUNT) return;
    action_contact[action] = contact;
    action_duration[action] = duration;
}

void game_apply_canonical_action_timing(void)
{
    /* Canonical clip-independent simulation deadlines. */
    game_set_action_timing(GAME_ACT_KICK,        0.360f, 0.880f);
    game_set_action_timing(GAME_ACT_FREE_KICK,   0.500f, 1.050f);
    game_set_action_timing(GAME_ACT_KICKOUT,     0.620f, 1.220f);
    game_set_action_timing(GAME_ACT_GROUND_KICK, 0.500f, 1.050f);
    game_set_action_timing(GAME_ACT_HANDPASS,    0.1884f, 0.783f);
    game_set_action_timing(GAME_ACT_SOLO,        0.3549f, 0.463f);
    game_set_action_timing(GAME_ACT_PICKUP,      0.0f,   0.575f);
    game_set_action_timing(GAME_ACT_TACKLE,      0.0f,   0.583f);
    game_set_action_timing(GAME_ACT_BOUNCE,      0.0f,   0.483f);
    game_set_action_timing(GAME_ACT_CATCH,       0.0f,   0.815f);
    game_set_action_timing(GAME_ACT_FALL,        0.0f,   1.304f);
}

float game_action_contact(int action)
{
    if (action <= GAME_ACT_NONE || action >= GAME_ACT_COUNT) return 0.0f;
    return action_contact[action];
}

float game_action_duration(int action)
{
    if (action <= GAME_ACT_NONE || action >= GAME_ACT_COUNT) return 0.0f;
    return action_duration[action] > 0.0f ? action_duration[action] :
                                            DEFAULT_DURATION[action];
}

int game_left_footed(int player_index) { return player_index % 4 == 3; }

#define FREE_WAIT 0.7f              /* seconds, once everybody is back, before a computer player kicks */
#define FREE_WAIT_SIDELINE 1.9f     /* stands on the line with it, looking for a man */
#define FREE_WAIT_POSTS 3.4f        /* and when it is for a score: back to his mark, hop it, a look and a breath, then the run-up */

int game_free_at_posts(const GameState *game)
{
    float d, off;
    if (!game->restart_pending || game->restart_type != GAME_RESTART_FREE || game->ball_team < 0) return 0;
    d = game_distance_to_goal(game->ball_team, game->ball.x, game->ball.z);
    off = fabsf(game->ball.z - GAME_PITCH_WIDTH * 0.5f);
    return (d < 48.0f && off < 24.0f) || (game->tactical_ai && (game->mark_play_on ? d < 40.0f : d < 36.0f && off < 30.0f));
}

float game_free_wait(const GameState *game)
{
    if (game->tactical_ai && !game->shootout_active && game->restart_type == GAME_RESTART_SIDELINE) return FREE_WAIT_SIDELINE;
    if (!game->tactical_ai || game->shootout_active || !game_free_at_posts(game)) return FREE_WAIT;
    return FREE_WAIT_POSTS - clampf(game->restart_wait - game->restart_time - 3.6f, 0.0f, 0.9f);      /* he had a long way to come to it: less fussing over it */
}

int game_carrier_steps(const GameState *game) { return game->steps_carried; }

/* Ring colour from the steps taken since the last solo, bounce or catch. */
int game_step_ring(const GameState *game)
{
    return gaa_step_ring(game->steps_carried, game->step_time);
}

/* The T helper fires on step 4: three steps done and most of the fourth,
 * or four steps already taken. It does not run unless solo_rhythm is on. */
/* #825 assist profiles. STANDARD reproduces today's frontend defaults exactly
 * (solo helper off, pass assist Assisted, support runs on - both frontends
 * enable them); Arcade adds the solo helper; Simulation strips the pass help
 * and the support runs. Player aids only - rules and physics are untouched. */
void game_apply_assist_profile(GameState *game, GaaAssistProfile profile)
{
    if (profile < GAA_ASSISTS_ARCADE || profile >= GAA_ASSISTS_COUNT)
        profile = GAA_ASSISTS_STANDARD;
    game->assist_profile = profile;
    game->solo_rhythm = profile == GAA_ASSISTS_ARCADE;
    game->pass_assist_mode = profile == GAA_ASSISTS_SIMULATION ? 2 : 0;
    game->ai_support = profile != GAA_ASSISTS_SIMULATION;
}

/* #825: both games read the same GaaMatchSettings struct. */
void game_apply_match_settings(GameState *game, const GaaMatchSettings *settings)
{
    if (!settings) return;
    game->cpu_tuning[0] = *gaa_difficulty_tuning(settings->difficulty);
    game->cpu_tuning[1] = *gaa_difficulty_tuning(settings->difficulty);
    game_apply_assist_profile(game, settings->assists);
}

int game_solo_rhythm_due(const GameState *game)
{
    return game->steps_carried >= 4 ||
           (game->steps_carried == 3 && game->step_time > GAME_STEP_LENGTH * 0.82f);
}

/* +1 is in front of the carrier, -1 is straight behind.
 * Past about 105 degrees (behind the shoulder line) is illegal: squarely
 * behind, or over the shoulder. A player level with the carrier who is
 * reaching back across a shoulder, rather than at the ball, is the same foul. */
int game_tackle_call(float cx, float cz, float fx, float fz,
                     float tx, float tz, float tfx, float tfz)
{
    return gaa_tackle_call(cx, cz, fx, fz, tx, tz, tfx, tfz);
}

static float goal_x_of(int attacking_team)
{
    return gaa_goal_x(attacking_team);
}

float game_distance_to_goal(int team, float x, float z)
{
    return gaa_distance_to_goal(sport_profile(), team, x, z);
}

/* #825: per-team CPU difficulty scaling. Unset state falls back to the
 * identity so a zeroed or legacy GameState always plays today's behaviour. */
static const GaaDifficultyTuning *cpu_tune(const GameState *game, int team)
{
    const GaaDifficultyTuning *t = &game->cpu_tuning[team >= 0 && team <= 1 ? team : 0];
    if (t->reaction <= 0.0f || t->tackle_commit <= 0.0f || t->error <= 0.0f || t->pressing < 0.0f)
        return gaa_difficulty_tuning(GAA_DIFFICULTY_AFL);
    return t;
}

static float frand01(GameState *game)
{
    if (game->use_shared_contracts) return sports_rng_f01(&game->rng);
    return gaa_lcg01(&game->rng);
}

/* Is (x,z) inside the large rectangle in front of the goal `defending_team` defends? */
static int in_large_rectangle(int defending_team, float x, float z)
{
    return gaa_in_large_rectangle(defending_team, x, z);
}

/* Rule 1.1 / 4.18: Small rectangle (14m wide x 4.5m deep) in front of goal. */
int game_in_small_rectangle(int defending_team, float x, float z)
{
    return gaa_in_small_rectangle(defending_team, x, z);
}

static SportsGoalTarget gaelic_goal_target_for(int defending_team)
{
    float gx = goal_x_of(1 - defending_team);
    float inward = defending_team == 0 ? 1.0f : -1.0f;
    return sports_goal_target_gaelic(gx, inward, GAME_PITCH_WIDTH * 0.5f,
                                     GAME_GOAL_WIDTH, GAME_CROSSBAR_HEIGHT, 0.06f);
}

static void fill_keeper_defence_input(const GameState *game, int def_team,
                                      const GamePlayer *keeper,
                                      float bx, float by, float bz,
                                      int in_flight,
                                      SportsGoalDefenceInput *in)
{
    memset(in, 0, sizeof *in);
    in->agent_x = keeper->x;
    in->agent_z = keeper->z;
    in->max_speed = 6.5f;
    in->reflex = 0.72f + 0.18f * clampf(keeper->stamina, 0.0f, 1.0f);
    in->reach = 1.35f;
    in->vertical_reach = 2.45f;
    in->ball_x = bx;
    in->ball_y = by;
    in->ball_z = bz;
    in->ball_vx = game->ball.velocity_x;
    in->ball_vy = game->ball.velocity_y;
    in->ball_vz = game->ball.velocity_z;
    in->ball_radius = GAME_BALL_REST;
    in->gravity = GAME_BALL_GRAVITY;
    in->ball_in_flight = in_flight;
    in->restart_pending = game->restart_pending && game->ball_team == def_team &&
                          game->ball_player == 0;
}

/* A catch or pickup only holds the player until the ball is safe; the rest of the clip is
 * gathering it in on the run (#1050). */
#define CATCH_SETTLE_TIME 0.30f
#define STRIDE_CATCH_START 0.20f    /* a chest catch joins the catch clip after its reach */

static int player_busy(const GamePlayer *player)
{
    if (player->action == GAME_ACT_CATCH) return player->action_time < CATCH_SETTLE_TIME;
    if (player->action == GAME_ACT_PICKUP) return player->action_time < PICKUP_ANIMATION_TIME;
    return player->action != GAME_ACT_NONE && player->action != GAME_ACT_SOLO &&
           player->action != GAME_ACT_BOUNCE;
}

/* Free to solo or bounce: nothing on, or running on from a finished catch or pickup. */
static int hands_free(const GamePlayer *player)
{
    return player->action == GAME_ACT_NONE ||
           ((player->action == GAME_ACT_CATCH || player->action == GAME_ACT_PICKUP) && !player_busy(player));
}

static int human_controls(const GameState *game, int team, int index)
{
    if (!game->human_team[team]) return 0;
    return index == (team == 0 ? game->selected_player : game->team_selected[1]);
}

static int is_kick_action(int action)
{
    return action == GAME_ACT_KICK || action == GAME_ACT_FREE_KICK ||
           action == GAME_ACT_KICKOUT || action == GAME_ACT_GROUND_KICK;
}

static void begin_action(GamePlayer *player, int action)
{
    player->action = action;
    player->action_time = 0.0f;
    player->action_released = 1;
    player->dive_at = player->dive_step = player->hand_off = 0;
}

/* Which attackers are in the other side's small rectangle, leaving out the man on the ball. */
static unsigned men_in_small_rectangle(const GameState *game, int team, int except)
{
    unsigned men = 0;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++)
        if (i != except && !game->players[team][i].off &&
            game_in_small_rectangle(1 - team, game->players[team][i].x, game->players[team][i].z)) men |= 1u << i;
    return men;
}

static int may_not_play_again(const GameState *game, int team, int index)
{
    return game->set_play_taker == index && game->last_release_team == team;
}

#define BLOCK_REACH 2.3f            /* metres off the kicker */
#define BLOCK_CHANCE 0.50f          /* he goes down for it with both hands; about half are got */
int game_kick_blocker(const GameState *game, int kicking_team, int kicker)
{
    const GamePlayer *p = &game->players[kicking_team][kicker];
    float dx = p->release_dx, dz = p->release_dz, l = am_hypotf(dx, dz), best = BLOCK_REACH;
    int i, found = -1;
    if (l < 0.1f) return -1;
    dx /= l; dz /= l;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[1 - kicking_team][i];
        float x = o->x - p->x, z = o->z - p->z, ahead = x * dx + z * dz, wide = fabsf(x * dz - z * dx);
        if (o->off || o->jump_time > 0.0f || o->stumble_time > 0.0f || ahead < 0.4f || ahead >= best || wide > 0.45f + 0.18f * ahead) continue;
        if (o->action != GAME_ACT_NONE && o->action != GAME_ACT_TACKLE) continue;
        if (o->facing_x * dx + o->facing_z * dz > -0.2f) continue;       /* he has to be looking at it */
        best = ahead;
        found = i;
    }
    return found;
}
static unsigned kick_mark(const GamePlayer *p, int kicker)
{
    unsigned h = (unsigned)(fabsf(p->release_dz) * 8191.0f) * 2654435761u;
    h ^= (unsigned)(fabsf(p->release_dx) * 8191.0f) * 2246822519u + (unsigned)(p->release_speed * 64.0f) * 3266489917u;
    h ^= (unsigned)(p->release_lift * 64.0f) * 668265263u + (unsigned)kicker * 374761393u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return h;
}
int game_kick_is_blocked(const GameState *game, int kicking_team, int kicker, int blocker)
{
    float chance = BLOCK_CHANCE;
    if (blocker < 0) return 0;
    if (human_controls(game, 1 - kicking_team, blocker))       /* the tackle button, as he kicks */
        chance = game->players[1 - kicking_team][blocker].action == GAME_ACT_TACKLE ? 0.85f : 0.20f;
    return (float)(kick_mark(&game->players[kicking_team][kicker], kicker) % 1000u) < chance * 1000.0f;
}
float game_block_ahead(const GameState *game, int kicking_team, int kicker, int blocker)
{
    const GamePlayer *p = &game->players[kicking_team][kicker], *o = &game->players[1 - kicking_team][blocker];
    float l = fmaxf(am_hypotf(p->release_dx, p->release_dz), 0.1f);
    return clampf(((o->x - p->x) * p->release_dx + (o->z - p->z) * p->release_dz) / l - 1.0f, 0.70f, 1.30f);
}
/* ---- Beside the kicker rather than in front of him: he throws himself full length across and gets his hands to the
 * side the ball is on. A man on the side of the standing leg has the kicker's body in his way, and may be handed off. */
#define STRETCH_MOST 2.5f           /* metres from where he stands to the ball */
#define STRETCH_LEAST 1.0f          /* nearer than this he need only put his hands down */
#define STRETCH_GOES 0.40f          /* the CPU goes for this many of the shots he could reach: it is a last gasp, with a score on it */
#define STRETCH_GETS 0.40f
#define STEP_MOST 2.05f             /* metres to the ball for a man who only has to step across: beside the kicker or a step behind */
#define STEP_LEAST 0.55f
#define STEP_ARM 0.75f              /* his feet stop this far short of it */
#define STEP_GOES 0.65f
#define STEP_GETS 0.35f
#define STEP_LASTS 0.85f
#define STEP_HEIGHT 0.50f
#define STRETCH_LIES 1.60f          /* seconds, from throwing himself to being on his feet again */
#define STRETCH_HEIGHT 0.42f
#define HAND_OFF_REACH 1.45f
static void shove(GamePlayer *p, float nx, float nz, float speed);
static float strike_side(int team, int index)      /* which way across the kick his kicking foot is: +1 along (-dz, dx) */
{
    (void)team;
    return game_left_footed(index) ? -1.0f : 1.0f;
}
void game_stretch_point(const GameState *game, int kicking_team, int kicker, float *x, float *z)
{
    const GamePlayer *p = &game->players[kicking_team][kicker];
    float l = fmaxf(am_hypotf(p->release_dx, p->release_dz), 0.1f), dx = p->release_dx / l, dz = p->release_dz / l;
    float left = fmaxf(game_action_contact(GAME_ACT_KICK) - p->action_time, 0.0f), side = 0.16f * strike_side(kicking_team, kicker);
    *x = p->x + p->vel_x * left * 0.85f + dx * 0.95f - dz * side;
    *z = p->z + p->vel_z * left * 0.85f + dz * 0.95f + dx * side;
}
/* Is it a shot? The full-length block is kept for those. */
static int going_for_a_score(int team, const GamePlayer *p)
{
    float dir = team == 0 ? 1.0f : -1.0f, ahead = fabsf(goal_x_of(team) - p->x);
    if (game_distance_to_goal(team, p->x, p->z) > 48.0f || p->release_dx * dir < 0.15f) return 0;
    return fabsf(p->z + p->release_dz / fabsf(p->release_dx) * ahead - GAME_PITCH_WIDTH * 0.5f) < 9.0f;
}
/* Beside the kicker, or a step behind him on the side the ball is on, near enough to step across and get his hands down
 * to it: as he turns in to kick, he comes in from the side of him. */
static int can_step_in(const GameState *game, int team, int kicker, int i)
{
    const GamePlayer *p = &game->players[team][kicker], *o = &game->players[1 - team][i];
    float bx, bz, x, z, d, go, px, pz, t, l = fmaxf(am_hypotf(p->release_dx, p->release_dz), 0.1f);
    float left = fmaxf(game_action_contact(GAME_ACT_KICK) - p->action_time, 0.0f);
    if (i == 0 || o->off || o->jump_time > 0.0f || o->stumble_time > 0.0f || (o->action != GAME_ACT_NONE && o->action != GAME_ACT_TACKLE)) return 0;
    if (o->shove_x != 0.0f || o->shove_z != 0.0f) return 0;
    game_stretch_point(game, team, kicker, &bx, &bz);
    x = bx - o->x; z = bz - o->z;
    d = am_hypotf(x, z);
    if (d < STEP_LEAST || d > STEP_MOST + fmaxf(0.0f, (o->vel_x * x + o->vel_z * z) / d) * left * 0.6f) return 0;
    if (((o->x - p->x) * p->release_dx + (o->z - p->z) * p->release_dz) / l < -1.3f) return 0;
    if ((o->facing_x * x + o->facing_z * z) / d < -0.55f) return 0;
    px = p->x + p->vel_x * left * 0.85f - o->x; pz = p->z + p->vel_z * left * 0.85f - o->z;
    go = fmaxf(d - STEP_ARM, 0.0f) / d;
    t = go > 0.0f ? clampf((px * x + pz * z) / (d * d), 0.0f, go) : 0.0f;       /* the way to where his feet will be, clear of the kicker */
    return am_hypotf(px - x * t, pz - z * t) > 0.50f;
}
/* Could he throw himself at this kick from where he is? */
static int can_stretch(const GameState *game, int team, int kicker, int i)
{
    const GamePlayer *p = &game->players[team][kicker], *o = &game->players[1 - team][i];
    float bx, bz, x, z, d, px, pz, t, l = fmaxf(am_hypotf(p->release_dx, p->release_dz), 0.1f);
    float left = fmaxf(game_action_contact(GAME_ACT_KICK) - p->action_time, 0.0f);
    if (i == 0 || o->off || o->jump_time > 0.0f || o->stumble_time > 0.0f || (o->action != GAME_ACT_NONE && o->action != GAME_ACT_TACKLE)) return 0;
    if (o->shove_x != 0.0f || o->shove_z != 0.0f) return 0;         /* handed off, or knocked */
    game_stretch_point(game, team, kicker, &bx, &bz);
    x = bx - o->x; z = bz - o->z;
    d = am_hypotf(x, z);
    if (d < STRETCH_LEAST || d > STRETCH_MOST + fmaxf(0.0f, (o->vel_x * x + o->vel_z * z) / d) * left * 0.6f) return 0;    /* his run takes him some of the way */
    if (((o->x - p->x) * p->release_dx + (o->z - p->z) * p->release_dz) / l < -0.9f) return 0;      /* from behind he would only take the man */
    if ((o->facing_x * x + o->facing_z * z) / d < -0.45f) return 0;
    px = p->x + p->vel_x * left * 0.85f - o->x; pz = p->z + p->vel_z * left * 0.85f - o->z;          /* and not through him */
    t = clampf((px * x + pz * z) / (d * d), 0.0f, 1.0f);
    return am_hypotf(px - x * t, pz - z * t) > 0.60f;
}
int game_kick_stretcher(const GameState *game, int kicking_team, int kicker)
{
    int i;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[1 - kicking_team][i];
        if (!o->off && o->action == GAME_ACT_DIVE && o->dive_at == kicker + 1) return i;
    }
    return -1;
}
int game_stretch_gets_it(const GameState *game, int kicking_team, int kicker, int blocker)
{
    float chance = human_controls(game, 1 - kicking_team, blocker) ? 0.75f : game->players[1 - kicking_team][blocker].dive_step ? STEP_GETS : STRETCH_GETS;
    return (float)(kick_mark(&game->players[kicking_team][kicker], kicker) / 7u % 1000u) < chance * 1000.0f;
}
/* Every tick of a kick in play until it is struck. */
static void beside_the_kick(GameState *game, int team, int index, float delta_time)
{
    GamePlayer *p = &game->players[team][index];
    float left = game_action_contact(GAME_ACT_KICK) - p->action_time, l = fmaxf(am_hypotf(p->release_dx, p->release_dz), 0.1f), best = 99.0f;
    float dx = p->release_dx / l, dz = p->release_dz / l, side = strike_side(team, index);
    unsigned mark = kick_mark(p, index);
    int i, found = -1, first = p->action_time <= delta_time * 1.5f, step = 1, shot = going_for_a_score(team, p);
    if (left <= 0.06f || game->restart_pending) return;
    if (first) for (i = 1; i < GAME_TEAM_SIZE; i++) {      /* the free hand holds off a man on his other side */
        GamePlayer *o = &game->players[1 - team][i];
        float x = o->x - p->x, z = o->z - p->z, d = am_hypotf(x, z), ahead = x * dx + z * dz, wide = (-x * dz + z * dx) * side;
        if (o->off || d > HAND_OFF_REACH || d < 0.2f || wide > -0.25f || ahead > 1.0f || ahead < -0.8f) continue;
        if (o->action != GAME_ACT_NONE && o->action != GAME_ACT_TACKLE) continue;
        if (!p->shielding && mark / 11u % 100u >= 50u) continue;
        shove(o, x / d, z / d, 2.0f);
        p->hand_off = i + 1;
        break;
    }
    if (game_kick_stretcher(game, team, index) >= 0 || game_kick_blocker(game, team, index) >= 0) return;
    for (; step >= 0 && found < 0; step--) for (i = 1; i < GAME_TEAM_SIZE; i++) {     /* a step across if that will do, full length if it will not */
        const GamePlayer *o = &game->players[1 - team][i];
        float bx, bz, d;
        int his = human_controls(game, 1 - team, i);
        if (his ? o->action != GAME_ACT_TACKLE || o->action_time > 0.20f :
            !(left < 0.33f && left + delta_time >= 0.33f) || mark / 13u % 100u >= (unsigned)((step ? STEP_GOES : STRETCH_GOES) * 100.0f)) continue;
        if (step ? !can_step_in(game, team, index, i) : !shot || !can_stretch(game, team, index, i)) continue;
        game_stretch_point(game, team, index, &bx, &bz);
        d = am_hypotf(bx - o->x, bz - o->z);
        if (d < best) { best = d; found = i; }
    }
    if (found >= 0) {
        GamePlayer *o = &game->players[1 - team][found];
        float bx, bz;
        step++;
        game_stretch_point(game, team, index, &bx, &bz);
        begin_action(o, GAME_ACT_DIVE);
        o->dive_at = index + 1;
        o->dive_step = step;
        o->release_dx = (bx - o->x) / best;
        o->release_dz = (bz - o->z) / best;
        o->release_speed = fmaxf(best - (step ? STEP_ARM : 1.35f), 0.0f) / fmaxf(left, 0.1f);     /* off his feet and across, to land with his hands on it */
        o->vel_x = o->vel_z = 0.0f;
    }
}
/* He goes through the air until about when it is struck, and slides to a stop. */
static void stretch_out(GamePlayer *o, float delta_time)
{
    float speed = o->release_speed * (o->action_time < 0.33f ? 1.0f : fmaxf(0.0f, 1.0f - (o->action_time - 0.33f) / 0.25f));
    o->x = clampf(o->x + o->release_dx * speed * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    o->z = clampf(o->z + o->release_dz * speed * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
}
/* A kick in play with a man in front of it: off the palms of his hands, out in front or away to a side, and loose. */
static int block_kick(GameState *game, int team, int index)
{
    GamePlayer *p = &game->players[team][index];
    int def = 1 - team, i = game_kick_blocker(game, team, index), across = game_kick_stretcher(game, team, index);
    float l, ahead, back, side, x, z;
    unsigned mark = kick_mark(p, index) / 1000u;
    if (across >= 0 ? !game_stretch_gets_it(game, team, index, across) : !game_kick_is_blocked(game, team, index, i)) return 0;
    l = am_hypotf(p->release_dx, p->release_dz);
    ahead = across >= 0 ? 0.95f : game_block_ahead(game, team, index, i);
    game_stretch_point(game, team, index, &x, &z);
    back = 1.0f + 0.4f * (float)(mark % 5u);
    side = gaa_lateral_offset(team, ((mark / 5u) & 1u ? 1.0f : -1.0f) * (2.2f + 0.5f * (float)(mark / 10u % 5u)));
    if (across >= 0) {          /* and it goes on the way he was going, clear of him */
        const GamePlayer *o = &game->players[def][across];
        back *= 0.25f;
        shove(p, -p->release_dx / l, -p->release_dz / l, 2.6f);      /* there is a man across his path: he pulls up */
        side = (fabsf(side) + 0.6f) * ((o->release_dz * p->release_dx - o->release_dx * p->release_dz) * (team == 0 ? 1.0f : -1.0f) > 0.0f ? 1.0f : -1.0f);
    }
    game->ball.x = across >= 0 ? x : p->x + p->release_dx / l * ahead;
    game->ball.z = across >= 0 ? z : p->z + p->release_dz / l * ahead;
    game->ball.height = across >= 0 ? game->players[def][across].dive_step ? STEP_HEIGHT : STRETCH_HEIGHT : 0.55f;
    game->ball.velocity_x = (-p->release_dx * back - p->release_dz * side * (team == 0 ? 1.0f : -1.0f)) / l;
    game->ball.velocity_z = (-p->release_dz * back + p->release_dx * side * (team == 0 ? 1.0f : -1.0f)) / l;
    game->ball.velocity_y = 2.0f;
    game->ball.curve = 0.0f;
    game->pickup_delay = 0.30f;
    game->kick_touched = 1;
    game->kick_clean = 0;
    game->last_touch_team = def;
    game->event_team = def;
    set_event(game, GAME_EVENT_KICK_BLOCKED);
    return 1;
}

static void perform_release(GameState *game, int team, int index)
{
    GamePlayer *player = &game->players[team][index];
    int is_restart = game->restart_pending;
    int restart_type = game->restart_type;
    int action = player->action;

    game->ball_team = -1;
    game->ball_player = -1;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->ball.x = player->x + player->release_dx * 0.6f;
    game->ball.z = player->z + player->release_dz * 0.6f;
    /* #692: a Gaelic kick is struck at shin height. Releasing from the old fixed
     * 0.6 m made the ball pop upward off the boot as the flight began; the animated
     * contact sits at ~0.28 m (KICK_REVIEW strike prints the boot at ~0.22 m with the
     * ball resting on the instep). Placed/ground kicks stay on the deck, and anything
     * that is not a kick keeps the 0.6 m hand-off height.
     *
     * Do not chase the drawn ball lower than this. The drawn ball rests at ~0.17 m on
     * the instep (KICK_REVIEW pose ball_y) while this launches at 0.28 m, so a one-frame
     * 11 cm hand-off remains. Dropping the launch to 0.21 m (GAME_BALL_REST + 0.10) to
     * remove it fails test_gaelic_seeded_ai_match_pacing (>= 3 scores): lower kickouts
     * and free kicks change match outcomes. The 11 cm hand-off is the cheaper trade. */
    game->ball.height = action == GAME_ACT_GROUND_KICK ? GAME_BALL_REST + 0.05f
                      : is_kick_action(action) ? GAME_BALL_REST + 0.17f : 0.6f;
    /* sideline kicks are struck from outside the line: start the flight on the line */
    game->ball.z = clampf(game->ball.z, 0.05f, GAME_PITCH_WIDTH - 0.05f);
    game->ball.x = clampf(game->ball.x, 0.05f, GAME_PITCH_LENGTH - 0.05f);
    game->ball.velocity_x = player->release_dx * player->release_speed;
    game->ball.velocity_z = player->release_dz * player->release_speed;
    game->ball.velocity_y = player->release_lift;
    game->ball.curve = clampf(player->release_curve, -1.0f, 1.0f);
    game->ball.in_flight = 1;
    game->pickup_delay = 0.2f;
    game->last_release_team = team;
    game->last_release_player = index;
    game->last_touch_team = team;
    game->restart_pending = 0;
    game->restart_type = GAME_RESTART_NONE;
    game->kickout_in_progress = is_restart && (restart_type == GAME_RESTART_KICKOUT ||
                                               restart_type == GAME_RESTART_NONE);
    game->kickout_team = game->kickout_in_progress ? team : -1;
    game->kick_clean = is_kick_action(action) && action != GAME_ACT_KICKOUT;
    game->from_kickout = action == GAME_ACT_KICKOUT;
    game->kick_origin_x = player->x;
    game->kick_origin_z = player->z;
    game->kick_no_two = is_restart && restart_type == GAME_RESTART_FORTY_FIVE;      /* Rule 3.1: only a 45 */
    game->kick_touched = 0;
    game->cross_to = player->pass_up ? player->pass_to : 0;
    game->release_by_hand = action == GAME_ACT_HANDPASS;
    game->set_play_taker = is_restart && restart_type != GAME_RESTART_THROW_IN ? index : -1;
    game->mark_play_on = 0;
    game->square_ball_team = -1;
    game->square_ball_set_play = is_restart;
    game->square_ball_men = is_restart ? 0u : men_in_small_rectangle(game, team, index);     /* at the final play of the ball */
    game->penalty_active = is_restart && restart_type == GAME_RESTART_PENALTY;
    if (game->penalty_active) {
        GamePlayer *keeper = &game->players[1 - team][0];
        game->keeper_guess = frand01(game) < 0.5f ? -1 : 1;
        if (team != 0) game->keeper_guess = -game->keeper_guess;
        begin_action(keeper, GAME_ACT_DIVE);
    }
    if (team == 1) game->cpu_possession_time = 0.0f;
    player->action_released = 1;
    game->event_team = team;
    set_event(game, (GameEvent)player->release_event);
    if (game->on_release) game->on_release(game, team, index, action, game->user);
    if (game->tactical_ai && action == GAME_ACT_KICK && !is_restart) block_kick(game, team, index);
    sync_selected_player(game);
}

#define GAME_PLAYER_BODY_RADIUS 0.34f
#define GAME_PLAYER_MIN_SEP     (GAME_PLAYER_BODY_RADIUS * 2.0f)

static void separate_contact_pair(GamePlayer *a, GamePlayer *b, float min_dist, float bias_a)
{
    float dx = b->x - a->x;
    float dz = b->z - a->z;
    float d2 = dx * dx + dz * dz;
    float d, nx, nz, push, tx, tz, side;
    if (d2 >= min_dist * min_dist) return;
    if (d2 < 1e-6f) {
        float fl = sqrtf(a->facing_x * a->facing_x + a->facing_z * a->facing_z);
        if (fl > 0.01f) { nx = a->facing_x / fl; nz = a->facing_z / fl; }
        else { nx = 1.0f; nz = 0.0f; }
        d = 0.0f;
    } else {
        d = sqrtf(d2);
        nx = dx / d;
        nz = dz / d;
    }
    push = min_dist - d;
    /* Add a slight shoulder-brush lateral slide when moving into contact so
     * runners glance past stationary/closing bodies instead of deadlocking. */
    side = (a->facing_x * nz - a->facing_z * nx) >= 0.0f ? 1.0f : -1.0f;
    tx = -nz * side * 0.25f;
    tz =  nx * side * 0.25f;
    {
        float raw_ax = a->x - (nx + tx) * push * bias_a;
        float raw_az = a->z - (nz + tz) * push * bias_a;
        float raw_bx = b->x + (nx + tx) * push * (1.0f - bias_a);
        float raw_bz = b->z + (nz + tz) * push * (1.0f - bias_a);
        a->x = clampf(raw_ax, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        a->z = clampf(raw_az, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        b->x = clampf(raw_bx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        b->z = clampf(raw_bz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        tactical_observe_physics(&a->tactical_observation, TACTICAL_PHYSICS_CONTACT);
        tactical_observe_physics(&b->tactical_observation, TACTICAL_PHYSICS_CONTACT);
        tactical_observe_boundary_clamp(&a->tactical_observation, raw_ax, raw_az, a->x, a->z);
        tactical_observe_boundary_clamp(&b->tactical_observation, raw_bx, raw_bz, b->x, b->z);
    }
}

/* #781 S4: ask the shared solver how hard a contact landed.
 *
 * The rules engine has already decided that the contact happens and that it is
 * legal - that is the `roll` that got us here. This only turns "it happened" into
 * a magnitude, so a barge from a standing start is a nudge and one at full pace
 * is a proper hit, instead of both being the same hard-coded shove. Returns 1
 * when the solver produced an impulse, 0 when the flag is off or the pair is not
 * closing fast enough to be a contest at all. */
static int gaelic_contest_impulse(GameState *game, GamePlayer *self, GamePlayer *other,
                                  SportsContestKind kind, SportsContestResult *out)
{
    SportsContestState state;
    float dx, dz, d;
    if (!game->contest_physics) return 0;
    dx = self->x - other->x;
    dz = self->z - other->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 1e-4f) {
        /* Exactly on top of each other: use the body that is running. */
        dx = other->facing_x;
        dz = other->facing_z;
        d = sqrtf(dx * dx + dz * dz);
        if (d < 1e-4f) return 0;
    }
    state.kind = kind;
    state.normal_x = dx / d;
    state.normal_z = dz / d;
    /* The game has no per-player velocity: a player moves along its facing at
     * PLAYER_SPEED scaled by `movement`. That is the velocity the solver gets,
     * which is the same quantity the rest of the game treats as speed. */
    state.self.vx = self->facing_x * self->movement * PLAYER_SPEED;
    state.self.vz = self->facing_z * self->movement * PLAYER_SPEED;
    state.self.mass_kg = 0.0f;
    state.self.brace = self->shielding ? 1.0f : 0.0f;
    state.other.vx = other->facing_x * other->movement * PLAYER_SPEED;
    state.other.vz = other->facing_z * other->movement * PLAYER_SPEED;
    state.other.mass_kg = 0.0f;
    state.other.brace = other->shielding ? 1.0f : 0.0f;
    return sports_contest_solve(&game->contest_params[kind], &state, out);
}

/* Shoulder to shoulder they do touch: nearer than any other two men get. */
#define SHOULDER_GAP 0.50f
static int shoulder_pair(const GamePlayer *a, int ia, const GamePlayer *b, int ib)
{
    return (a->shoulder_time > 0.0f && a->shoulder_with == ib + 1) || (b->shoulder_time > 0.0f && b->shoulder_with == ia + 1);
}

static void resolve_player_collisions(GameState *game)
{
    int iter, i, j;
    for (iter = 0; iter < 2; iter++) {
        for (i = 0; i < GAME_TEAM_SIZE * 2; i++) {
            int ti = i / GAME_TEAM_SIZE, pi = i % GAME_TEAM_SIZE;
            GamePlayer *a = &game->players[ti][pi];
            int a_active;
            if (a->off) continue;
            a_active = (game->ball_team == ti && game->ball_player == pi) ||
                       a->action == GAME_ACT_TACKLE || a->action == GAME_ACT_TRIP ||
                       a->shielding || a->stumble_time > 0.0f;
            for (j = i + 1; j < GAME_TEAM_SIZE * 2; j++) {
                int tj = j / GAME_TEAM_SIZE, pj = j % GAME_TEAM_SIZE;
                GamePlayer *b = &game->players[tj][pj];
                int b_active;
                float dx, dz, bias, room = GAME_PLAYER_MIN_SEP;
                int a_carrier, b_carrier;
                if (b->off) continue;
                b_active = (game->ball_team == tj && game->ball_player == pj) ||
                           b->action == GAME_ACT_TACKLE || b->action == GAME_ACT_TRIP ||
                           b->shielding || b->stumble_time > 0.0f;
                if (!a_active && !b_active) continue;
                dx = b->x - a->x;
                dz = b->z - a->z;
                if (ti != tj && shoulder_pair(a, pi, b, pj)) room = SHOULDER_GAP;
                if (dx * dx + dz * dz >= room * room) continue;
                a_carrier = (game->ball_team == ti && game->ball_player == pi);
                b_carrier = (game->ball_team == tj && game->ball_player == pj);
                bias = 0.5f;
                if (a->stumble_time > 0.0f && b->stumble_time <= 0.0f) bias = 0.75f;
                else if (b->stumble_time > 0.0f && a->stumble_time <= 0.0f) bias = 0.25f;
                else if (a_carrier && !b_carrier) bias = 0.30f;
                else if (b_carrier && !a_carrier) bias = 0.70f;
                separate_contact_pair(a, b, room, bias);
            }
        }
    }
}

/* Everybody else: two men do not run through each other because neither has the ball. They ease apart over a few ticks, a
 * little to the side, as men do who see each other coming. The man a person is playing is never moved: the other gives way.
 * Men in the air for the same ball come shoulder to shoulder. */
/* Stopping dead to lose a man (owner's clip, 2 Jan 2027): with one running at his shoulder he plants, drops his hips, lets him
 * go by, and turns back the other way. */
#define STOP_BRAKES 0.40f       /* s to pull up, */
#define STOP_TURNS 0.34f        /* and to come round */
#define STOP_AWAY 0.30f         /* then he is off */
#define STOP_ALL (STOP_BRAKES + STOP_TURNS + STOP_AWAY)
#define STOP_ROUND 1.95f        /* radians */
#define STOP_REST 6.0f          /* s before he tries it again */
#define STOP_PACE 5.2f
#define STOP_KEEN 1.8f          /* chances a second that a computer player does it when it is on */
#define STOP_SELLS 0.72f        /* how often the man goes by; the rest of the time he reads it */
#define STOP_SOLD 0.62f
#define BODIES_APART 0.62f
#define BODIES_IN_THE_AIR 0.50f
#define BODIES_EASE 3.4f        /* m/s each */
static int takes_up_room(const GamePlayer *p)
{
    return !p->off && p->action != GAME_ACT_FALL && p->action != GAME_ACT_DIVE && p->action != GAME_ACT_TACKLE;
}
static void ease_bodies_apart(GameState *game, float delta_time)
{
    int i, j;
    if (!game->tactical_ai) return;
    for (i = 0; i < GAME_TEAM_SIZE * 2; i++) {
        GamePlayer *a = &game->players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
        int mine = human_controls(game, i / GAME_TEAM_SIZE, i % GAME_TEAM_SIZE);
        if (!takes_up_room(a)) continue;
        for (j = i + 1; j < GAME_TEAM_SIZE * 2; j++) {
            GamePlayer *b = &game->players[j / GAME_TEAM_SIZE][j % GAME_TEAM_SIZE];
            float dx = b->x - a->x, dz = b->z - a->z, d, room, push, most = 2.0f * BODIES_EASE * delta_time;
            int up = (a->jump_time > 0.0f) + (b->jump_time > 0.0f);
            if (dx * dx + dz * dz >= BODIES_APART * BODIES_APART || !takes_up_room(b) || up == 1) continue;
            if (mine && human_controls(game, j / GAME_TEAM_SIZE, j % GAME_TEAM_SIZE)) continue;
            if (game->scramble_time > 0.0f && distance_squared(a->x, a->z, game->ball.x, game->ball.z) < 4.0f) continue;     /* down at a ball: they are meant to be */
            room = up ? BODIES_IN_THE_AIR : i / GAME_TEAM_SIZE != j / GAME_TEAM_SIZE && shoulder_pair(a, i % GAME_TEAM_SIZE, b, j % GAME_TEAM_SIZE) ? SHOULDER_GAP : BODIES_APART;
            d = am_hypotf(dx, dz);
            push = room - d;
            if (push <= 0.0f) continue;
            separate_contact_pair(a, b, d + fminf(push, most), mine ? 0.0f : human_controls(game, j / GAME_TEAM_SIZE, j % GAME_TEAM_SIZE) ? 1.0f : 0.5f);
        }
    }
}

static int count_steps(GameState *game, float distance);

/* ---- The free hand to a man running beside him (owner, 2 Jan 2027) ------------------------------------------------
 * Ball in the far arm, the near hand on his chest or shoulder, and he is put off his line. Rule 5.8 makes a push with the
 * hand a free, and it is given now and then; mostly it is let go, as it is in a match. */
#define PUSH_REACH 1.25f
#define PUSH_REST 4.0f
#define PUSH_KEEN 3.0f          /* chances a second that a computer player does it */
#define PUSH_SPEED 2.8f
#define PUSH_FREE 0.05f
static void shove(GamePlayer *p, float nx, float nz, float speed);
static float player_speed_now(const GamePlayer *player);
static void award_free(GameState *game, int team, float x, float z, GameEvent event);
static int man_to_push(const GameState *game, int team, int index, int by_hand)
{
    const GamePlayer *c = &game->players[team][index];
    float sp = player_speed_now(c), best = PUSH_REACH;
    int i, found = -1;
    if (c->push_time != 0.0f || c->stop_time > 0.0f || c->stumble_time > 0.0f || c->shoulder_time > 0.0f || c->held_time > 0.0f ||
        c->action != GAME_ACT_NONE || sp < (by_hand ? 1.5f : 3.5f)) return -1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float dx = d->x - c->x, dz = d->z - c->z, away = am_hypotf(dx, dz), along = (dx * c->vel_x + dz * c->vel_z) / sp;
        if (d->off || away >= best || away < 0.3f || along > 0.75f || along < -0.65f || d->jump_time > 0.0f ||
            d->action != GAME_ACT_NONE) continue;       /* once he has gone in for the ball it is too late */
        best = away;
        found = i;
    }
    return found;
}
static void start_push(GamePlayer *c, int man)
{
    c->push_time = 1e-4f;
    c->push_with = man + 1;
}
static void update_push(GameState *game, int team, int index, float delta_time)
{
    GamePlayer *c = &game->players[team][index], *d = &game->players[1 - team][c->push_with - 1];
    float dx = d->x - c->x, dz = d->z - c->z, away = fmaxf(am_hypotf(dx, dz), 0.05f), was = c->push_time;
    c->push_time += delta_time;
    if (game->ball_team != team || game->ball_player != index || game->restart_pending || away > PUSH_REACH + 1.3f || c->push_time >= GAME_PUSH_LASTS) {
        c->push_time = -PUSH_REST;
        c->push_with = 0;
        return;
    }
    if (was < GAME_PUSH_LANDS && c->push_time >= GAME_PUSH_LANDS && away < PUSH_REACH + 0.25f) {
        if (frand01(game) < PUSH_FREE) {
            award_free(game, 1 - team, c->x, c->z, GAME_EVENT_PUSHED);
            return;
        }
        shove(d, dx / away, dz / away, PUSH_SPEED);
        d->stumble_time = fmaxf(d->stumble_time, 0.30f);
        d->tackle_cooldown = fmaxf(d->tackle_cooldown, 0.5f);
    }
}

/* #1050: actions a player performs on the move. Tackles, dives, falls, strikes and every
 * placed or dead-ball kick keep their stop. */
static int runs_through(int action)
{
    return action == GAME_ACT_CATCH || action == GAME_ACT_PICKUP ||
           action == GAME_ACT_KICK || action == GAME_ACT_HANDPASS;
}

/* Speed a run-through action settles to, and how hard the player brakes to reach it. */
static void run_through_speed(const GamePlayer *player, float action_time, float *settle, float *brake)
{
    switch (player->action) {
    case GAME_ACT_KICK:     /* run on, plant, then recover */
        *settle = action_time < game_action_contact(GAME_ACT_KICK) ? 4.2f : 2.2f;
        *brake = action_time < game_action_contact(GAME_ACT_KICK) ? 9.0f : 5.0f;
        break;
    case GAME_ACT_HANDPASS: *settle = 5.0f; *brake = 4.0f; break;
    case GAME_ACT_CATCH:    *settle = 4.5f; *brake = 7.0f; break;
    default:                *settle = 2.8f; *brake = 13.0f; break;   /* pickup: bend and scoop */
    }
}

static float player_speed_now(const GamePlayer *player)
{
    return sqrtf(player->vel_x * player->vel_x + player->vel_z * player->vel_z);
}

/* Distance a player will still cover before a release `contact` seconds away, so the CPU can
 * aim from where the ball will really be struck. */
static void release_point(const GamePlayer *player, int action, float *x, float *z)
{
    GamePlayer probe = *player;
    float contact = game_action_contact(action), speed = player_speed_now(player), t, step = 1.0f / 60.0f;
    float dir_x = speed > 0.01f ? player->vel_x / speed : 0.0f;
    float dir_z = speed > 0.01f ? player->vel_z / speed : 0.0f;
    float distance = 0.0f;
    probe.action = action;
    for (t = step; t < contact; t += step) {
        float settle, brake;
        run_through_speed(&probe, t, &settle, &brake);
        if (speed > settle) speed = fmaxf(settle, speed - brake * step);
        distance += speed * step;
    }
    *x = clampf(player->x + dir_x * distance, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    *z = clampf(player->z + dir_z * distance, 1.0f, GAME_PITCH_WIDTH - 1.0f);
}

/* Keep a player moving through the action he is performing. */
static void run_through(GameState *game, int team, int index, float delta_time)
{
    GamePlayer *player = &game->players[team][index];
    float speed, settle, brake, raw_x, raw_z, step;
    if (game->restart_pending || game->shootout_active || !runs_through(player->action)) return;
    speed = player_speed_now(player);
    if (speed < 0.05f) return;
    if (game->tactical_ai && player->action == GAME_ACT_PICKUP && player->action_time < PICKUP_TOE &&
        game->pickup_team == team && game->pickup_player == index) {       /* up to it: it waits where it lies */
        float stand = game->pickup_running ? CHIP_STAND : PICKUP_STAND;
        float ux = game->ball.x - player->facing_x * stand - player->x, uz = game->ball.z - player->facing_z * stand - player->z;
        float left = sqrtf(ux * ux + uz * uz), go = fminf(left, (game->pickup_running ? fmaxf(speed + 0.4f, PICKUP_RUN) : PICKUP_RUN) * delta_time);
        go = fminf(go, left * delta_time / fmaxf(PICKUP_TOE - player->action_time, delta_time));
        if (game->pickup_running) {     /* never off his stride for it */
            float along = (ux * player->vel_x + uz * player->vel_z) / speed;
            go = clampf(along / fmaxf(PICKUP_TOE - player->action_time, delta_time), speed * CHIP_KEEPS, speed + 0.5f) * delta_time;
            ux = player->vel_x / speed; uz = player->vel_z / speed; left = 1.0f;
        }
        if (left > 1e-4f) { player->x += ux / left * go; player->z += uz / left * go; }
        player->movement = clampf(go / delta_time / PLAYER_SPEED, 0.0f, 1.0f);
        return;
    }
    run_through_speed(player, player->action_time, &settle, &brake);
    if (game->tactical_ai && player->action == GAME_ACT_PICKUP && game->pickup_running && game->pickup_team == team && game->pickup_player == index) {
        settle = speed * CHIP_KEEPS;
        brake = 2.0f;
    }
    step = speed;
    if (step > settle) step = fmaxf(settle, step - brake * delta_time);
    if (player->stumble_time > 0.0f) step *= 0.9f;
    player->movement = clampf(step / PLAYER_SPEED, 0.0f, 1.0f);
    raw_x = player->x + player->vel_x / speed * step * delta_time;
    raw_z = player->z + player->vel_z / speed * step * delta_time;
    player->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    player->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    tactical_observe_boundary_clamp(&player->tactical_observation, raw_x, raw_z, player->x, player->z);
    /* Ground covered with the ball in hand still uses up steps. The whistle waits for the
     * planner: a ball already on its way out of the hands is not an overcarry. */
    if (game->ball_team == team && game->ball_player == index && game->steps_carried < GAME_CARRY_STEPS)
        count_steps(game, step * delta_time);
}

/* Start a kick/hand-pass action; the ball leaves on the contact frame. */
static void queue_release(GameState *game, int team, int index, float dir_x,
                          float dir_z, float speed, float lift, float curve,
                          GameEvent event, int action)
{
    GamePlayer *player = &game->players[team][index];
    float length = sqrtf(dir_x * dir_x + dir_z * dir_z);
    if (length < 0.001f) {
        dir_x = team == 0 ? 1.0f : -1.0f;
        dir_z = 0.0f;
    } else {
        dir_x /= length;
        dir_z /= length;
    }
    player->facing_x = dir_x;
    player->facing_z = dir_z;
    player->release_dx = dir_x;
    player->release_dz = dir_z;
    player->release_speed = speed;
    player->release_lift = lift;
    player->release_curve = curve;
    player->release_event = event;
    player->action = action;
    player->action_time = 0.0f;
    player->action_released = 0;
    player->hand_off = player->dive_at = player->pass_to = player->pass_up = 0;
    if (game_action_contact(action) <= 0.0f) perform_release(game, team, index);
}

static void resolve_strike(GameState *game, int team, int index);

/* Re-aim an assisted pass at the contact frame (late receiver lock). */
static void refresh_late_lock(GameState *game, int index)
{
    int t = game->assist_target;
    GamePlayer *player, *other;
    float dx, dz, d, lead;
    if (t < 0 || t >= GAME_TEAM_SIZE || t == index) return;
    other = &game->players[0][t];
    if (other->off) return;
    player = &game->players[0][index];
    dx = other->x - player->x;
    dz = other->z - player->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 2.0f || d > 72.0f) return;
    lead = fminf(other->movement * PLAYER_SPEED * 0.40f, 4.0f);
    dx += other->facing_x * lead;
    dz += other->facing_z * lead;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.4f) return;
    player->release_dx = player->facing_x = dx / d;
    player->release_dz = player->facing_z = dz / d;
}

/* Where a short, long or wing kick-out is aimed. Must finish past the 40 m arc. */
static void kickout_spot(int team, int plan, float *x, float *z)
{
    gaa_kickout_spot(sport_profile(), team, plan, x, z);
}

/* ---- The ball on the ground with men round it. Tactical AI only. ------------------------------- */
#define FALL_PACE 0.5f              /* a fall takes 2.6 s in all, getting up included */
#define FALL_LIES 0.52f             /* share of it at which he is flat on the grass */
#define SCRAMBLE_NEAR 1.5f          /* metres from the ball: in on it */
#define SCRAMBLE_RIVAL 3.2f         /* metres: an opponent this near will not let a man bend down and lift it */

static int in_scramble(const GameState *game, const GamePlayer *p)
{
    return game->scramble_time > 0.0f && !p->off &&
           distance_squared(p->x, p->z, game->ball.x, game->ball.z) < SCRAMBLE_NEAR * SCRAMBLE_NEAR;
}

#define KICK_TIGHT 5.0f         /* metres: a man this near him is marking him */
#define KICK_FRONT 3.0f         /* and the ball goes this far in front of him */
#define KICK_LEAD 0.6f          /* of his run: he checks to take it */
#define KICK_CHEST 1.3f         /* metres high where he takes it */
/* A computer player's pass, as it is struck: to where the man is going now, not where he was going when he began it. */
static float lift_for(float distance, float speed, float from_h, float cross_height);
static float kick_flight_time(float d);
static float kick_pass_speed(float d);

/* ---- Palming it in. A ball put across the goal by hand for a man coming in at the far post: he goes up and
 * turns it down at goal with an open hand. Allowed, because he never has it (Rule 4.13 is about a man who does). ---- */
#define PALM_OUT 8.5f               /* metres from the goal line, */
#define PALM_WIDE 6.0f              /* and either side of the middle of it */
#define PALM_SPEED 13.5f
#define PALM_REACH 0.80f            /* no further than this */
#define PALM_OFF 1.0f               /* once it has moved on for the tick; further off he uses both hands */
#define PALM_NEAR 0.25f             /* metres from him, along the ground, that he meets it if it is coming that near */
#define CROSS_FROM 24.0f            /* metres out: near enough to put it across */
#define CROSS_WIDE 3.0f             /* and off to the side */
#define CROSS_LONGEST 14.0f
#define CROSS_UP 2.20f              /* metres high where he meets it */
#define CROSS_CLEAR 1.0f            /* metres to the nearest of them */
#define CROSS_SEEN 4.0f             /* chances a second he sees it while it is on */
#define FAR_POST_OUT 6.4f
#define FAR_POST_WIDE 2.6f
static float cross_speed(float d) { return 9.0f + d * 0.35f; }

int game_palms(const GameState *game, int team, int player)
{
    const GamePlayer *p = &game->players[team][player];
    if (game->kick_clean && !game->kick_touched && fabsf(game->kick_origin_x - goal_x_of(team)) >= 45.0f &&
        distance_squared(game->kick_origin_x, game->kick_origin_z, p->x, p->z) >= 20.0f * 20.0f) return 0;      /* a mark if he catches it: a free shot */
    return game->tactical_ai && player != 0 && !p->off && p->jump_time > 0.0f && game->ball_team < 0 && game->ball.in_flight &&
           !game->restart_pending && !game->shootout_active && !game->from_kickout && game->last_release_team == team &&
           !(player == game->last_release_player) && fabsf(goal_x_of(team) - p->x) <= PALM_OUT &&
           fabsf(p->z - GAME_PITCH_WIDTH * 0.5f) <= PALM_WIDE;
}

int game_punches(int player) { return player & 1; }

int game_hand_on_ground_ball_allowed(const GameState *game, int team, int player)
{
    const GamePlayer *p = &game->players[team][player];
    return player == 0 && game_in_small_rectangle(team, p->x, p->z);
}

/* Down and in to the side the keeper is not. */
static void palm_it(GameState *game, int team, int player)
{
    GamePlayer *p = &game->players[team][player];
    const GamePlayer *keeper = &game->players[1 - team][0];
    float mid = GAME_PITCH_WIDTH * 0.5f, side = keeper->z > mid ? -1.0f : 1.0f, gx = goal_x_of(team), dx, dz, d;
    float error = cpu_tune(game, team)->error, target = mid + side * (1.9f + 1.5f * (frand01(game) - 0.35f) * error);
    float high = fmaxf(0.7f + 2.6f * (frand01(game) - 0.3f) * error, 0.25f);
    if (game->ball.height < 1.6f) game->ball.height = 1.6f;
    dx = gx - game->ball.x; dz = target - game->ball.z;
    d = fmaxf(am_hypotf(dx, dz), 0.5f);
    game->ball.velocity_x = dx / d * PALM_SPEED;
    game->ball.velocity_z = dz / d * PALM_SPEED;
    game->ball.velocity_y = (high - game->ball.height) * PALM_SPEED / d + 0.5f * GAME_BALL_GRAVITY * d / PALM_SPEED;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.2f;
    game->last_release_team = game->last_touch_team = game->event_team = team;
    game->last_release_player = player;
    game->release_by_hand = 0;                      /* struck in the air: a goal counts */
    game->kick_clean = 0;
    game->kick_touched = 0;
    game->kick_origin_x = p->x;
    game->kick_origin_z = p->z;
    game->set_play_taker = -1;
    game->cross_to = 0;
    game->square_ball_team = -1;
    game->square_ball_men = men_in_small_rectangle(game, team, player);
    p->palm_time = GAME_PALM_FOLLOWS;
    set_event(game, GAME_EVENT_PALMED);
}

/* A ball led to a man on a run: not past the place he is running to. */
static void no_further_than_his_run(const GamePlayer *m, float *x, float *z)
{
    if (m->dart_time <= 0.0f || distance_squared(m->x, m->z, *x, *z) <= distance_squared(m->x, m->z, m->dart_x, m->dart_z)) return;
    *x = m->dart_x;
    *z = m->dart_z;
}

/* ---- A high ball in a crowd (owner, 2 Jan 2027) -------------------------------------------------------------------
 * No room for a clean catch: he puts a fist to it, on ahead if his side kicked it and back over him if they did not, or to
 * whichever side is clear; or he palms it down to a man of his own who is standing off it. */
#define PUNCH_CROWD 2.3f        /* metres: everybody this near where it drops is in the crowd */
#define PUNCH_MEN 3             /* and with this many others in it nobody gets a clean catch */
#define PUNCH_SEEN 0.85f        /* how often a computer player settles for the hand to it */
#define PUNCH_FAR 11.0f
#define PUNCH_RUNS 8.8f        /* m/s over the ground */
#define DOWN_NEAR 3.0f
#define DOWN_FAR 11.0f
#define DOWN_ROOM 2.6f          /* metres clear he has to be */
#define DOWN_RUNS 9.0f

static int crowd_round(const GameState *game, int team, int player, float x, float z)
{
    int t, i, men = 0;
    for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++)
        men += !(t == team && i == player) && !game->players[t][i].off && distance_squared(game->players[t][i].x, game->players[t][i].z, x, z) < PUNCH_CROWD * PUNCH_CROWD;
    return men;
}

/* A man of his own, off the crowd with room round him; the way he is pointing counts if a person is asking. */
static int man_to_palm_to(const GameState *game, int team, int player, float x, float z, float aim_x, float aim_z)
{
    float best = -1.0e9f;
    int i, j, found = -1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *m = &game->players[team][i];
        float dx = m->x - x, dz = m->z - z, d = am_hypotf(dx, dz), room = 20.0f, score;
        if (i == player || m->off || m->jump_time > 0.0f || d < DOWN_NEAR || d > DOWN_FAR) continue;
        for (j = 0; j < GAME_TEAM_SIZE; j++) {
            const GamePlayer *o = &game->players[1 - team][j];
            if (!o->off) room = fminf(room, am_hypotf(o->x - m->x, o->z - m->z));
        }
        if (room < DOWN_ROOM) continue;
        score = fminf(room, 7.0f) - 0.35f * d + 6.0f * (dx * aim_x + dz * aim_z) / d;
        if (score > best) { best = score; found = i; }
    }
    return found;
}

/* On the way the ball is going, or to the side with more of his own men and fewer of theirs. */
static void way_to_punch(const GameState *game, int team, float x, float z, float *dx, float *dz)
{
    static const float ways[5] = { 0.0f, 0.7f, -0.7f, 1.4f, -1.4f };
    float vx = game->ball.velocity_x, vz = game->ball.velocity_z, v = am_hypotf(vx, vz), best = -1.0e9f, own = goal_x_of(1 - team);
    int k, i;
    if (v < 1.0f) { vx = team == 0 ? 1.0f : -1.0f; vz = 0.0f; v = 1.0f; }
    vx /= v; vz /= v;
    for (k = 0; k < 5; k++) {
        float c = am_cosf(ways[k]), s = am_sinf(ways[k]), ux = vx * c - vz * s, uz = vx * s + vz * c, tx = x + ux * PUNCH_FAR, tz = z + uz * PUNCH_FAR, mine = 30.0f, his = 30.0f, score;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (!game->players[team][i].off) mine = fminf(mine, am_hypotf(game->players[team][i].x - tx, game->players[team][i].z - tz));
            if (!game->players[1 - team][i].off) his = fminf(his, am_hypotf(game->players[1 - team][i].x - tx, game->players[1 - team][i].z - tz));
        }
        score = 0.45f * fminf(his, 12.0f) - 0.8f * mine - 1.4f * fabsf(ways[k]);
        if (tz < 4.0f || tz > GAME_PITCH_WIDTH - 4.0f || tx < 4.0f || tx > GAME_PITCH_LENGTH - 4.0f) score -= 20.0f;
        if (fabsf(tx - own) < 32.0f && fabsf(tx - own) < fabsf(x - own)) score -= 8.0f;      /* not back in front of his own goal */
        if (score > best) { best = score; *dx = ux; *dz = uz; }
    }
}

/* As he goes up: catch, fist or palm? */
static void goes_up_for(GameState *game, int team, int player, float x, float z)
{
    GamePlayer *p = &game->players[team][player];
    int man;
    p->up_for = 0;
    if (player == 0 || fabsf(x - goal_x_of(team)) < 22.0f || crowd_round(game, team, player, x, z) < PUNCH_MEN || frand01(game) >= PUNCH_SEEN) return;
    way_to_punch(game, team, x, z, &p->punch_x, &p->punch_z);
    man = man_to_palm_to(game, team, player, x, z, 0.0f, 0.0f);
    p->up_for = man >= 0 && frand01(game) < 0.6f ? 2 : 1;
    if (p->up_for == 2) {
        float dx = game->players[team][man].x - x, dz = game->players[team][man].z - z, d = fmaxf(am_hypotf(dx, dz), 0.1f);
        p->punch_x = dx / d; p->punch_z = dz / d;
    }
}

/* Three or more up for it and nobody has caught it: now and then one of the others is turned in the air and lands on his
 * back (owner's clip, 2 Jan 2027). The men who keep their feet have the break to themselves. Nobody is to blame for it. */
#define TURNED_NEAR 1.9f
#define TURNED_OFTEN 0.25f
static void one_comes_down_hard(GameState *game, int team, int player)
{
    int t, i, up = 0, who_team = -1, who = -1;
    float most = -1.0f;
    if (!game->tactical_ai) return;
    for (t = 0; t < 2; t++) for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game->players[t][i];
        float d;
        if (p->off || p->jump_time <= 0.0f) continue;
        d = distance_squared(p->x, p->z, game->ball.x, game->ball.z);
        if (d > TURNED_NEAR * TURNED_NEAR) continue;
        up++;
        if ((t == team && i == player) || d <= most) continue;      /* not the man with a hand to it; the one who was reaching furthest */
        most = d; who_team = t; who = i;
    }
    if (up < 3 || who < 0 || frand01(game) >= TURNED_OFTEN * (human_controls(game, who_team, who) ? 0.5f : 1.0f)) return;
    game->players[who_team][who].comes_down = 1;
}

static void hand_to_it(GameState *game, int team, int player)
{
    GamePlayer *p = &game->players[team][player];
    int man = p->up_for == 2 ? man_to_palm_to(game, team, player, p->x, p->z, human_controls(game, team, player) ? p->punch_x : 0.0f, human_controls(game, team, player) ? p->punch_z : 0.0f) : -1;
    float error = cpu_tune(game, team)->error, dx = p->punch_x, dz = p->punch_z, d = am_hypotf(dx, dz), off = (frand01(game) - 0.5f) * 0.5f * error, c = am_cosf(off), s = am_sinf(off), runs = PUNCH_RUNS, up;
    if (game->ball.height < 1.9f) game->ball.height = 1.9f;
    if (d < 0.1f) { way_to_punch(game, team, p->x, p->z, &dx, &dz); d = 1.0f; }
    dx /= d; dz /= d;
    up = 3.3f;
    if (man >= 0) {
        const GamePlayer *m = &game->players[team][man];
        float t;
        dx = m->x - game->ball.x; dz = m->z - game->ball.z;
        d = fmaxf(am_hypotf(dx, dz), 1.0f);
        t = d / DOWN_RUNS;
        dx = m->x + m->vel_x * t - game->ball.x; dz = m->z + m->vel_z * t - game->ball.z;       /* in front of him */
        d = fmaxf(am_hypotf(dx, dz), 1.0f);
        dx /= d; dz /= d;
        runs = DOWN_RUNS;
        t = d / runs;
        up = (1.15f - game->ball.height) / t + 0.5f * GAME_BALL_GRAVITY * t;
        c = am_cosf(off * 0.35f); s = am_sinf(off * 0.35f);
    }
    p->punch_x = dx * c - dz * s;
    p->punch_z = dx * s + dz * c;
    p->punch_down = man >= 0;
    p->punch_time = GAME_PUNCH_FOLLOWS;
    p->up_for = 0;
    game->ball.velocity_x = p->punch_x * runs;
    game->ball.velocity_z = p->punch_z * runs;
    game->ball.velocity_y = up;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.15f;
    if (team == game->last_release_team) game->kick_clean = 0;      /* as for any touch: rule 3.1 */
    game->kick_touched = 1;
    game->release_by_hand = 0;
    game->from_kickout = 0;             /* no mark off a ball that has been played */
    game->kickout_in_progress = 0;
    game->set_play_taker = -1;
    game->cross_to = 0;
    game->square_ball_team = -1;
    game->last_release_team = game->last_touch_team = game->event_team = team;
    game->last_release_player = player;
    set_event(game, man >= 0 ? GAME_EVENT_PALMED_DOWN : GAME_EVENT_PUNCHED);
    one_comes_down_hard(game, team, player);
}

static void aim_at_him_again(GameState *game, int team, int index)
{
    GamePlayer *p = &game->players[team][index];
    const GamePlayer *m = &game->players[team][p->pass_to - 1];
    float x = m->x, z = m->z, d = 0.0f;
    int i;
    if (m->off || p->pass_up || p->pass_to - 1 == index) return;        /* put up into a space for him: he goes to it */
    if (p->action == GAME_ACT_KICK) {
        float space = nearest_defender_distance(game, team, x, z);
        d = am_hypotf(x - p->x, z - p->z);
        x = clampf(m->x + m->vel_x * kick_flight_time(d) * KICK_LEAD, 4.0f, GAME_PITCH_LENGTH - 4.0f);
        z = clampf(m->z + m->vel_z * kick_flight_time(d) * KICK_LEAD, 4.0f, GAME_PITCH_WIDTH - 4.0f);
        no_further_than_his_run(m, &x, &z);
        d = am_hypotf(x - p->x, z - p->z);
        if (d < 10.0f || d > 46.0f) return;
        p->release_dx = (x - p->x) / d;
        p->release_dz = (z - p->z) / d;
        if (space < KICK_TIGHT) d -= KICK_FRONT;        /* a man tight behind him: into the space in front */
        p->release_speed = kick_pass_speed(d);
        p->release_lift = lift_for(d, p->release_speed, 0.28f, KICK_CHEST);
        return;
    }
    for (i = 0; i < 3; i++) {
        d = am_hypotf(x - p->x, z - p->z);
        x = clampf(m->x + m->vel_x * d / (HANDPASS_SPEED + d * 0.45f), 1.5f, GAME_PITCH_LENGTH - 1.5f);
        z = clampf(m->z + m->vel_z * d / (HANDPASS_SPEED + d * 0.45f), 1.5f, GAME_PITCH_WIDTH - 1.5f);
    }
    if (d < 1.5f || d > 17.0f) return;
    p->release_dx = (x - p->x) / d;
    p->release_dz = (z - p->z) / d;
    p->release_speed = HANDPASS_SPEED + d * 0.45f;
    p->release_lift = lift_for(d, p->release_speed, 0.6f, 1.25f);
}

static void update_actions(GameState *game, float delta_time, float *release_flight_dt)
{
    int team, index;
    for (team = 0; team < 2; team++) {
        for (index = 0; index < GAME_TEAM_SIZE; index++) {
            if (game->players[team][index].off) continue;
            GamePlayer *player = &game->players[team][index];
            if (player->tackle_cooldown > 0.0f) player->tackle_cooldown -= delta_time;
            if (player->action == GAME_ACT_NONE) continue;
            player->action_time += delta_time;
            if (player->action == GAME_ACT_DIVE && player->dive_at) {
                stretch_out(player, delta_time);
                if (player->action_time >= (player->dive_step ? STEP_LASTS : STRETCH_LIES)) { player->action = GAME_ACT_NONE; player->dive_at = 0; }
                continue;
            }
            if (game->tactical_ai && player->action == GAME_ACT_KICK && !player->action_released && game->ball_team == team && game->ball_player == index)
                beside_the_kick(game, team, index, delta_time);
            if (player->action == GAME_ACT_FALL && game->tactical_ai) {
                /* He goes down, lies there while they fight over the ball, and has to get up again. */
                player->action_time -= delta_time * (1.0f - FALL_PACE);
                if (game->scramble_time > 0.15f && in_scramble(game, player))
                    player->action_time = fminf(player->action_time, FALL_LIES * game_action_duration(GAME_ACT_FALL));
            }
            if (player_busy(player) && !human_controls(game, team, index))
                run_through(game, team, index, delta_time);
            if ((player->action == GAME_ACT_HOOK || player->action == GAME_ACT_HEAD_HIT) &&
                !player->action_released) {
                float c = game_action_contact(player->action);
                if (player->action_time >= (c > 0.0f ? c : 0.35f)) {
                    player->action_released = 1;
                    resolve_strike(game, team, index);
                }
                continue;
            }
            if (!player->action_released &&
                player->action_time >= game_action_contact(player->action)) {
                if (game->ball_team == team && game->ball_player == index) {
                    float c = game_action_contact(player->action);
                    if (team == 0 && game->assist_target >= 0 &&
                        (player->action == GAME_ACT_HANDPASS || player->action == GAME_ACT_KICK))
                        refresh_late_lock(game, index);
                    else if (game->tactical_ai && player->pass_to && !human_controls(game, team, index))
                        aim_at_him_again(game, team, index);
                    perform_release(game, team, index);
                    if (release_flight_dt && c > 0.0f) {
                        float rem = player->action_time - c;
                        if (rem < 0.0f) rem = 0.0f;
                        if (rem > delta_time) rem = delta_time;
                        *release_flight_dt = rem;
                    }
                } else
                    player->action_released = 1;   /* lost the ball first */
            }
            if (player->action_time >= game_action_duration(player->action))
                player->action = GAME_ACT_NONE;
        }
    }
}

/* Vertical launch that makes the kick cross `distance` metres away at
 * `cross_height`.
 *
 * #781 S2: this used to be the closed form `(h - h0 + g t^2 / 2) / t` with
 * `t = d / v`, which assumes the ball keeps its release speed all the way. Once
 * the shipped ball had drag that assumption cost the AI a point attempt - the
 * shot that used to sail over the bar arrived under it - so the aim now solves
 * against the model the ball actually flies in (sports_ball_launch_speed_for).
 *
 * The solve costs about 50 us; the AI asks the same question on consecutive
 * frames while a carrier holds the ball, so the last four answers are kept. The
 * key includes a generation counter bumped whenever the parameters are reloaded,
 * because a tuned ball changes every answer. */
#define LIFT_MEMO 4
static float lift_for(float distance, float speed, float from_h, float cross_height)
{
    static struct LiftMemo {
        float distance, speed, from_h, cross_height, lift;
        unsigned generation;
        int valid;
    } memo[LIFT_MEMO];
    static int next;
    const SportsBallParams *params = game_ball_params();
    int i;

    for (i = 0; i < LIFT_MEMO; i++) {
        if (memo[i].valid && memo[i].generation == game_ball_params_generation &&
            memo[i].distance == distance && memo[i].speed == speed &&
            memo[i].from_h == from_h && memo[i].cross_height == cross_height)
            return memo[i].lift;
    }

    {
        float lift = sports_ball_launch_speed_for(params, fmaxf(distance, 1.0f),
                                                  fmaxf(speed, 1.0f), from_h, cross_height,
                                                  SPORTS_BALL_SURFACE_GRASS);
        if (lift <= 0.0f) {
            /* Out of reach at this speed. Release the vacuum loft anyway: the ball
             * lands short, which is the honest result of asking for a distance the
             * kick cannot cover, and the AI's distance gates are tuned to keep
             * those asks rare. */
            float t = fmaxf(distance, 1.0f) / fmaxf(speed, 1.0f);
            lift = (cross_height - from_h + 0.5f * GAME_BALL_GRAVITY * t * t) / t;
        }
        memo[next].distance = distance;
        memo[next].speed = speed;
        memo[next].from_h = from_h;
        memo[next].cross_height = cross_height;
        memo[next].lift = lift;
        memo[next].generation = game_ball_params_generation;
        memo[next].valid = 1;
        next = (next + 1) % LIFT_MEMO;
        return lift;
    }
}

/* How much of the wind the ball takes, up where it is. */
static float wind_hold(float height)
{
    return 0.22f * clampf((height - 1.2f) / 6.0f, 0.25f, 1.4f);
}

/* ---- Curl. Struck round with the instep, the ball comes back across: right to left off the right boot, left to right
 * off the left. The outside of the boot sends it the other way. A free-taker starts it outside where he wants it, and
 * allows for the wind, though never for quite all of it. */
#define CURL_FREE 0.60f             /* 1 is as much as the ball will take */
#define CURL_HOOK 0.50f
#define CURL_OUTSIDE 0.34f
#define CURL_SHOT 0.22f
#define WIND_READ 0.80f             /* he reads this much of the wind */

/* Where a kick from here crosses the goal line: how far across, and how high. Returns 0 if it never gets there. */
static int kick_crosses(const GameState *game, float x, float z, float dir_x, float dir_z, float speed, float lift, float curve,
                        float wind, float goal_x, float *at_z, float *at_h)
{
    const SportsBallParams *bp = game_ball_params();
    const float dt = 1.0f / 60.0f;
    SportsBallState b;
    int i;
    memset(&b, 0, sizeof b);
    b.x = x + dir_x * 0.6f; b.z = z + dir_z * 0.6f; b.y = GAME_BALL_REST + 0.17f;
    b.vx = dir_x * speed; b.vz = dir_z * speed; b.vy = lift;
    b.spin = curve;
    b.in_flight = 1;
    for (i = 0; i < 300; i++) {
        float was_x = b.x, was_z = b.z, was_y = b.y;
        if (b.y > 1.2f) {
            b.vx += game->wind_x * wind * wind_hold(b.y) * dt;
            b.vz += game->wind_z * wind * wind_hold(b.y) * dt;
        }
        sports_ball_step(&b, bp, SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);
        if ((was_x - goal_x) * (b.x - goal_x) <= 0.0f && fabsf(b.x - was_x) > 1e-5f) {
            float u = (goal_x - was_x) / (b.x - was_x);
            *at_z = was_z + (b.z - was_z) * u;
            *at_h = was_y + (b.y - was_y) * u;
            return 1;
        }
        if (!b.in_flight) return 0;
    }
    return 0;
}

/* Turn a straight aim at (goal_x, want_z) into the one that gets there with this curl on it and this much wind allowed
 * for. `aim_z` is where on the goal line he starts it at. */
static float curl_aim(const GameState *game, float x, float z, float goal_x, float want_z, float speed, float *lift, float curve, float wind)
{
    float aim = want_z, level = 0.0f;
    int i;
    for (i = 0; i < 5; i++) {
        float dx = goal_x - x, dz = aim - z, l = sqrtf(dx * dx + dz * dz), at_z, at_h;
        if (l < 1.0f || !kick_crosses(game, x, z, dx / l, dz / l, speed, *lift, curve, wind, goal_x, &at_z, &at_h)) break;
        if (i == 0 && !kick_crosses(game, x, z, dx / l, dz / l, speed, *lift, 0.0f, 0.0f, goal_x, &level, &level)) break;
        aim = clampf(aim + (want_z - at_z), want_z - 14.0f, want_z + 14.0f);
        if (i == 0 && at_h < level) *lift += clampf((level - at_h) * speed / l, 0.0f, 2.0f);       /* into the wind: get it up more */
    }
    return aim;
}

int game_shot_at_keeper(const GameState *game, int team, float *time, float *at_z, float *at_height)
{
    const SportsBallParams *bp = game_ball_params();
    const GamePlayer *keeper = &game->players[team][0];
    const float dt = 1.0f / 60.0f, goal_x = goal_x_of(1 - team), dir = team == 0 ? -1.0f : 1.0f;
    SportsBallState b;
    int i, there = 0;
    if (!game->ball.in_flight || game->ball_team >= 0 || keeper->off || game->ball.velocity_x * dir < 4.0f ||
        fabsf(game->ball.x - goal_x) > 48.0f || (keeper->x - game->ball.x) * dir <= 0.0f) return 0;
    memset(&b, 0, sizeof b);
    b.x = game->ball.x; b.y = game->ball.height; b.z = game->ball.z;
    b.vx = game->ball.velocity_x; b.vy = game->ball.velocity_y; b.vz = game->ball.velocity_z;
    b.spin = game->ball.curve;
    b.in_flight = 1;
    for (i = 0; i < 150; i++) {
        float was_x = b.x, was_y = b.y, was_z = b.z;
        if (game->wind_enabled && b.y > 1.2f) {
            b.vx += game->wind_x * wind_hold(b.y) * dt;
            b.vz += game->wind_z * wind_hold(b.y) * dt;
        }
        sports_ball_step(&b, bp, SPORTS_BALL_SURFACE_GRASS, dt, 0.5f);
        if (!there && (b.x - keeper->x) * dir >= 0.0f) {
            float u = fabsf(b.x - was_x) > 1e-5f ? (keeper->x - was_x) / (b.x - was_x) : 0.0f;
            *time = ((float)i + u) * dt;
            *at_z = was_z + (b.z - was_z) * u;
            *at_height = was_y + (b.y - was_y) * u;
            there = 1;
        }
        if ((b.x - goal_x) * dir >= 0.0f)
            return there && b.y < GAME_CROSSBAR_HEIGHT + 0.10f && fabsf(b.z - GAME_PITCH_WIDTH * 0.5f) < GAME_GOAL_WIDTH * 0.5f + 0.25f;
        if (b.vx * dir < 1.0f) return 0;
    }
    return 0;
}

/* ------------------------------------------------------------------------
 * Restarts: kick-outs, frees, sidelines, 45s, penalties, throw-in
 * ---------------------------------------------------------------------- */
static float player_speed_now(const GamePlayer *player);
static int nearest_player_of(const GameState *game, int team, float x, float z, int skip_keeper);
#define KO_RUN 9.0f                 /* metres he can still cover while it is on its way */
#define KO_IN_FRONT 0.8f            /* a contested kick-out is dropped this far on the kicker's side of his man */
static int ko_applies(const GameState *game, int team);
static int ko_ready(const GameState *game, int team);
static int ko_target(const GameState *game, int team);
static void ko_place(int team, int player, float *x, float *z);
static int half_can_spare(const GameState *game, int team, int player, float x);

/* Kick-outs: everybody but the kicker is out past the 20 m line until the ball is kicked, and the 13 m ring
 * round the ball keeps them out of the D. Metres from the kicking side's goal line. */
#define KICKOUT_LINE_CLEAR (GAME_KICKOUT_LINE + 0.8f)

static float kickout_depth(int kicking_team, float x)
{
    return kicking_team == 0 ? x : GAME_PITCH_LENGTH - x;
}

static void clear_radius(GameState *game, int kicker_team, int kicker,
                         float cx, float cz, float radius)
{
    int team, player;
    const GaaSportProfile *profile = sport_profile();
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            float nx, nz, px, pz;
            int pushed;
            GamePlayer *member;
            if (game->players[team][player].off) continue;
            member = &game->players[team][player];
            if (team == kicker_team && player == kicker) continue;
            if (team != kicker_team && player == game_stands_in(game)) continue;
            if (game->restart_type == GAME_RESTART_PENALTY && player == 0 &&
                team != kicker_team) continue;        /* keeper stays on the line */
            /* (left out of the legacy planner, which only the baseline traces run) */
            if (game->tactical_ai && game->restart_type == GAME_RESTART_KICKOUT &&
                kickout_depth(kicker_team, member->x) < KICKOUT_LINE_CLEAR) {
                /* straight out over the line, and out in front of the ring if he was behind the ball */
                float off = fminf(fabsf(member->z - cz), radius), depth;
                depth = fmaxf(KICKOUT_LINE_CLEAR, GAME_KICKOUT_LINE + 0.05f + sqrtf(radius * radius - off * off));
                member->x = kicker_team == 0 ? depth : GAME_PITCH_LENGTH - depth;
                tactical_observe_physics(&member->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
            }
            px = member->x;
            pz = member->z;
            nx = px;
            nz = pz;
            pushed = gaa_clearance_push(profile, cx, cz, px, pz, radius, &nx, &nz);
#ifdef GA_AI_CHASER_PROBE
            ga_ai_clearance_observe(game, team, player, cx, cz, px, pz,
                                    radius, pushed, nx, nz);
#endif
            if (pushed) {
                float in = radius * radius - distance_squared(nx, nz, cx, cz);
                if (in > 0.0f) {        /* his back to the end line or the side line: along it until he is far enough */
                    float dz = nz - cz, along = sqrtf(fmaxf((radius + 0.2f) * (radius + 0.2f) - dz * dz, 0.0f));
                    nx = cx + (goal_x_of(1 - team) > cx ? along : -along);
                    if (nx < 1.0f || nx > GAME_PITCH_LENGTH - 1.0f) nx = 2.0f * cx - nx;
                }
                member->x = nx;
                member->z = nz;
                tactical_observe_physics(&member->tactical_observation,
                                         TACTICAL_PHYSICS_RESTART_PLACEMENT);
            }
        }
    }
}

static void enforce_penalty_positions(GameState *game)
{
    int kicker_team = game->ball_team;
    float gx = goal_x_of(kicker_team);
    int team, player;
    const GaaSportProfile *profile = sport_profile();
    if (kicker_team < 0) return;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            GamePlayer *member;
            if (game->players[team][player].off) continue;
            member = &game->players[team][player];
            if (team == kicker_team && player == game->ball_player) continue;
            if (team != kicker_team && player == 0) {
                gaa_penalty_keeper_pose(profile, kicker_team, gx,
                                        game->penalty_keeper_rush, member->x, game->keeper_guess,
                                        &member->x, &member->z, &member->facing_x, &member->facing_z);
                tactical_observe_physics(&member->tactical_observation,
                                         TACTICAL_PHYSICS_RESTART_PLACEMENT);
                continue;
            }
            if (fabsf(member->x - gx) < profile->penalty_hold_depth) {
                member->x = gaa_penalty_hold_line_x(kicker_team, gx, profile->penalty_hold_depth);
                tactical_observe_physics(&member->tactical_observation,
                                         TACTICAL_PHYSICS_RESTART_PLACEMENT);
            }
            {   /* and 13 m from the ball, which is what the arc in front of the 20 m line is for (Rule 2.4) */
                float spot = gaa_penalty_spot_x(profile, kicker_team), dz = member->z - GAME_PITCH_WIDTH * 0.5f;
                float room = GAME_KICKOUT_ARC_RADIUS + 0.1f;
                if (fabsf(dz) < room) {
                    float out = sqrtf(room * room - dz * dz);
                    if (fabsf(member->x - spot) < out) member->x = spot + (kicker_team == 0 ? -out : out);
                }
            }
        }
    }
}

/* #1052: nobody appears at a restart. In a watched or CPU-run match the ball is dead on its spot while
 * the taker runs to it and everyone else moves out of the way at a jog. If something keeps them, the
 * old instant placement ends the wait, so a restart always happens and the distances always hold. */
#define RESTART_WAIT_MAX 6.0f
#define RESTART_WAIT_GRACE 0.8f     /* s more for a taker who is almost at the ball */
#define RESTART_WALK_MIN 0.5f       /* closer than this he is already there */

static int staged_restart(const GameState *game)
{
    return game->tactical_ai && !game->shootout_active && game->restart_type != GAME_RESTART_THROW_IN;
}

static int restart_walking(const GameState *game)
{
    return game->restart_pending && game->restart_walk_team >= 0;
}

int game_restart_team(const GameState *game)
{
    if (!game->restart_pending) return -1;
    return restart_walking(game) ? game->restart_walk_team : game->ball_team;
}

/* Keep a player out of the ring round the ball without a hard shove: inside it he jogs straight out,
 * near it he runs round instead of through. Returns how far inside he still is. */
static float keep_out_of_ring(GameState *game, int team, GamePlayer *m, float x, float z, float radius, float jog)
{
    float rx = m->last_x - x, rz = m->last_z - z, vx = m->x - m->last_x, vz = m->z - m->last_z;
    float d = sqrtf(rx * rx + rz * rz), out, round, side, in_most, nx, nz, cx, cz;
    if (d >= radius + 4.0f || game->tick_seconds <= 0.0f) return 0.0f;
    if (d < 0.05f) { rx = goal_x_of(team) > x ? -1.0f : 1.0f; rz = 0.0f; d = 1.0f; }
    else { rx /= d; rz /= d; }
    out = vx * rx + vz * rz;
    round = -vx * rz + vz * rx;
    side = round > 1e-4f ? 1.0f : round < -1e-4f ? -1.0f : gaa_lateral_offset(team, 1.0f) * rx >= 0.0f ? 1.0f : -1.0f;
    if (d < radius + 0.2f) { if (out < jog) out = jog; }
    else {
        in_most = sqrtf(2.0f * 5.0f * (d - radius - 0.2f)) * game->tick_seconds;
        if (out < -in_most) {       /* spend the rest of the stride going round */
            float speed = sqrtf(out * out + round * round);
            out = -in_most;
            round = side * sqrtf(fmaxf(speed * speed - out * out, 0.0f));
        }
    }
    nx = m->last_x + rx * out - rz * round;
    nz = m->last_z + rz * out + rx * round;
    cx = clampf(nx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    cz = clampf(nz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    if (d < radius && (cx != nx || cz != nz)) {     /* his back to the line: along it, away from the ball */
        float away = cz != nz ? rx : rz;
        float step = (fabsf(away) > 0.02f ? (away > 0.0f ? 1.0f : -1.0f) : gaa_lateral_offset(team, 1.0f)) * jog;
        cx = cz != nz ? clampf(m->last_x + step, 1.0f, GAME_PITCH_LENGTH - 1.0f) : cx;
        cz = cz != nz ? cz : clampf(m->last_z + step, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    }
    m->x = cx;
    m->z = cz;
    tactical_observe_physics(&m->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
    return fmaxf(radius - sqrtf(distance_squared(m->x, m->z, x, z)), 0.0f);
}

/* Run a man out over the 20 m line for a kick-out, wide of the ball. Returns how far he still has to go. */
static float out_past_the_line(const GameState *game, int team, GamePlayer *m, float ball_z, float run)
{
    float depth = kickout_depth(team, m->last_x), off = m->last_z - ball_z, dir = team == 0 ? 1.0f : -1.0f;
    float side = off > 0.0f ? 1.0f : -1.0f;
    /* dead behind the ball neither side is nearer: straight on past it */
    float wide = fabsf(off) < 0.05f ? 0.0f : fmaxf(GAME_KICKOUT_ARC_RADIUS + 0.6f - fabsf(off), 0.0f), step = fminf(player_speed_now(m) * game->tick_seconds + RUN_ACCEL * game->tick_seconds * game->tick_seconds, run);
    if (depth >= KICKOUT_LINE_CLEAR) return 0.0f;
    {       /* straight for where the ring meets the line */
        float go = KICKOUT_LINE_CLEAR - depth, l = sqrtf(go * go + wide * wide), by = fminf(step / l, 1.0f);
        m->x = m->last_x + dir * go * by;
        m->z = m->last_z + side * wide * by;
    }
    {
        float dx = m->x - m->last_x, dz = m->z - m->last_z, d = sqrtf(dx * dx + dz * dz);
        if (d > 0.001f) { m->facing_x = dx / d; m->facing_z = dz / d; }
        m->movement = clampf(d / fmaxf(AI_SPEED * game->tick_seconds, 1e-4f), 0.0f, 1.0f);
    }
    tactical_observe_physics(&m->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
    return KICKOUT_LINE_CLEAR - kickout_depth(team, m->x) + wide;
}

/* ---- A man who has not gone back from a free. Now and again, out the field, the nearest opponent stands in a few metres
 * off and the kick is taken with him there. If it comes off him the free is brought forward 50 m. */
#define TOO_CLOSE_SHARE 10u         /* of a hundred such frees */
#define TOO_CLOSE_STANDS 4.6f       /* metres off the ball */
#define TOO_CLOSE_WHISTLE 0.9f
static void place_restart(GameState *game, int team, int kicker, float x, float z, int restart_type);
int game_stands_in(const GameState *game) { return game->tactical_ai && game->too_close ? game->too_close - 1 : -1; }
static void who_stands_in(GameState *game, int team, float x, float z)
{
    unsigned h = (unsigned)(x * 97.0f) * 2654435761u ^ (unsigned)(fabsf(z - GAME_PITCH_WIDTH * 0.5f) * 131.0f) * 2246822519u;
    float best = 9.0f;
    int i;
    game->too_close = 0;
    game->too_close_call = 0.0f;
    h ^= h >> 15; h *= 3266489917u; h ^= h >> 16;
    if (!game->tactical_ai || game->shootout_active || game_distance_to_goal(team, x, z) < 50.0f || h % 100u >= TOO_CLOSE_SHARE) return;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[1 - team][i];
        float d = am_hypotf(o->x - x, o->z - z);
        if (o->off || human_controls(game, 1 - team, i) || d >= best) continue;
        best = d;
        game->too_close = i + 1;
    }
}
/* He gets himself between the ball and where the taker is looking, and stands there. */
static void stand_in(GameState *game, float delta_time)
{
    int team = game_restart_team(game), i = game_stands_in(game);
    const GamePlayer *k;
    GamePlayer *o;
    float fx, fz, l, tx, tz, d, step;
    if (i < 0 || team < 0 || !game->restart_pending || game->restart_type != GAME_RESTART_FREE) return;
    o = &game->players[1 - team][i];
    if (o->off) { game->too_close = 0; return; }
    k = game->ball_team >= 0 ? &game->players[team][game->ball_player] : NULL;
    fx = k ? k->facing_x : team == 0 ? 1.0f : -1.0f; fz = k ? k->facing_z : 0.0f;
    if (k && k->action == GAME_ACT_FREE_KICK) { fx = k->release_dx; fz = k->release_dz; }
    l = fmaxf(am_hypotf(fx, fz), 0.1f);
    tx = game->ball.x + fx / l * TOO_CLOSE_STANDS - o->last_x;
    tz = game->ball.z + fz / l * TOO_CLOSE_STANDS - o->last_z;
    d = am_hypotf(tx, tz);
    step = fminf(d, (k ? 2.4f : AI_JOG_SPEED) * delta_time);
    o->x = o->last_x + (d > 0.01f ? tx / d * step : 0.0f);
    o->z = o->last_z + (d > 0.01f ? tz / d * step : 0.0f);
    o->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
    fx = game->ball.x - o->x; fz = game->ball.z - o->z;
    l = fmaxf(am_hypotf(fx, fz), 0.1f);
    o->facing_x = fx / l; o->facing_z = fz / l;
}
/* The kick is in the air: does it come off him? And then the whistle. */
static void off_the_man_standing_in(GameState *game, float delta_time)
{
    int i = game_stands_in(game), team = game->last_release_team;
    const GamePlayer *o;
    float x, z, along, wide, speed;
    if (i < 0 || game->restart_pending) return;
    if (game->too_close_call > 0.0f) {
        game->too_close_call -= delta_time;
        if (game->too_close_call > 0.0f) return;
        x = gaa_dissent_advance_x(team, game->kick_origin_x);
        z = game->kick_origin_z;
        i = nearest_player_of(game, team, x, z, 1);
        game->too_close = 0;
        place_restart(game, team, i, x, z, GAME_RESTART_FREE);
        game->too_close = 0;            /* they go back this time */
        game->event_team = team;
        set_event(game, GAME_EVENT_TOO_CLOSE);
        return;
    }
    o = &game->players[1 - team][i];
    speed = am_hypotf(game->ball.velocity_x, game->ball.velocity_z);
    if (!game->ball.in_flight || game->ball_team >= 0 || speed < 6.0f || o->off) { game->too_close = 0; return; }
    x = o->x - game->ball.x; z = o->z - game->ball.z;
    along = (x * game->ball.velocity_x + z * game->ball.velocity_z) / speed;
    wide = fabsf(x * game->ball.velocity_z - z * game->ball.velocity_x) / speed;
    if (along < -0.5f) { game->too_close = 0; return; }        /* past him */
    if (along > 0.45f + speed * delta_time || wide > 0.60f || game->ball.height > 2.45f) return;
    game->ball.velocity_x *= -0.16f;
    game->ball.velocity_z *= -0.16f;
    game->ball.velocity_x += game->ball.velocity_z * 0.8f;
    game->ball.velocity_y = 1.0f;
    game->ball.curve = 0.0f;
    game->pickup_delay = TOO_CLOSE_WHISTLE + 0.1f;
    game->kick_touched = 1;
    game->kick_clean = 0;
    game->last_touch_team = 1 - team;
    game->too_close_call = TOO_CLOSE_WHISTLE;
    game->event_team = 1 - team;
    set_event(game, GAME_EVENT_KICK_BLOCKED);
}
/* Everyone the rules move for this restart, `most` metres this tick. Returns the longest way still to go. */
static float make_room(GameState *game, int team, int kicker, float x, float z, float most)
{
    int holder_team = game->ball_team, holder = game->ball_player, t, p;
    float left = 0.0f;
    game->ball_team = team;
    game->ball_player = kicker;
    if (game->restart_type == GAME_RESTART_PENALTY) {
        enforce_penalty_positions(game);
        for (t = 0; t < 2; t++)
            for (p = 0; p < GAME_TEAM_SIZE; p++) {
                GamePlayer *m = &game->players[t][p];
                float dx = m->x - m->last_x, dz = m->z - m->last_z, d = sqrtf(dx * dx + dz * dz);
                if (m->off || (t == team && p == kicker) || d <= most) continue;
                m->x = m->last_x + dx / d * most;
                m->z = m->last_z + dz / d * most;
                left = fmaxf(left, d - most);
            }
    } else {
        for (t = 0; t < 2; t++)
            for (p = 0; p < GAME_TEAM_SIZE; p++) {
                GamePlayer *m = &game->players[t][p];
                if (m->off || (t == team && p == kicker) || (t != team && p == game_stands_in(game))) continue;
                if (game->restart_type == GAME_RESTART_KICKOUT && kickout_depth(team, m->last_x) < KICKOUT_LINE_CLEAR) {
                    left = fmaxf(left, out_past_the_line(game, team, m, z, RESTART_RUN_SPEED * game->tick_seconds));
                    continue;
                }
                left = fmaxf(left, keep_out_of_ring(game, t, m, x, z, GAME_KICKOUT_ARC_RADIUS, most));
                if (game->restart_type == GAME_RESTART_KICKOUT && kickout_depth(team, m->x) < KICKOUT_LINE_CLEAR)
                    m->x = team == 0 ? KICKOUT_LINE_CLEAR : GAME_PITCH_LENGTH - KICKOUT_LINE_CLEAR;    /* and nobody drifts back in */
            }
    }
    game->ball_team = holder_team;
    game->ball_player = holder;
    return left;
}

static void hand_over_restart(GameState *game, int team, int kicker, float x, float z)
{
    GamePlayer *member = &game->players[team][kicker];
    member->x = x;
    member->z = z;
    member->facing_x = game->restart_walk_facing;
    member->facing_z = 0.0f;
    member->movement = 0.0f;
    game->restart_walk_team = game->restart_walk_player = -1;
    game->ball_team = team;
    game->ball_player = kicker;
    game->prev_ball_team = team;
    game->prev_ball_player = kicker;
    game->ball.height = game->restart_type == GAME_RESTART_PENALTY ? GAME_BALL_REST : 1.05f;
    if (team == 0 && game->human_team[0]) game_select_player(game, kicker);
    else if (team == 1 && game->human_team[1]) game->team_selected[1] = kicker;
    sync_selected_player(game);
}

/* One tick of getting ready for a restart. */
static void prepare_restart(GameState *game, float delta_time)
{
    int team = game->ball_team, kicker = game->ball_player, late;
    if (!staged_restart(game)) return;
    game->restart_wait += delta_time;
    /* a man caught deep in the corner has further to come out for a kick-out */
    late = game->restart_wait >= RESTART_WAIT_MAX + (game->restart_type == GAME_RESTART_KICKOUT ? 1.8f : 0.0f);
    if (restart_walking(game)) {
        GamePlayer *m;
        float dx, dz, d, step;
        team = game->restart_walk_team;
        kicker = game->restart_walk_player;
        m = &game->players[team][kicker];
        if (m->off) {       /* carded on the way: the next man takes it */
            game->restart_walk_player = kicker = nearest_player_of(game, team, game->ball.x, game->ball.z, 1);
            m = &game->players[team][kicker];
        }
        dx = game->ball.x - m->x;
        dz = game->ball.z - m->z;
        d = sqrtf(dx * dx + dz * dz);
        step = fminf(player_speed_now(m) + RUN_ACCEL * delta_time,
                     game->restart_wait > RESTART_WAIT_MAX - 1.0f ? RESTART_RUN_SPEED :      /* late: no easing up */
                     game_arrive_speed(game, RESTART_RUN_SPEED, d)) * delta_time;
        /* Nearly there when time is up: let him finish the run rather than skip the last few metres. */
        if (d <= 0.25f || step >= d || game->restart_wait >= RESTART_WAIT_MAX + (d < 6.0f ? RESTART_WAIT_GRACE : 0.0f)) hand_over_restart(game, team, kicker, game->ball.x, game->ball.z);
        else {
            m->facing_x = dx / d;
            m->facing_z = dz / d;
            m->x += m->facing_x * step;
            m->z += m->facing_z * step;
            m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
        }
        tactical_observe_physics(&m->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
    }
    if (team < 0 || kicker < 0) return;
    stand_in(game, delta_time);
    game->restart_clear = make_room(game, team, kicker, game->ball.x, game->ball.z, AI_JOG_SPEED * delta_time) < 0.2f;
    if (late && !game->restart_clear) {
        if (game->restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
        clear_radius(game, team, kicker, game->ball.x, game->ball.z, GAME_KICKOUT_ARC_RADIUS);
        game->restart_clear = 1;
    }
}

static void place_restart(GameState *game, int team, int kicker, float x,
                          float z, int restart_type)
{
    GamePlayer *member = &game->players[team][kicker];
    int t, p;
    int walk = game->tactical_ai && !game->shootout_active && restart_type != GAME_RESTART_THROW_IN;
    game->restart_wait = 0.0f;
    game->restart_clear = !walk;
    game->too_close = 0;
    game->too_close_call = 0.0f;
    if (walk && restart_type == GAME_RESTART_FREE) who_stands_in(game, team, x, z);
    game->restart_walk_team = game->restart_walk_player = -1;
    game->restart_walk_facing = team == 0 ? 1.0f : -1.0f;
    for (t = 0; t < 2; t++)
        for (p = 0; p < GAME_TEAM_SIZE; p++) {
            if (game->players[t][p].off) continue;
            game->players[t][p].action = GAME_ACT_NONE;
            game->players[t][p].jump_time = 0.0f;
        }
    if (walk && distance_squared(member->x, member->z, x, z) > RESTART_WALK_MIN * RESTART_WALK_MIN) {
        game->restart_walk_team = team;
        game->restart_walk_player = kicker;
    } else {
        member->x = x;
        member->z = z;
        member->facing_x = team == 0 ? 1.0f : -1.0f;
        member->facing_z = 0.0f;
        member->movement = 0.0f;
        tactical_observe_physics(&member->tactical_observation,
                                 TACTICAL_PHYSICS_RESTART_PLACEMENT);
    }
    game->ball_team = game->restart_walk_team >= 0 ? -1 : team;
    game->ball_player = game->restart_walk_team >= 0 ? -1 : kicker;
    game->ball.x = x;
    game->ball.z = z;
    game->ball.height = restart_type == GAME_RESTART_PENALTY || game->restart_walk_team >= 0 ? GAME_BALL_REST : 1.05f;
    game->ball.velocity_x = game->ball.velocity_z = game->ball.velocity_y = 0.0f;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 0;
    game->ball.tumble = 0.0f;
    game->pickup_delay = 0.0f;
    game->pickup_team = game->pickup_player = -1;
    game->last_touch_team = team;
    game->restart_pending = 1;
    game->restart_type = restart_type;
    game->mark_play_on = 0;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
    game->from_kickout = 0;
    game->restart_time = 0.0f;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->penalty_active = 0;
    game->penalty_keeper_rush = 0;
    game->advantage_team = -1;
    game->advantage_time = 0.0f;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->last_was_bounce = 0;
    game->prev_ball_team = team;
    game->prev_ball_player = kicker;
    if (!walk) {
        if (restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
        clear_radius(game, team, kicker, x, z, GAME_KICKOUT_ARC_RADIUS);
    }
    if (team == 0 && game->human_team[0]) game_select_player(game, kicker);
    else if (team == 1 && game->human_team[1]) game->team_selected[1] = kicker;
    sync_selected_player(game);
}

static int nearest_player_of(const GameState *game, int team, float x, float z,
                             int skip_keeper)
{
    int player, best = -1;
    float best_distance = 1000000.0f;
    for (player = skip_keeper ? 1 : 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[team][player].off) continue;
        float d = distance_squared(game->players[team][player].x,
                                   game->players[team][player].z, x, z);
        if (d < best_distance) { best_distance = d; best = player; }
    }
    return best >= 0 ? best : 0;
}

static void start_kickout(GameState *game, int team)
{
    /* 2025/26: kick-out from the 20m line; players 13m away; must pass the 40m arc. */
    float x, z;
    gaa_kickout_origin(sport_profile(), team, &x, &z);
    game->event_team = team;
    place_restart(game, team, 0, x, z, GAME_RESTART_KICKOUT);
    game->kickout_to = game->tactical_ai ? 1 + (int)(frand01(game) * 11999.0f) : 0;
}

static void award_penalty(GameState *game, int team)
{
    float x = gaa_penalty_spot_x(sport_profile(), team);
    int kicker = nearest_player_of(game, team, x, GAME_PITCH_WIDTH * 0.5f, 1);
    game->event_team = team;
    game->restart_type = GAME_RESTART_PENALTY;
    place_restart(game, team, kicker, x, GAME_PITCH_WIDTH * 0.5f, GAME_RESTART_PENALTY);
    set_event(game, GAME_EVENT_PENALTY);
}

/* Who takes a free that can be pointed: from the right of the posts a left-footed man, from the left a
 * right-footed one, so the ball curls in. In front of the posts, or too far out, whoever is nearest. */
#define FREE_FROM 47.0f             /* metres from goal */
#define FREE_WIDE 5.0f              /* metres to the side before the foot matters */
#define FREE_FETCH 42.0f            /* metres a taker will come */
static int free_taker(const GameState *game, int team, float x, float z)
{
    float off = (z - GAME_PITCH_WIDTH * 0.5f) * (team == 0 ? 1.0f : -1.0f), best = FREE_FETCH * FREE_FETCH;
    int player, who = -1, left = off > 0.0f;
    if (!game->tactical_ai || game->human_team[team] || game_distance_to_goal(team, x, z) > FREE_FROM || fabsf(off) < FREE_WIDE)
        return nearest_player_of(game, team, x, z, 1);
    for (player = 4; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *m = &game->players[team][player];
        float d = distance_squared(m->x, m->z, x, z);
        if (m->off || game_left_footed(player) != left || d >= best) continue;
        best = d;
        who = player;
    }
    return who >= 0 ? who : nearest_player_of(game, team, x, z, 1);
}

/* Free kick to `team` where the foul happened. */
static void award_free(GameState *game, int team, float x, float z, GameEvent event)
{
    int kicker;
    float line = goal_x_of(team);
    x = clampf(x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    z = clampf(z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    /* Rule 2.2 (i), (ii): a technical foul by a defender near his own goal. In the small rectangle it is a penalty,
     * in the large one a free in front of the posts on the 13 m line, wide of it one on the 13 m line opposite. */
    if (fabsf(x - line) < 13.0f) {
        if (game_in_small_rectangle(1 - team, x, z) && event != GAME_EVENT_BACK_PASS) {
            game->fouls++;
            award_penalty(game, team);
            return;
        }
        if (in_large_rectangle(1 - team, x, z)) z = GAME_PITCH_WIDTH * 0.5f;
        x = line + (team == 0 ? -13.0f : 13.0f);
    }
    kicker = free_taker(game, team, x, z);
    game->fouls++;
    game->event_team = team;
    place_restart(game, team, kicker, x, z, GAME_RESTART_FREE);
    set_event(game, event);
}



/* ------------------------------------------------------------------------
 * v3 discipline (GAA Official Guide 2026): cards, sin bin, marks, dissent,
 * goalkeeper back-pass rule.
 * ---------------------------------------------------------------------- */
int game_goal_chance_zone(int attacking_team, float x, float z)
{
    return gaa_goal_chance_zone(attacking_team, x, z);
}

int game_players_on(const GameState *game, int team)
{
    int i, n = 0;
    for (i = 0; i < GAME_TEAM_SIZE; i++) if (!game->players[team][i].off) n++;
    return n;
}

static void issue_card(GameState *game, int team, int idx, int card, int with_penalty)
{
    GamePlayer *p = &game->players[team][idx];
    int second = 0;
    int notice;
    GameEvent ev;
    gaa_apply_card_state(&p->yellow, &p->black, &p->off, &p->sin_bin,
                         game->sin_bin_seconds, card, &card, &second);
    p->action = GAME_ACT_NONE;
    game->card_type = card;
    game->card_team = team;
    game->card_player = idx;
    game->card_second_yellow = second;
    game->card_time = sport_profile()->card_show_seconds;
    game->cards_given[team][card]++;
    gaa_pull_official(&game->referee.x, &game->referee.z, p->x, p->z, 9.0f);
    notice = gaa_card_notice(card, second, with_penalty);
    ev = notice == GAA_NOTICE_SECOND ? GAME_EVENT_SECOND_YELLOW :
         notice == GAA_NOTICE_YELLOW ? GAME_EVENT_YELLOW_CARD :
         notice == GAA_NOTICE_BLACK ? GAME_EVENT_BLACK_CARD :
         notice == GAA_NOTICE_BLACK_PENALTY ? GAME_EVENT_BLACK_PENALTY :
         GAME_EVENT_RED_CARD;
    game->event_team = 1 - team;
    set_event(game, ev);
    if (team == 0 && p->off && idx == game->selected_player) {
        int i, best = -1; float bd = 1e9f;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            float d;
            if (game->players[0][i].off) continue;
            d = distance_squared(game->players[0][i].x, game->players[0][i].z, game->ball.x, game->ball.z);
            if (d < bd) { bd = d; best = i; }
        }
        if (best >= 0) game->selected_player = best;
        sync_selected_player(game);
    }
}

/* Dissent at a free (rule 6.4): the free is taken 50m more advantageous, up to the 13m line. */
static void apply_dissent(GameState *game, int team)
{
    GamePlayer *k;
    if (!game->restart_pending || game->ball_team != team || game->ball_player < 0) return;
    k = &game->players[team][game->ball_player];
    k->x = game->ball.x = gaa_dissent_advance_x(team, game->ball.x);
    clear_radius(game, team, game->ball_player, game->ball.x, game->ball.z, GAME_KICKOUT_ARC_RADIUS);
    game->event_team = team;
    set_event(game, GAME_EVENT_DISSENT);
    sync_selected_player(game);
}

/* A foul by (off_team, off_idx) on the opposition at (x, z). */
/* A man stopped, or with two on him, has no advantage to play: the whistle goes. */
static int hemmed_in(const GameState *game, int team, int player)
{
    const GamePlayer *c;
    int i, near = 0;
    if (!game->tactical_ai || player < 0 || player >= GAME_TEAM_SIZE) return 0;
    c = &game->players[team][player];
    for (i = 0; i < GAME_TEAM_SIZE; i++)
        near += !game->players[1 - team][i].off &&
                distance_squared(game->players[1 - team][i].x, game->players[1 - team][i].z, c->x, c->z) < 4.0f * 4.0f;
    return near > 1 || player_speed_now(c) < 2.0f;
}

static void commit_foul(GameState *game, int off_team, int off_idx, int victim,
                        int foul, float x, float z, GameEvent call)
{
    GamePlayer *o = &game->players[off_team][off_idx];
    int fouled = 1 - off_team;
    int keep_action = o->action;
    float keep_time = o->action_time;
    GaaFoulDecision decision;
    const GaaSportProfile *profile = sport_profile();
    o->fouls_committed++;
    gaa_decide_foul(profile, off_team, off_idx, foul, o->fouls_committed,
                    fouled, x, z, game->advantage_enabled && !hemmed_in(game, fouled, victim), game->ball_team,
                    game->advantage_team, game->restart_pending, &decision);
    game->last_foul_type = decision.foul;
    if (decision.play_advantage) {
        game->advantage_team = fouled;
        game->advantage_time = profile->advantage_window;
        game->advantage_x = decision.spot_x;
        game->advantage_z = decision.spot_z;
        game->advantage_foul = decision.foul;
        game->protect_time = profile->advantage_protect;
        game->event_team = fouled;
        set_event(game, GAME_EVENT_ADVANTAGE);
        o->action = keep_action;
        o->action_time = keep_time;
        o->action_released = 1;
        return;
    }
    if (decision.penalty) award_penalty(game, fouled);
    else award_free(game, fouled, x, z, call);
    o->action = keep_action;            /* keep the offender's swing / trip playing */
    o->action_time = keep_time;
    o->action_released = 1;
    if (decision.foul != GAA_MATCH_FOUL_TECHNICAL && victim >= 0 && victim < GAME_TEAM_SIZE &&
        !game->players[fouled][victim].off)
        begin_action(&game->players[fouled][victim], GAME_ACT_FALL);
    if (decision.card != GAA_CARD_NONE)
        issue_card(game, off_team, off_idx, decision.card, decision.penalty);
    if (!decision.penalty && game->dissent_chance > 0.0f && frand01(game) < game->dissent_chance)
        apply_dissent(game, fouled);
}

static void update_advantage(GameState *game, float delta_time)
{
    GaaAdvantageView adv;
    GaaAdvantageTick tick;
    int carrier_valid = 0;
    float carrier_x = 0.0f;
    adv.team = game->advantage_team;
    adv.time = game->advantage_time;
    adv.x = game->advantage_x;
    adv.z = game->advantage_z;
    if (game->ball_team == game->advantage_team && game->ball_player >= 0 &&
        game->advantage_team >= 0) {
        carrier_valid = 1;
        carrier_x = game->players[game->advantage_team][game->ball_player].x;
    }
    gaa_advantage_tick(sport_profile(), &adv, game->restart_pending, game->ball_team,
                       carrier_valid, carrier_x, delta_time, &tick);
    if (tick.result == GAA_ADV_IDLE) return;
    game->advantage_team = tick.team;
    game->advantage_time = tick.time;
    if (tick.result == GAA_ADV_CALLBACK)
        award_free(game, tick.callback_team, tick.callback_x, tick.callback_z,
                   GAME_EVENT_ADVANTAGE_CALLBACK);
}

static int pick_cynical_foul(GameState *game)
{
    return gaa_cynical_foul(frand01(game));
}

/* Hook / head hit lands on the contact frame: straight red if it connects. */
static void resolve_strike(GameState *game, int team, int index)
{
    GamePlayer *p = &game->players[team][index];
    int other = 1 - team, i, best = -1;
    float bd = 3.0f * 3.0f;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        float d;
        if (game->players[other][i].off) continue;
        d = distance_squared(p->x, p->z, game->players[other][i].x, game->players[other][i].z);
        if (d < bd) { bd = d; best = i; }
    }
    if (best < 0) return;                             /* swung at fresh air */
    commit_foul(game, team, index, best, GAME_FOUL_STRIKE,
                game->players[other][best].x, game->players[other][best].z,
                GAME_EVENT_FOUL_TACKLE);
}

/* Frontend / test hook: make player off_idx of off_team foul the ball carrier now. */
void game_force_foul(GameState *game, int off_team, int off_idx, int foul)
{
    GamePlayer *o = &game->players[off_team][off_idx];
    int victim = (game->ball_team == 1 - off_team && game->ball_player >= 0) ? game->ball_player : 1;
    GamePlayer *v = &game->players[1 - off_team][victim];
    o->x = v->x - (off_team == 0 ? 0.9f : -0.9f); o->z = v->z;
    commit_foul(game, off_team, off_idx, victim, (GameFoul)foul, v->x, v->z,
                GAME_EVENT_FOUL_TACKLE);
}

static void award_mark(GameState *game, int team, int player, GameEvent ev)
{
    GamePlayer *m = &game->players[team][player];
    float x = m->x, gx = goal_x_of(team);
    if (ev == GAME_EVENT_ADVANCED_MARK && fabsf(x - gx) < 13.0f)
        x = gx + (team == 0 ? -13.0f : 13.0f);         /* inside the 13m: from the 13m line */
    game->event_team = team;
    place_restart(game, team, player, x, m->z, GAME_RESTART_FREE);
    game->mark_play_on = 1;
    game->mark_clock = 15.0f;       /* 15 seconds to kick or play on; opponents stay 13 m out */
    set_event(game, ev);
}

/* Rule 1.10: the keeper may only receive a pass from a teammate when both are in
 * the large rectangle, or when the keeper is in the opposition half. */
static int back_pass_foul(GameState *game, int team, int player, float x, float z)
{
    float half = GAME_PITCH_LENGTH * 0.5f, gx, fx = x;
    if (player != 0 || game->last_release_team != team || game->last_release_player <= 0) return 0;
    if (game->last_touch_team != team) return 0;
    if (team == 0 ? x > half : x < half) return 0;
    if (in_large_rectangle(team, x, z) &&
        in_large_rectangle(team, game->kick_origin_x, game->kick_origin_z)) return 0;
    gx = goal_x_of(1 - team);                          /* keeper's own goal line */
    if (fabsf(x - gx) < 13.0f) fx = gx + (team == 0 ? 13.0f : -13.0f);
    award_free(game, 1 - team, fx, z, GAME_EVENT_BACK_PASS);
    return 1;
}

/* Sin-bin clocks, players walking off, returning from the sin bin. */
static void update_discipline(GameState *game, float delta_time)
{
    int t, i;
    const GaaSportProfile *profile = sport_profile();
    if (game->card_time > 0.0f) {
        game->card_time -= delta_time;
        if (game->card_time < 0.0f) game->card_time = 0.0f;
    }
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[t][i];
            GaaBenchStep step;
            if (!p->off) continue;
            gaa_bench_step(profile, t, i, p->off, p->x, p->z, p->sin_bin, delta_time,
                           game->card_time > 0.0f,
                           t == game->card_team && i == game->card_player, &step);
            if (step.returned && game->restart_pending &&
                distance_squared(step.x, step.z, game->ball.x, game->ball.z) < 15.0f * 15.0f) continue;     /* not beside a kick that is waiting */
            p->sin_bin = step.sin_bin;
            if (step.returned) {
                p->off = 0;
                p->sin_bin = 0.0f;
                p->x = step.x;
                p->z = step.z;
                p->facing_x = step.facing_x;
                p->facing_z = step.facing_z;
                p->action = GAME_ACT_NONE;
                if (game->event_time <= 0.0f) {
                    game->event_team = t;
                    set_event(game, GAME_EVENT_SIN_BIN_OVER);
                }
                continue;
            }
            if (step.hold_for_card) {
                p->movement = 0.0f;
                continue;
            }
            p->action = GAME_ACT_NONE;
            p->jump_time = 0.0f;
            p->x = step.x;
            p->z = step.z;
            p->facing_x = step.facing_x;
            p->facing_z = step.facing_z;
            p->movement = step.movement;
        }
    }
}

void game_start_half(GameState *game, int half)
{
    int team, player;
    float side = half == 1 ? 1.0f : -1.0f;
    reset_positions(game);
    reset_ball(game, -1, -1);
    game->half = half;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            if (member->x > 45.0f && member->x < 70.0f) member->x = 44.0f;
            if (member->x >= 70.0f && member->x < 95.0f) member->x = 96.0f;
        }
        if (game->two_v_two_throw_in) {
            /* 2v2 midfield throw-in contest (#585 R11) */
            game->players[team][7].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.2f : 1.2f);
            game->players[team][7].z = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(team, -1.1f);
            game->players[team][8].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.4f : 1.4f);
            game->players[team][8].z = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(team, 1.1f);
            game->throw_in_men[team][0] = 7;
            game->throw_in_men[team][1] = 8;
        } else {
            /* Rule 2.1: one from each side in the middle, a second man each on opposite sidelines, who swap at
             * half-time. The midfielders, or whoever is next if one of them is off. */
            int first = 7, second = 8, k;
            for (k = 1; k < GAME_TEAM_SIZE && game->players[team][first].off; k++) first = 1 + (7 + k - 1) % (GAME_TEAM_SIZE - 1);
            for (k = 1; k < GAME_TEAM_SIZE && (second == first || game->players[team][second].off); k++) second = 1 + (8 + k - 1) % (GAME_TEAM_SIZE - 1);
            game->players[team][first].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.2f : 1.2f);
            game->players[team][first].z = GAME_PITCH_WIDTH * 0.5f;
            game->players[team][second].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -2.0f : 2.0f);
            game->players[team][second].z = (team == 0) == (side > 0) ? 1.0f : GAME_PITCH_WIDTH - 1.0f;
            game->throw_in_men[team][0] = first;
            game->throw_in_men[team][1] = second;
        }
    }
    game->ball_team = -1;
    game->ball_player = -1;
    game->ball.x = GAME_PITCH_LENGTH * 0.5f;
    game->ball.z = GAME_PITCH_WIDTH * 0.5f;
    game->ball.height = 1.9f;
    /* A touch toward +x. A perfectly centred toss is a dead heat, and breaking
     * it by team index gave one side every throw-in. The symmetry gate mirrors
     * this velocity with the pitch. */
    game->ball.velocity_x = 0.8f;
    game->ball.velocity_z = 0.0f;
    game->ball.velocity_y = 6.5f;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.4f;
    game->restart_type = GAME_RESTART_THROW_IN;
    game->restart_pending = 0;
    game->throw_in_active = 1;
    game->shootout_active = 0;
    game->prev_ball_team = game->prev_ball_player = -1;
    game->referee.x = GAME_PITCH_LENGTH * 0.5f;
    game->referee.z = GAME_PITCH_WIDTH * 0.5f + 0.9f;
    game->referee.facing_x = 0.0f;
    game->referee.facing_z = -1.0f;
    game->selected_player = game->throw_in_men[0][0];
    sync_selected_player(game);
    game->event_team = 0;
    set_event(game, GAME_EVENT_THROW_IN);
}

int game_total_score(const GameState *game, int team)
{
    if (!game || team < 0 || team > 1) return 0;
    return gaa_total_score(game->team_goals[team], game->team_points[team]);
}

int game_is_level(const GameState *game)
{
    if (!game) return 0;
    return gaa_scores_level(game->team_goals[0], game->team_points[0],
                            game->team_goals[1], game->team_points[1]);
}

int game_substitute(GameState *game, int team, int player_idx, int sub_type)
{
    GamePlayer *p;
    GaaSubPatch patch;
    if (!game || team < 0 || team > 1 ||
        player_idx < 0 || player_idx >= GAME_TEAM_SIZE)
        return 0;
    p = &game->players[team][player_idx];
    if (!gaa_plan_substitution(sport_profile(), team, p->off, game->subs_used[team],
                               game->blood_sub_active[team][player_idx],
                               game->blood_subs_used[team], sub_type, &patch))
        return 0;
    game->subs_used[team] = patch.subs_used;
    game->blood_subs_used[team] = patch.blood_subs_used;
    game->blood_sub_active[team][player_idx] = patch.blood_active;
    if (patch.set_off) p->off = patch.off;
    if (patch.set_sin_bin) p->sin_bin = patch.sin_bin;
    if (patch.set_stamina) {
        p->stamina = patch.stamina;
        p->stumble_time = 0.0f;
    }
    if (patch.set_fouls) p->fouls_committed = patch.fouls_committed;
    if (patch.clear_action) {
        p->action = GAME_ACT_NONE;
        p->action_time = 0.0f;
    }
    if (patch.place_on_sideline) {
        p->x = patch.x;
        p->z = patch.z;
        p->facing_x = patch.facing_x;
        p->facing_z = patch.facing_z;
    }
    game->sub_generation[team][player_idx]++;
    game->event_team = team;
    set_event(game, patch.event_blood ? GAME_EVENT_BLOOD_SUB : GAME_EVENT_SUBSTITUTION);
    return 1;
}

int game_auto_substitute_tired(GameState *game, int team, float stamina_threshold)
{
    float stam[GAME_TEAM_SIZE];
    int off[GAME_TEAM_SIZE];
    int i, best, skip;
    if (!game || team < 0 || team > 1) return -1;
    if (game->subs_used[team] >= GAME_MAX_SUBS) return -1;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        stam[i] = game->players[team][i].stamina;
        off[i] = game->players[team][i].off;
    }
    skip = (game->ball_team == team) ? game->ball_player : -1;
    best = gaa_pick_tired(stam, off, GAME_TEAM_SIZE, skip, stamina_threshold);
    if (best >= 0 && game_substitute(game, team, best, GAME_SUB_NORMAL))
        return best;
    return -1;
}

void game_start_extra_time(GameState *game, int et_period)
{
    int t, i, period;
    float min_stam;
    if (!game) return;
    period = et_period <= 1 ? 1 : 2;
    min_stam = gaa_extra_time_stamina_floor(period);
    game_start_half(game, 2 + period);
    if (period == 1)        /* Rule 2.3: three more in extra time */
        for (t = 0; t < 2; t++) game->subs_used[t] = GAME_MAX_SUBS - GAME_EXTRA_TIME_SUBS;
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            if (game->players[t][i].off == 0 &&
                game->players[t][i].stamina < min_stam)
                game->players[t][i].stamina = min_stam;
        }
    }
    game->event_team = 0;
    set_event(game, GAME_EVENT_EXTRA_TIME);
}

static void setup_shootout_kick(GameState *game)
{
    int turn = game->shootout_turn;
    int def = 1 - turn;
    int t, i, kicker = -1, keeper = 0;
    float gx = goal_x_of(turn);
    float spot_x = gaa_penalty_spot_x(sport_profile(), turn);
    float hz = GAME_PITCH_WIDTH * 0.5f;
    int base = 10 + (game->shootout_kicks[turn] % 5);

    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        int cand = (base + i) % GAME_TEAM_SIZE;
        if (cand == 0) continue;
        if (!game->players[turn][cand].off) { kicker = cand; break; }
    }
    if (kicker < 0) kicker = 1;
    if (game->players[def][0].off) {
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (!game->players[def][i].off) { keeper = i; break; }
        }
    }

    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            if (game->players[t][i].off) continue;
            if ((t == turn && i == kicker) || (t == def && i == keeper)) continue;
            game->players[t][i].x = GAME_PITCH_LENGTH * 0.5f + (t == 0 ? -4.0f : 4.0f);
            {
                float wing = 12.0f + (float)(i % 6) * 10.0f;
                game->players[t][i].z = t == 0 ? wing : GAME_PITCH_WIDTH - wing;
            }
            game->players[t][i].facing_x = (turn == 0 ? 1.0f : -1.0f);
            game->players[t][i].facing_z = 0.0f;
            game->players[t][i].action = GAME_ACT_NONE;
            game->players[t][i].movement = 0.0f;
        }
    }
    game->players[def][keeper].x = gx + (turn == 0 ? -0.5f : 0.5f);
    game->players[def][keeper].z = hz;
    game->players[def][keeper].facing_x = turn == 0 ? -1.0f : 1.0f;
    game->players[def][keeper].facing_z = 0.0f;
    game->players[def][keeper].action = GAME_ACT_NONE;

    game->event_team = turn;
    place_restart(game, turn, kicker, spot_x, hz, GAME_RESTART_PENALTY);
    if (turn == 0 && game->human_team[0]) {
        game->selected_player = kicker;
        sync_selected_player(game);
    } else if (turn == 1 && game->human_team[1]) {
        game->team_selected[1] = kicker;
    }
}

void game_start_shootout(GameState *game)
{
    if (!game) return;
    game->shootout_active = 1;
    game->shootout_round = 0;
    game->shootout_turn = 0;
    game->shootout_score[0] = game->shootout_score[1] = 0;
    game->shootout_kicks[0] = game->shootout_kicks[1] = 0;
    game->shootout_winner = -1;
    game->throw_in_active = 0;
    game->penalty_active = 0;
    setup_shootout_kick(game);
    game->event_team = 0;
    set_event(game, GAME_EVENT_SHOOTOUT);
}

int game_shootout_advance(GameState *game, int scored)
{
    GaaShootoutTick tick;
    if (!game || !game->shootout_active) return 0;
    gaa_shootout_tick(sport_profile(), game->shootout_turn, game->shootout_round,
                      game->shootout_score[0], game->shootout_score[1],
                      game->shootout_kicks[0], game->shootout_kicks[1], scored, &tick);
    game->shootout_score[0] = tick.score0;
    game->shootout_score[1] = tick.score1;
    game->shootout_kicks[0] = tick.kicks0;
    game->shootout_kicks[1] = tick.kicks1;
    if (tick.finished) {
        game->shootout_winner = tick.winner;
        game->shootout_active = 0;
        game->penalty_active = 0;
        game->restart_pending = 0;
        game->restart_type = GAME_RESTART_NONE;
        game->event_team = tick.winner;
        set_event(game, GAME_EVENT_SHOOTOUT_WIN);
        return 1;
    }
    game->shootout_turn = tick.next_turn;
    game->shootout_round = tick.next_round;
    setup_shootout_kick(game);
    return 0;
}

/* v3.2: is the frontend's pass-assist receiver usable from here? */
static int assist_valid(const GameState *game, const GamePlayer *from, float dmin, float dmax)
{
    int t = game->assist_target;
    if (t < 0 || t >= GAME_TEAM_SIZE || t == game->selected_player) return 0;
    if (game->players[0][t].off) return 0;
    float d = sqrtf(distance_squared(game->players[0][t].x, game->players[0][t].z, from->x, from->z));
    return d >= dmin && d <= dmax;
}

/* Human kick / hand pass from the selected player on `team`. */
static void release_ball_team(GameState *game, int team, int player_idx,
                              float speed, float lift, float curve,
                              GameEvent event, int action, int assist,
                              int kick_type, int one_two)
{
    GamePlayer *player = &game->players[team][player_idx];
    int penalty = action == GAME_ACT_GROUND_KICK && game->restart_type == GAME_RESTART_PENALTY;
    int placed = action == GAME_ACT_FREE_KICK || (action == GAME_ACT_GROUND_KICK && !penalty);     /* a free, a sideline or a 45 */
    float aim_x = player->facing_x;
    float aim_z = player->facing_z;
    float length = sqrtf(aim_x * aim_x + aim_z * aim_z);
    if (length < 0.001f) { aim_x = team == 0 ? 1.0f : -1.0f; aim_z = 0.0f; }
    else { aim_x /= length; aim_z /= length; }

    speed *= role_kick_scale(game, team, player_idx);
    if (player->stamina < 0.40f)
        speed *= 0.82f + 0.18f * (player->stamina / 0.40f);
    if (kick_type == 1 && is_kick_action(action) && action != GAME_ACT_KICKOUT) {
        speed *= 1.20f;
        lift *= 0.62f;
    } else if (kick_type == 2 && is_kick_action(action) && action != GAME_ACT_KICKOUT) {
        speed *= 0.85f;
        lift = fmaxf(lift * 1.45f, 7.5f);
    }
    if (action == GAME_ACT_KICKOUT) {
        float tx, tz, dx, dz, d;
        kickout_spot(team, game->kickout_plan > 0 ? game->kickout_plan : 2, &tx, &tz);
        dx = tx - player->x;
        dz = tz - player->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 1.0f) { aim_x = dx / d; aim_z = dz / d; }
        speed = fmaxf(speed, 15.0f + d * 0.18f);
        lift = lift_for(d, speed, 1.0f, game->kickout_plan == 1 ? 2.6f : 5.8f);
    }
    if (action == GAME_ACT_HANDPASS) {
        int mate, best = -1;
        float best_score = -1000000.0f;
        int manual = game->pass_assist_mode >= 2;
        if (!manual) {
            for (mate = 0; mate < GAME_TEAM_SIZE; mate++) {
                if (game->players[team][mate].off) continue;
                GamePlayer *other = &game->players[team][mate];
                float dx = other->x - player->x, dz = other->z - player->z;
                float d = sqrtf(dx * dx + dz * dz), score;
                float dot;
                if (mate == player_idx || mate == 0 || d < 3.0f || d > 22.0f) continue;
                dot = (dx * aim_x + dz * aim_z) / d;
                if (dot < (game->pass_assist_mode == 1 ? 0.88f : 0.3f)) continue;
                score = dot * 10.0f - d * 0.3f +
                        nearest_defender_distance(game, team, other->x, other->z);
                if (score > best_score) { best_score = score; best = mate; }
            }
            if (team == 0 && assist_valid(game, player, 2.0f, 26.0f)) best = game->assist_target;
        }
        if (best >= 0) {
            GamePlayer *other = &game->players[team][best];
            float dx = other->x - player->x, dz = other->z - player->z;
            float d = sqrtf(dx * dx + dz * dz);
            if (team == 0 && best == game->assist_target) {     /* v3.2: lead the runner */
                float t = d / (9.0f + d * 0.55f);
                float lead = fminf(other->movement * PLAYER_SPEED * t * 0.7f, 3.0f);
                dx += other->facing_x * lead;
                dz += other->facing_z * lead;
                d = sqrtf(dx * dx + dz * dz);
                if (d < 0.5f) d = 0.5f;
            }
            aim_x = dx / d; aim_z = dz / d;
            speed = 9.0f + d * 0.55f;
            {
                float peak_y = 1.3f;
                if ((game->use_role_profiles || game->pass_assist_mode > 0) && d > 8.0f)
                    peak_y = 1.3f + fminf((d - 8.0f) * 0.08f, 1.1f);
                lift = lift_for(d, speed, 1.1f, peak_y);
            }
        } else if ((game->use_role_profiles || game->pass_assist_mode > 0) &&
                   (team != 0 || game->assist_target < 0)) {
            float gx = goal_x_of(team), gz = GAME_PITCH_WIDTH * 0.5f;
            float gdx = gx - player->x, gdz = gz - player->z;
            float dg = sqrtf(gdx * gdx + gdz * gdz);
            float dot_goal = dg > 0.1f ? (gdx * aim_x + gdz * aim_z) / dg : 0.0f;
            if (dg <= 16.0f && fabsf(player->z - gz) <= 13.0f && dot_goal >= 0.72f) {
                float dir_x = gdx / fmaxf(dg, 0.1f), dir_z = gdz / fmaxf(dg, 0.1f);
                aim_x = aim_x * 0.35f + dir_x * 0.65f;
                aim_z = aim_z * 0.35f + dir_z * 0.65f;
                {
                    float al = sqrtf(aim_x * aim_x + aim_z * aim_z);
                    if (al > 0.01f) { aim_x /= al; aim_z /= al; }
                }
                speed = 13.0f + dg * 0.35f;
                lift = lift_for(dg, speed, 1.1f, 3.8f);
            }
        }
    } else if (is_kick_action(action) && !penalty &&
               team == 0 && game->pass_assist_mode < 2 &&
               assist_valid(game, player, 6.0f, 70.0f)) {
        /* v3.2 kick-pass assist: aim at the receiver's run (power stays the player's) */
        GamePlayer *other = &game->players[0][game->assist_target];
        float dx = other->x - player->x, dz = other->z - player->z;
        float d0 = sqrtf(dx * dx + dz * dz);
        if (game->pass_assist_mode == 0 || (d0 > 0.5f && (dx * aim_x + dz * aim_z) / d0 > 0.85f)) {
            float t = 2.0f * fmaxf(lift, 1.0f) / GAME_BALL_GRAVITY;
            float lead = fminf(other->movement * PLAYER_SPEED * t * 0.5f, 5.0f);
            float d;
            dx = other->x + other->facing_x * lead - player->x;
            dz = other->z + other->facing_z * lead - player->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d > 0.5f) { aim_x = dx / d; aim_z = dz / d; }
        }
    } else if (assist && game->pass_assist_mode < 2 &&
               is_kick_action(action) && action != GAME_ACT_KICKOUT && lift >= 0.0f) {
        /* aim assist toward the posts when roughly facing them */
        float gx = goal_x_of(team), gz = GAME_PITCH_WIDTH * 0.5f;
        float dx = gx - player->x, dz = gz - player->z;
        float d = sqrtf(dx * dx + dz * dz);
        float max_d = (placed && (game->use_role_profiles || game->pass_assist_mode > 0)) ? 65.0f : 60.0f;
        float cone = game->pass_assist_mode == 1 ? 0.90f : 0.75f;
        if (d < max_d && (dx * aim_x + dz * aim_z) / d > cone) {
            float w = game->pass_assist_mode == 1 ? 0.35f : 0.6f;
            float keep = game->pass_assist_mode == 1 ? 0.65f : 0.4f;
            if (placed && (game->use_role_profiles || game->pass_assist_mode > 0)) {
                w = game->pass_assist_mode == 1 ? 0.45f : 0.72f;
                keep = 1.0f - w;
            }
            aim_x = aim_x * keep + dx / d * w;
            aim_z = aim_z * keep + dz / d * w;
            if (!penalty)
                lift = fmaxf(lift, lift_for(d, speed, 1.0f, 4.0f + d * 0.05f));
        }
    }
    if (placed && (game->use_role_profiles || game->pass_assist_mode > 0))
        curve *= 1.25f;
    if (game->tactical_ai && action == GAME_ACT_FREE_KICK && fabsf(curve) < 0.02f && lift > 0.0f && game_free_at_posts(game) &&
        aim_x * (team == 0 ? 1.0f : -1.0f) > 0.35f) {
        /* a person's free curls off his foot too, started wide enough to finish on the line he aimed. The wind is his to judge. */
        float gx = goal_x_of(team), want = player->z + aim_z / fabsf(aim_x) * fabsf(gx - player->x), l;
        curve = (game_left_footed(player_idx) ? 1.0f : -1.0f) * CURL_FREE * 0.8f;
        aim_x = gx - player->x;
        aim_z = curl_aim(game, player->x, player->z, gx, want, speed, &lift, curve, 0.0f) - player->z;
        l = sqrtf(aim_x * aim_x + aim_z * aim_z);
        aim_x /= l; aim_z /= l;
    }
    if (one_two && (action == GAME_ACT_HANDPASS || action == GAME_ACT_KICK))
        player->give_and_go_time = 2.5f;
    queue_release(game, team, player_idx, aim_x, aim_z, speed, lift,
                  curve, event, action);
}

static int restart_kick_action(const GameState *game)
{
    if (!game->restart_pending) return GAME_ACT_KICK;
    if (game->restart_type == GAME_RESTART_KICKOUT ||
        game->restart_type == GAME_RESTART_NONE) return GAME_ACT_KICKOUT;
    if (game->restart_type == GAME_RESTART_PENALTY ||
        game->restart_type == GAME_RESTART_FORTY_FIVE) return GAME_ACT_GROUND_KICK;      /* Rules 2.4, 2.8: off the ground */
    return GAME_ACT_FREE_KICK;
}

static void cpu_release_toward_team_player(GameState *game, int team, int player_index,
                                           float target_x, float target_z, float speed,
                                           float lift, GameEvent event, int target_player)
{
    GamePlayer *player = &game->players[team][player_index];
    int action = event == GAME_EVENT_HANDPASSED ? GAME_ACT_HANDPASS :
                 restart_kick_action(game);
    /* The caller records the authoritative decision: open-play callers already
     * record shoot/handpass/kickpass, while cpu_kick_in records the restart. */
    tactical_observe_target(&player->tactical_observation, game->tactical_tick,
                            target_x, target_z,
                            target_player >= 0 ? team : -1, target_player);
    float from_x = player->x, from_z = player->z;
    if (runs_through(action)) release_point(player, action, &from_x, &from_z);
    queue_release(game, team, player_index, target_x - from_x,
                  target_z - from_z, speed, lift, 0.0f, event, action);
    if ((action == GAME_ACT_HANDPASS || action == GAME_ACT_KICK) && target_player >= 0) player->pass_to = target_player + 1;
    run_through(game, team, player_index, game->tick_seconds);   /* this tick's stride */
    if (team == 1) game->cpu_possession_time = 0.0f;
    if (team >= 0 && team <= 1) game->team_possession_time[team] = 0.0f;
}

/* A computer player's kick at the posts, with curl on it. `placed` is a free out of the hands. */
static void cpu_kick_at_posts(GameState *game, int team, int player_index, float target_z, float speed, float lift, int placed)
{
    GamePlayer *player = &game->players[team][player_index];
    float goal_x = goal_x_of(team), x = player->x, z = player->z, round = game_left_footed(player_index) ? 1.0f : -1.0f;
    float side, curve;
    if (!placed) release_point(player, GAME_ACT_KICK, &x, &z);
    side = (z - GAME_PITCH_WIDTH * 0.5f) * (team == 0 ? 1.0f : -1.0f) * (game_left_footed(player_index) ? -1.0f : 1.0f);
    curve = placed ? CURL_FREE + 0.10f * (float)(player_index % 3 - 1) :
            side > 7.0f ? CURL_HOOK : side < -9.0f ? -CURL_OUTSIDE : CURL_SHOT;
    curve *= round;
    {
        float want = target_z, wind = game->wind_enabled ? WIND_READ : 0.0f, up = lift;
        int tries;
        target_z = curl_aim(game, x, z, goal_x, want, speed, &up, curve, wind);
        for (tries = 0; placed && tries < 3 && fabsf(target_z - GAME_PITCH_WIDTH * 0.5f) > 7.5f; tries++) {      /* that starts it far outside the posts, from a tight angle: bend it less */
            curve *= 0.5f; up = lift;
            target_z = curl_aim(game, x, z, goal_x, want, speed, &up, curve, wind);
        }
        lift = up;
    }
    cpu_release_toward_team_player(game, team, player_index, goal_x, target_z, speed, lift, GAME_EVENT_KICKED, -1);
    player->release_curve = curve;
}

static void cpu_release_toward_team(GameState *game, int team, int player_index,
                                    float target_x, float target_z, float speed,
                                    float lift, GameEvent event)
{
    cpu_release_toward_team_player(game, team, player_index, target_x, target_z,
                                   speed, lift, event, -1);
}

/* FRC 2025 smart kick-out zone reader: evaluates short wide pockets outside the
 * 40m arc, left/right wing pockets, and deep midfield targets. */
static void smart_kickout_target(const GameState *game, int team,
                                 int *out_plan, float *out_x, float *out_z)
{
    float dir = team == 0 ? 1.0f : -1.0f;
    float own_goal = goal_x_of(1 - team);
    float short_x = own_goal + dir * 45.0f;
    float short_z_l = 12.0f, short_z_r = GAME_PITCH_WIDTH - 12.0f;
    float wing_x = own_goal + dir * 58.0f;
    float wing_z_l = 12.5f, wing_z_r = GAME_PITCH_WIDTH - 12.5f;
    float long_x = own_goal + dir * 72.0f;
    float sp_short_l = nearest_defender_distance(game, team, short_x, short_z_l);
    float sp_short_r = nearest_defender_distance(game, team, short_x, short_z_r);
    float sp_wing_l = nearest_defender_distance(game, team, wing_x, wing_z_l);
    float sp_wing_r = nearest_defender_distance(game, team, wing_x, wing_z_r);
    float best_short_sp = sp_short_l > sp_short_r ? sp_short_l : sp_short_r;
    float best_short_z = gaa_pick_sideline(sp_short_l, short_z_l, sp_short_r, short_z_r,
                                           game->ball.z, team);
    float best_wing_sp = sp_wing_l > sp_wing_r ? sp_wing_l : sp_wing_r;
    float best_wing_z = gaa_pick_sideline(sp_wing_l, wing_z_l, sp_wing_r, wing_z_r,
                                          game->ball.z, team);
    float long_z = GAME_PITCH_WIDTH * 0.5f + gaa_open_wing_bias(sp_wing_l, sp_wing_r, 4.0f);

    if (ko_applies(game, team)) {
        int to = ko_target(game, team);
        if (to > 0) {
            /* to where he will be when it comes down, on his own side of the marker behind him */
            const GamePlayer *m = &game->players[team][to];
            float x, z, d;
            ko_place(team, to, &x, &z);
            *out_plan = to <= 3 ? 1 : to <= 6 ? 3 : 2;
            d = sqrtf(distance_squared(m->x, m->z, x, z));
            if (d > KO_RUN) { x = m->x + (x - m->x) / d * KO_RUN; z = m->z + (z - m->z) / d * KO_RUN; }
            if (to > 3) x -= dir * KO_IN_FRONT;
            if (game_distance_to_goal(1 - team, x, z) < GAME_SCORING_ARC + 3.0f) ko_place(team, to, &x, &z);
            *out_x = clampf(x, 2.0f, GAME_PITCH_LENGTH - 2.0f);
            *out_z = clampf(z, 2.0f, GAME_PITCH_WIDTH - 2.0f);
            return;
        }
    }
    if (game->press_height == 0 || (game->press_height != 2 && best_short_sp > 8.5f)) {
        *out_plan = 1;
        *out_x = short_x;
        *out_z = best_short_z;
    } else if (game->press_height != 2 && best_wing_sp > 6.5f) {
        *out_plan = 3;
        *out_x = wing_x;
        *out_z = best_wing_z;
    } else if (best_wing_sp > 9.0f && game->tactical_shape[1 - team] == GAME_TACTIC_HIGH_PRESS) {
        *out_plan = 3;
        *out_x = wing_x;
        *out_z = best_wing_z;
    } else {
        *out_plan = 2;
        *out_x = long_x;
        *out_z = long_z;
    }
    *out_x = clampf(*out_x, 2.0f, GAME_PITCH_LENGTH - 2.0f);
    *out_z = clampf(*out_z, 2.0f, GAME_PITCH_WIDTH - 2.0f);
}

/* A free or a sideline too far out to score from goes to a team-mate who is clear and will get to it first,
 * the further up the pitch the better, not to the furthest man whoever is on him. Returns 0 with nobody on. */
#define FREE_SPARE 2.5f             /* metres to the good over the nearest defender where it drops */
static float kick_lane(const GameState *game, int team, float x1, float z1, float x2, float z2, float d);
static float kick_pass_speed(float d);
static float kick_flight_time(float d);

static int free_to_a_man(GameState *game, int team, int kicker)
{
    const GamePlayer *k = &game->players[team][kicker];
    float dir = team == 0 ? 1.0f : -1.0f, best = -1.0e9f, bx = 0.0f, bz = 0.0f, bd = 0.0f, speed;
    float past = game->too_close ? 6.0f : 0.0f;     /* a man standing in is his own lookout: hit him and it is brought forward */
    int player, who = -1;
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *m = &game->players[team][player];
        float x, z, d, time, spare, score;
        if (m->off || player == kicker || player_busy(m)) continue;
        time = kick_flight_time(sqrtf(distance_squared(k->x, k->z, m->x, m->z)));
        x = clampf(m->x + m->vel_x * time * KICK_LEAD, 3.0f, GAME_PITCH_LENGTH - 3.0f);
        z = clampf(m->z + m->vel_z * time * KICK_LEAD, 3.0f, GAME_PITCH_WIDTH - 3.0f);
        d = sqrtf(distance_squared(k->x, k->z, x, z));
        if (d < 9.0f || d > 42.0f) continue;
        spare = nearest_defender_distance(game, team, x, z) - sqrtf(distance_squared(m->x, m->z, x, z)) * 0.6f;
        if (spare < FREE_SPARE || kick_lane(game, team, k->x + (x - k->x) * past / d, k->z + (z - k->z) * past / d, x, z, d - past) < 3.0f) continue;
        score = (x - k->x) * dir * 0.3f + fminf(spare, 9.0f) - d * 0.05f;
        if (score > best) { best = score; who = player; bx = x; bz = z; bd = d; }
    }
    if (who < 0) return 0;
    speed = kick_pass_speed(bd);
    cpu_release_toward_team_player(game, team, kicker, bx, bz, speed, lift_for(bd, speed, 1.0f, KICK_CHEST), GAME_EVENT_KICKED, who);
    return 1;
}

/* CPU restart: kick-out past the 40m arc, frees/45s (shoot if in range),
 * sideline kicks, penalties. */
static void cpu_kick_in(GameState *game, int team)
{
    int kicker = game->ball_player;
    GamePlayer *k;
    int player, receiver = -1;
    float best = -1000000.0f;
    float gx = goal_x_of(team);
    if (kicker < 0 || kicker >= GAME_TEAM_SIZE) return;
    k = &game->players[team][kicker];
    tactical_observe_decision(&k->tactical_observation, game->tactical_tick,
                              game->restart_type == GAME_RESTART_KICKOUT ?
                              "kickout" : "restart_disposal",
                              "authoritative CPU restart release decision",
                              TACTICAL_OWNER_RESTART);
    if (game->restart_type == GAME_RESTART_PENALTY) {
        float sgn = frand01(game) < 0.5f ? -1.0f : 1.0f;
        float z = GAME_PITCH_WIDTH * 0.5f +
                  gaa_lateral_offset(team, sgn * (1.2f + frand01(game) * 1.8f) * cpu_tune(game, team)->error);
        cpu_release_toward_team(game, team, kicker, gx, z, 27.0f, 0.9f, GAME_EVENT_KICKED);
        return;
    }
    if (game->restart_type == GAME_RESTART_KICKOUT) {
        int plan = game->kickout_plan > 0 ? game->kickout_plan : 2;
        float tx, tz, d, speed;
        if (game->tactical_ai) {
            smart_kickout_target(game, team, &plan, &tx, &tz);
            game->kickout_plan = plan;
        } else {
            if (team == 1) {
                if (game->press_height == 2) plan = 2;          /* pressed: go over them */
                else if (game->press_height == 0) plan = 1;     /* dropped off: take the short one */
                else plan = frand01(game) < 0.45f ? 3 : 2;
            }
            kickout_spot(team, plan, &tx, &tz);
        }
        d = sqrtf(distance_squared(k->x, k->z, tx, tz));
        speed = 16.0f + d * 0.20f;
        if (ko_applies(game, team)) {      /* down into his chest if he is free, or over his head to be fought for */
            speed = plan == 1 ? 13.0f + d * 0.28f : 11.5f + d * 0.27f;
            cpu_release_toward_team(game, team, kicker, tx, tz, speed, lift_for(d, speed, 1.0f, plan == 1 ? 1.4f : 2.5f),
                                    GAME_EVENT_KICKED);
            return;
        }
        cpu_release_toward_team(game, team, kicker, tx, tz, speed,
                                lift_for(d, speed, 1.0f, plan == 1 ? 2.4f : 6.2f), GAME_EVENT_KICKED);
        return;
    }
    if (game->restart_type == GAME_RESTART_FREE ||
        game->restart_type == GAME_RESTART_FORTY_FIVE) {
        float d = game_distance_to_goal(team, k->x, k->z);
        float off = fabsf(k->z - GAME_PITCH_WIDTH * 0.5f);
        if ((d < 48.0f && off < 24.0f) || (game->tactical_ai && (game->mark_play_on ? d < 40.0f : d < 36.0f && off < 30.0f))) {
            float speed = 27.0f;
            /* 2026: four in five for a point, one in two from outside the arc */
            float miss = (frand01(game) - 0.5f) * 0.24f * d * cpu_tune(game, team)->error, side = k->z - GAME_PITCH_WIDTH * 0.5f;
            float z = GAME_PITCH_WIDTH * 0.5f + (fabsf(side) < 0.01f ? gaa_lateral_offset(team, miss) : side > 0.0f ? miss : -miss);
            if (game->tactical_ai && game->restart_type == GAME_RESTART_FREE) {
                cpu_kick_at_posts(game, team, kicker, z, speed, lift_for(d, speed, 1.0f, 4.5f), 1);
                return;
            }
            cpu_release_toward_team(game, team, kicker, gx, z, speed,
                                    lift_for(d, speed, game->restart_type == GAME_RESTART_FORTY_FIVE ? GAME_BALL_REST + 0.05f : 1.0f, 4.5f),
                                    GAME_EVENT_KICKED);
            return;
        }
    }
    if (game->tactical_ai && free_to_a_man(game, team, kicker)) return;
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[team][player].off) continue;
        GamePlayer *m = &game->players[team][player];
        float forward = team == 1 ? (k->x - m->x) : (m->x - k->x);
        float d = sqrtf(distance_squared(k->x, k->z, m->x, m->z));
        float score;
        if (player == kicker || d < 8.0f || d > 55.0f) continue;
        if (game->restart_type == GAME_RESTART_KICKOUT &&
            game_distance_to_goal(1 - team, m->x, m->z) < GAME_SCORING_ARC + 4.0f)
            continue;                      /* receiver must be beyond the 40m arc */
        score = forward * 0.6f + nearest_defender_distance(game, team, m->x, m->z) * 1.2f -
                d * 0.1f;
        if (score > best) { best = score; receiver = player; }
    }
    if (receiver >= 0) {
        GamePlayer *r = &game->players[team][receiver];
        float d = sqrtf(distance_squared(k->x, k->z, r->x, r->z));
        float speed = 14.0f + d * 0.35f;
        cpu_release_toward_team_player(game, team, kicker, r->x, r->z, speed,
                                       lift_for(d, speed, 1.0f, 1.8f), GAME_EVENT_KICKED, receiver);
    } else {
        float dir = team == 1 ? -50.0f : 50.0f;
        cpu_release_toward_team(game, team, kicker, k->x + dir, k->z, 24.0f, 9.0f,
                                GAME_EVENT_KICKED);
    }
}

/* Referee follows play ~12m off the ball and signals decisions. */
static void update_referee(GameState *game, float delta_time)
{
    GameOfficial *ref = &game->referee;
    GaaOfficialPose pose;
    int has_off, mode;
    float ox = 0.0f, oz = 0.0f;
    pose.x = ref->x;
    pose.z = ref->z;
    pose.facing_x = ref->facing_x;
    pose.facing_z = ref->facing_z;
    pose.movement = ref->movement;
    pose.signal_time = ref->signal_time;
    has_off = game->card_time > 0.0f && game->card_team >= 0 && game->card_player >= 0;
    if (has_off) {
        ox = game->players[game->card_team][game->card_player].x;
        oz = game->players[game->card_team][game->card_player].z;
    }
    mode = gaa_referee_step(sport_profile(), &pose, game->ball.x, game->ball.z,
                            game->card_time, has_off, ox, oz,
                            game->restart_type == GAME_RESTART_THROW_IN &&
                            game->ball_team < 0 && game->ball.in_flight,
                            delta_time);
    ref->x = pose.x;
    ref->z = pose.z;
    ref->facing_x = pose.facing_x;
    ref->facing_z = pose.facing_z;
    ref->movement = pose.movement;
    ref->signal_time = pose.signal_time;
    if (mode == GAA_REF_SHOW_CARD) {
        ref->signal = GAME_SIGNAL_CARD;
        return;
    }
    if (mode == GAA_REF_CLEAR_SIGNAL)
        ref->signal = GAME_SIGNAL_NONE;
}

static void enforce_three_v_three_cover(GameState *game, const int *chasers, float delta_time);
static int working_arc(const GameState *game, int team);
static void update_formation(GameState *game, float delta_time, const int *chasers);
static void update_tactical_formation_composite(GameState *game, const int *chasers,
                                                float delta_time);

/* v3.2 (frontend flag ai_support): cheap support runs for the home carrier and
 * goal-side marking by the backs of the defending team.  Positioning only -
 * no rule is touched; players moved here skip the formation drift. */
int game_player_is_busy(const GamePlayer *p);
int game_player_is_busy(const GamePlayer *p) { return p->action != GAME_ACT_NONE && p->action != GAME_ACT_SOLO && p->action != GAME_ACT_BOUNCE; }
int game_ai_handled(const GameState *game, int team, int player)
{
    (void)game;
    if (team < 0 || team >= 2 || player < 0 || player >= GAME_TEAM_SIZE) return 0;
    return ai_handled[team][player];
}

void game_mark_ai_handled(GameState *game, int team, int player)
{
    (void)game;
    if (team < 0 || team >= 2 || player < 0 || player >= GAME_TEAM_SIZE) return;
    ai_handled[team][player] = 1;
    ai_composite[team][player] = 1;
}

static int formation_player_available_ex(const GameState *game, int team, int player,
                                         const int *chasers, int composite)
{
    const GamePlayer *m = &game->players[team][player];
    /* The adapter's own mark must not erase the staged formation waypoint that
     * its composite owns. Every other availability condition remains authoritative. */
    if (m->off || (ai_handled[team][player] && !composite)) return 0;
    if (team == 0 && game->human_team[0] && player == game->selected_player) return 0;
    if (team == 1 && game->human_team[1] && player == game->team_selected[1]) return 0;
    if (player == chasers[team]) return 0;
    if (game->ball_team == team && game->ball_player == player) return 0;
    if (game->pickup_team == team && game->pickup_player == player) return 0;
    if (!game->ai_support && !game->tactical_ai && team == 1 && game->ball_team == 1 &&
        (player == 7 || player == 8 || player == 12)) return 0;
    return !player_busy(m);
}

static int formation_player_available(const GameState *game, int team, int player,
                                      const int *chasers)
{
    return formation_player_available_ex(game, team, player, chasers, 0);
}

static int ai_free(const GameState *game, int team, int player, const int *chasers)
{
    const GamePlayer *m = &game->players[team][player];
    if (m->off || player == 0 || ai_handled[team][player]) return 0;
    if (team == 0 && game->human_team[0] && player == game->selected_player) return 0;
    if (team == 1 && game->human_team[1] && player == game->team_selected[1]) return 0;
    if (player == chasers[team]) return 0;
    if (game->ball_team == team && game->ball_player == player) return 0;
    if (game->pickup_team == team && game->pickup_player == player) return 0;
    if (player_busy(m)) return 0;
    return 1;
}

/* Rules of control: a kick in the air at the hooter counts, and a free, 45 or penalty given before it is taken. */
int game_play_to_finish(const GameState *game)
{
    if (game->restart_pending)
        return game->restart_type == GAME_RESTART_PENALTY || game->restart_type == GAME_RESTART_FORTY_FIVE ||
               (game->restart_type == GAME_RESTART_FREE && game_restart_team(game) >= 0 &&
                game_distance_to_goal(game_restart_team(game), game->ball.x, game->ball.z) < 55.0f);
    return game->ball_team < 0 && game->ball.in_flight && game->last_release_team >= 0 && !game->kick_touched;
}

/* Slow down into the spot he is running to, so he stops on it instead of running past (#1045). */
float game_arrive_speed(const GameState *game, float speed, float distance)
{
    if (!game->tactical_ai) return speed;
    return fminf(speed, 0.6f + sqrtf(2.0f * RUN_ARRIVE_BRAKE * fmaxf(distance - 0.6f, 0.0f)));
}

/* GAA-1101: away from the play a man walks or jogs into place, and runs only when he is well out of it. */
#define EFFORT_NEAR 16.0f       /* metres from the ball inside which everybody works flat out */
#define EFFORT_FAR_TOP 5.6f     /* m/s: as hard as he runs with the ball 30 m away */
static float effort_speed(const GameState *game, int team, const GamePlayer *m, float speed, float distance)
{
    float ball = sqrtf(distance_squared(m->x, m->z, game->ball.x, game->ball.z));
    if (!game->tactical_ai || game->restart_pending || ball < EFFORT_NEAR) return speed;
    speed = fminf(speed, ball > 30.0f ? EFFORT_FAR_TOP : EFFORT_FAR_TOP + (AI_SPEED - EFFORT_FAR_TOP) * (30.0f - ball) / 14.0f);
    /* Better sides see it sooner and get there; weaker ones amble. */
    return fminf(speed, (0.7f + 0.50f * distance + 0.18f * fmaxf(30.0f - ball, 0.0f)) / cpu_tune(game, team)->reaction);
}

/* #1045: nobody goes from standing to a sprint, or turns about, between two frames. The planners say
 * where a player would be if he could; this holds the change in his velocity to what legs can do.
 * One pass after every planner, so two writers in a tick cannot add their steps. Left alone: humans,
 * the ball carrier and run-through actions (they have their own), anyone placed or held by the rules. */
static void apply_running_inertia(GameState *game, float delta_time)
{
    int team, player;
    if (!game->tactical_ai || game->shootout_active) return;
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            GamePlayer *m = &game->players[team][player];
            int capped = 0;
            float want_x, want_z, want, dvx, dvz, dv, most, vx, vz, v;
            if (m->off || player_busy(m) || human_controls(game, team, player)) continue;
            if (game->ball_team == team && game->ball_player == player) continue;
            if (game->pickup_team == team && game->pickup_player == player) continue;
            if (restart_walking(game) && game->restart_walk_team == team && game->restart_walk_player == player) continue;
            if (game->restart_pending && game->restart_type == GAME_RESTART_PENALTY && player == 0) continue;     /* on his line */
            want_x = (m->x - m->last_x) / delta_time;
            want_z = (m->z - m->last_z) / delta_time;
            want = sqrtf(want_x * want_x + want_z * want_z);
            if (want > 2.5f * AI_SPEED) continue;       /* placed there, not running */
            if (m->sold_time > 0.0f) {      /* he is still going the way he was */
                float on = fmaxf(player_speed_now(m) - 4.0f * delta_time, 2.0f) / fmaxf(player_speed_now(m), 0.1f);
                want_x = m->vel_x * on; want_z = m->vel_z * on;
                want = sqrtf(want_x * want_x + want_z * want_z);
                capped = 1;
            }
            if (want > AI_SPEED + 0.01f) { want_x *= AI_SPEED / want; want_z *= AI_SPEED / want; want = AI_SPEED; capped = 1; }
            /* Positions far from the origin round the velocity, and feeding that back would drift. */
            vx = m->vel_x;
            vz = m->vel_z;
            if (fabsf(m->run_vx - vx) < 0.01f && fabsf(m->run_vz - vz) < 0.01f) { vx = m->run_vx; vz = m->run_vz; }
            v = sqrtf(vx * vx + vz * vz);
            m->run_vx = want_x;
            m->run_vz = want_z;
            if (v < 0.05f && want < 0.05f) continue;
            dvx = want_x - vx;
            dvz = want_z - vz;
            dv = sqrtf(dvx * dvx + dvz * dvz);
            most = (want > v ? RUN_ACCEL : RUN_BRAKE) / cpu_tune(game, team)->reaction * delta_time;   /* sharper sides are quicker off the mark */
            if (dv <= most && !capped) continue;       /* a change he can make */
            if (dv > most) { dvx *= most / dv; dvz *= most / dv; }
            vx += dvx;
            vz += dvz;
            v = sqrtf(vx * vx + vz * vz);
            m->run_vx = vx;
            m->run_vz = vz;
            m->x = clampf(m->last_x + vx * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            m->z = clampf(m->last_z + vz * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            if (v > 1.2f) { m->facing_x = vx / v; m->facing_z = vz / v; }
            m->movement = clampf(v / AI_SPEED, 0.0f, 1.0f);
        }
}

#define TEAM_SPREAD 3.0f     /* metres team-mates leave between each other */

/* Team-mates running to the same part of the pitch fan out instead of bunching. */
static void spread_target(const GameState *game, const GamePlayer *m, int team, float *tx, float *tz)
{
    float ax = 0.0f, az = 0.0f;
    int i;
    if (game->ball_team == 1 - team && game->ball_player >= 0 &&
        game->players[1 - team][game->ball_player].held_time > 0.0f) return;       /* closing in on a held man */
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[team][i];
        float dx = m->x - o->x, dz = m->z - o->z, d = sqrtf(dx * dx + dz * dz);
        if (o == m || o->off || d >= TEAM_SPREAD || d < 0.05f) continue;
        ax += dx / d * (TEAM_SPREAD - d);
        az += dz / d * (TEAM_SPREAD - d);
    }
    *tx += ax * 2.5f;
    *tz += az * 2.5f;
}

#define FULL_FORWARD_UP 88.0f       /* metres from his own goal line */
/* `least` is a pace he may not drop below on the way, whatever the ball is doing (m/s). */
/* The ball has gone back to a man on his own outside the arc: he looks up before he sends it on, and nobody else is in a hurry. */
#define ARC_OUT 51.0f               /* metres from goal the man out behind the play stands */
#define ARC_OUT_ROOM 7.0f           /* and this much room makes him worth going back to */
#define ARC_STOPPED 2.6f            /* metres: with a man this close the one on the ball has been stopped */
#define ARC_LOOK_FROM 46.5f         /* metres out: here he takes his time over it (owner's clip, 2 Jan 2027) */
#define ARC_LOOK_LEAST 1.6f         /* seconds */
#define ARC_LOOK_MORE 1.6f
#define ARC_LOOK_ROOM 4.5f          /* unless somebody comes out to him */
#define ARC_LOOK_AGAIN 13.0f        /* seconds: then it goes across the front of them, and not back to him again at once */
#define ARC_LOOK_PACE 2.4f          /* m/s */
#define ARC_STROLL 1.9f             /* m/s: what everybody else does meanwhile */
#define ARC_LINE 6.5f               /* metres the nearest of them stands off him: they hold the arc */
static int having_a_look(const GameState *game, int team);

static void ai_run_to(GameState *game, GamePlayer *m, int team, int player, float tx, float tz, float least, float delta_time)
{
    float dx, dz, d, step, pace;
    if (game->tactical_ai && !game->restart_pending) spread_target(game, m, team, &tx, &tz);
    if (player >= 1 && player <= 3) tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
    if (player >= 12) tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
    if (player == 13 && game->tactical_ai)      /* the full forward stays up: somebody to kick it out to */
        tx = team == 0 ? fmaxf(tx, FULL_FORWARD_UP) : fminf(tx, GAME_PITCH_LENGTH - FULL_FORWARD_UP);
    tx = clampf(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    tz = clampf(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                            tx, tz, -1, -1);
    dx = tx - m->x; dz = tz - m->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.8f) { m->movement *= 0.5f; return; }
    pace = effort_speed(game, team, m, d > 5.0f ? AI_SPEED : AI_JOG_SPEED, d);
    if (pace < least) pace = fminf(least, AI_SPEED);
    else if (d < 14.0f && having_a_look(game, game->arc_team)) pace = fminf(pace, team == game->arc_team ? ARC_STROLL : ARC_STROLL + 0.5f * fmaxf(d - 1.5f, 0.0f));
    step = fminf(game_arrive_speed(game, pace, d) * delta_time, d);
    m->facing_x = dx / d; m->facing_z = dz / d;
    m->x += m->facing_x * step;
    m->z += m->facing_z * step;
    m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
}

static void ai_move_to(GameState *game, GamePlayer *m, int team, int player, float tx, float tz, float delta_time)
{
    ai_run_to(game, m, team, player, tx, tz, 0.0f, delta_time);
}

static unsigned int ai_observation_owner(GameAiIntent intent)
{
    switch (intent) {
        case GAME_AI_HOLD_RESTART:
        case GAME_AI_KICKOUT_ARC_CLEAR:
        case GAME_AI_KICKOUT_RECEIVER:
        case GAME_AI_KICKOUT_PRESS:
            return TACTICAL_OWNER_RESTART;
        case GAME_AI_CONTEST_LOOSE:
        case GAME_AI_PRESS_CARRIER:
            return TACTICAL_OWNER_CHASER;
        case GAME_AI_MARK_GOALSIDE:
            return TACTICAL_OWNER_MARKING;
        case GAME_AI_SUPPORT_CLOSE:
        case GAME_AI_SUPPORT_DEEP:
            return TACTICAL_OWNER_SUPPORT;
        case GAME_AI_FORMATION:
            return TACTICAL_OWNER_FORMATION;
        case GAME_AI_CARRY_SOLO_OR_BOUNCE:
        case GAME_AI_CARRY_ADVANCE:
        case GAME_AI_CARRY_HOLD_HALF:
        case GAME_AI_SHOOT:
        case GAME_AI_HANDPASS:
        case GAME_AI_KICKPASS:
            return TACTICAL_OWNER_CARRIER;
        default:
            return 0;
    }
}

static int ai_composite_member(const GameState *game, const GamePlayer *member)
{
    int team, player;
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            if (member == &game->players[team][player])
                return ai_composite[team][player];
    return 0;
}

static void set_ai_intent_owner(GameState *game, GamePlayer *m, GameAiIntent intent,
                                const char *reason, unsigned int owner)
{
    m->ai_intent = (int)intent;
    m->ai_reason = reason;
    if (owner == TACTICAL_OWNER_FORMATION && ai_composite_member(game, m)) {
        /* This staged formation waypoint belongs to the adapter's composite;
         * the single deferred commit prevents an independent authoritative
         * write. The helper fails closed if that precondition is ever violated
         * instead of silently discarding another owner. */
        tactical_observe_composite_decision(
            &m->tactical_observation, game->tactical_tick,
            game_ai_intent_name(intent),
            "composite shared adapter + formation: shared tactical adapter + formation composite; hold team formation",
            TACTICAL_OWNER_SHARED_AI);
        return;
    }
    tactical_observe_decision(&m->tactical_observation, game->tactical_tick,
                              game_ai_intent_name(intent), reason, owner);
}

static void set_ai_intent(GameState *game, GamePlayer *m, GameAiIntent intent,
                          const char *reason)
{
    set_ai_intent_owner(game, m, intent, reason, ai_observation_owner(intent));
}

static int game_can_cross_half(const GameState *game, int team, int player, float target_x)
{
    float half = GAME_PITCH_LENGTH * 0.5f;
    int i, count = 0;
    if (!game->enforce_three_v_three) return 1;
    if (player >= 1 && player <= 3) {
        if (team == 0 ? target_x < half - 4.0f : target_x > half + 4.0f) return 1;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (i == player || game->players[team][i].off) continue;
            if (team == 0 ? game->players[team][i].x < half - 1.0f
                          : game->players[team][i].x > half + 1.0f) count++;
        }
        return count >= 3;
    }
    if (player >= 12) {
        if (team == 0 ? target_x > half + 4.0f : target_x < half - 4.0f) return 1;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            if (i == player || game->players[team][i].off) continue;
            if (team == 0 ? game->players[team][i].x > half + 1.0f
                          : game->players[team][i].x < half - 1.0f) count++;
        }
        return count >= 3;
    }
    return 1;
}

enum KickoutRole {
    KICKOUT_ROLE_ARC_CLEAR = 1u << 0,
    KICKOUT_ROLE_RECEIVER = 1u << 1,
    KICKOUT_ROLE_PRESS = 1u << 2
};

enum KickoutInitializer {
    KICKOUT_INIT_NONE = 0,
    KICKOUT_INIT_HOLD,
    KICKOUT_INIT_KEEPER
};

static int kickout_keeper_restart_applies(const GameState *game, int team, int player)
{
    return game->restart_pending && game->restart_type == GAME_RESTART_KICKOUT &&
           game->keeper_sweeper && team == game->ball_team &&
           (player == 1 || player == 3);
}

/* Reproduce the pre-shape movement initial condition inside the restart
 * planner.  Formation is skipped later through ai_handled; the single role
 * recorded below owns this initialization and every resulting waypoint. */
static enum KickoutInitializer kickout_own_restart_initialization(
    GameState *game, int team, int player, const int *chasers, float delta_time)
{
    GamePlayer *m = &game->players[team][player];
    if (!formation_player_available(game, team, player, chasers))
        return KICKOUT_INIT_NONE;
    if (kickout_keeper_restart_applies(game, team, player)) {
        float rx = team == 0 ? 36.0f : GAME_PITCH_LENGTH - 36.0f;
        float rz = player == 1 ? 14.0f : GAME_PITCH_WIDTH - 14.0f;
        float rdx = rx - m->x, rdz = rz - m->z;
        float rd = sqrtf(rdx * rdx + rdz * rdz);
        if (rd > 0.8f) {
            float rstep = fminf(game_arrive_speed(game, AI_SPEED, rd) * delta_time, rd);
            m->facing_x = rdx / rd;
            m->facing_z = rdz / rd;
            m->x += m->facing_x * rstep;
            m->z += m->facing_z * rstep;
            m->movement = clampf(rstep / (AI_SPEED * delta_time), 0.0f, 1.0f);
        } else {
            m->movement = 0.0f;
        }
        return KICKOUT_INIT_KEEPER;
    }
    m->movement = 0.0f;
    return KICKOUT_INIT_HOLD;
}

static int kickout_receiver_index(const GameState *game, int kicking, int plan,
                                  float tz, int index)
{
    if (game->tactical_ai) {
        int on_low = tz < GAME_PITCH_WIDTH * 0.5f;
        if (kicking != 0) on_low = !on_low;
        if (plan == 1) return on_low ? (index ? 4 : 1) : (index ? 6 : 3);
        if (plan == 3) return on_low ? (index ? 9 : 4) : (index ? 11 : 6);
        return index ? 8 : 7;
    }
    return (plan == 2) ? (index ? 8 : 7) : (index ? 5 : 4);
}

static void kickout_record_role(GameState *game, GamePlayer *m,
                                enum KickoutInitializer initializer,
                                unsigned int roles)
{
    int arc = (roles & KICKOUT_ROLE_ARC_CLEAR) != 0;
    int receiver = (roles & KICKOUT_ROLE_RECEIVER) != 0;
    int keeper = initializer == KICKOUT_INIT_KEEPER;
    if (roles & KICKOUT_ROLE_PRESS) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_PRESS, "hold kickout press line");
    } else if (keeper && arc && receiver) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER,
                      "composite restart receiver: open short kickout pocket, clear 40m arc, then show for kickout plan");
    } else if (keeper && arc) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_ARC_CLEAR,
                      "composite restart arc-clear: open short kickout pocket then clear 40m arc");
    } else if (keeper && receiver) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER,
                      "composite restart receiver: open short kickout pocket then show for kickout plan");
    } else if (arc && receiver) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER,
                      "composite restart receiver: clear 40m arc then show for kickout plan");
    } else if (arc) {
        set_ai_intent(game, m, GAME_AI_KICKOUT_ARC_CLEAR, "clear 40m arc on kickout");
    } else {
        set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER, "show for kickout plan");
    }
}

/* During a kick-out, teammates show short / long / wing outside the 40m arc and
 * the other side holds a press line.  This planner runs before formation and
 * marks its players handled.  Overlapping waypoints are planned as one explicit
 * composite role, not recorded as independent decisions and then filtered. */
/* ---- Computer kick-outs (tactical AI). About a quarter go short to a free back, the rest are fought for
 * from the half-back line out to midfield, as the GAA counted in 2026: 25% short, 29% medium, 46% long. */
#define KO_SHORT 0.31f              /* asked for; about two in three are really on */
#define KO_MEDIUM 0.26f
#define KO_FREE 8.0f                /* metres to the nearest opponent before a short one is on */
#define KO_WAITS 2.4f                /* seconds the keeper gives them to get there */
#define KO_LOOSE 17.0f              /* metres the other side stands off a man who is not worth pressing */
#define KO_TIGHT 1.7f

/* Where each of the kicking side stands: metres from his own goal line, and across from his left. */
static const float ko_depth[GAME_TEAM_SIZE] = { 20, 47, 49, 47, 55, 60, 55, 69, 69, 67, 84, 67, 104, 108, 104 };
static const float ko_across[GAME_TEAM_SIZE] = { 42.5f, 13, 42.5f, 72, 13, 33, 72, 34, 51, 20, 42.5f, 65, 20, 42.5f, 65 };

static void ko_place(int team, int player, float *x, float *z)
{
    *x = team == 0 ? ko_depth[player] : GAME_PITCH_LENGTH - ko_depth[player];
    *z = team == 0 ? ko_across[player] : GAME_PITCH_WIDTH - ko_across[player];
}

/* The man it is for: chosen when the ball is placed, changed only if a short one is not free. */
static int ko_target(const GameState *game, int team)
{
    static const int shorts[3] = { 1, 3, 2 }, mediums[3] = { 4, 6, 5 }, longs[4] = { 7, 8, 9, 11 };
    const int *from = longs;
    int n = 4, k, best = 0, turn;
    float most = -1.0e9f, pick = (float)(game->kickout_to % 1000) / 1000.0f;
    if (game->kickout_to <= 0) return 0;
    if (pick < KO_SHORT) { from = shorts; n = 3; }
    else if (pick < KO_SHORT + KO_MEDIUM) { from = mediums; n = 3; }
    turn = game->kickout_to / 1000;
    for (k = 0; k < n; k++) {
        int i = from[(k + turn) % n];
        const GamePlayer *m = &game->players[team][i];
        float space;
        if (m->off) continue;
        {
            float x, z;
            ko_place(team, i, &x, &z);
            space = fminf(nearest_defender_distance(game, team, m->x, m->z), 12.0f) + (k == 0 ? 1.5f : 0.0f) -
                    fmaxf(sqrtf(distance_squared(m->x, m->z, x, z)) - 4.0f, 0.0f) * 0.5f;     /* he has to be there */
        }
        if (space > most) { most = space; best = i; }
    }
    if (from == shorts && most < KO_FREE && game->restart_time > KO_WAITS)    /* covered: go long */
        for (k = 0, most = -1.0e9f; k < 4; k++) {
            const GamePlayer *m = &game->players[team][longs[k]];
            float space = nearest_defender_distance(game, team, m->x, m->z);
            if (!m->off && space > most) { most = space; best = longs[k]; }
        }
    return best;
}

/* Is his man in place and, for a short one, on his own? The keeper gives it a moment. */

static int ko_ready(const GameState *game, int team)
{
    int to = ko_target(game, team);
    const GamePlayer *m = &game->players[team][to];
    float x, z, space;
    if (game->restart_time > KO_WAITS || to <= 0) return 1;
    ko_place(team, to, &x, &z);
    space = nearest_defender_distance(game, team, m->x, m->z);
    return distance_squared(m->x, m->z, x, z) < 5.0f * 5.0f && (to > 3 || space > KO_FREE);
}

static int ko_applies(const GameState *game, int team)
{
    return game->tactical_ai && !game->human_team[team] && game->kickout_to > 0;
}

static void shape_computer_kickout(GameState *game, float delta_time)
{
    int team = game->ball_team, other = 1 - team, i, t, side;
    for (side = 0; side < 2; side++)        /* the kicking side first: the others go by where they are */
        for (i = 1, t = side ? other : team; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *m = &game->players[t][i];
            float x, z;
            int man = i;
            if (m->off || human_controls(game, t, i) || ai_handled[t][i]) continue;
            if (t == team) ko_place(team, i, &x, &z);
            else {
                /* his own man: full back on full forward and so on, across the pitch from him */
                static const int marks[GAME_TEAM_SIZE] = { 0, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
                const GamePlayer *a;
                float tx, tz, d, off;
                man = marks[i];
                a = &game->players[team][man];
                if (a->off) { ko_place(team, man, &x, &z); }
                else { x = a->x; z = a->z; }
                /* tight behind him where it is likely to land; the backs are given the short one */
                off = man <= 3 ? KO_LOOSE : man <= 6 ? 2.6f : KO_TIGHT;
                if (game->human_team[other] && game->press_height == 2) off = fminf(off, 4.0f);     /* you asked for a press */
                if (game->human_team[other] && game->press_height == 0) off = fmaxf(off, 8.0f);
                tx = goal_x_of(team);
                tz = man <= 3 ? GAME_PITCH_WIDTH * 0.5f : z;
                d = fmaxf(sqrtf(distance_squared(tx, tz, x, z)), 0.1f);
                x += (tx - x) / d * off;
                z += (tz - z) / d * off;
            }
            if (game->enforce_three_v_three && !half_can_spare(game, t, i, x)) x = m->x;
            ai_move_to(game, m, t, i, x, z, delta_time);
            set_ai_intent(game, m, t == team ? GAME_AI_KICKOUT_RECEIVER : GAME_AI_KICKOUT_PRESS,
                          t == team ? "show for the kick-out" : "pick up his man for the kick-out");
            ai_handled[t][i] = 1;
        }
}

static void shape_kickout_for(GameState *game, float delta_time, const int *chasers)
{
    int kicking, i, plan;
    unsigned char receiver_role[GAME_TEAM_SIZE] = { 0 };
    unsigned char roles[2][GAME_TEAM_SIZE] = {{ 0 }};
    unsigned char initializers[2][GAME_TEAM_SIZE] = {{ 0 }};
    unsigned char initialized[2][GAME_TEAM_SIZE] = {{ 0 }};
    unsigned char covering[GAME_TEAM_SIZE];      /* on his way to keep three in each half: one order a tick (#948) */
    float tx, tz, depth, dir, line, own_goal_x;
    if (!game->restart_pending || game->restart_type != GAME_RESTART_KICKOUT || game->ball_team < 0)
        return;
    kicking = game->ball_team;
    if (ko_applies(game, kicking)) { shape_computer_kickout(game, delta_time); return; }
    dir = kicking == 0 ? 1.0f : -1.0f;
    for (i = 0; i < GAME_TEAM_SIZE; i++) covering[i] = ai_handled[kicking][i] != 0;

    /* Keeper-sweeper movement changes the space used to select the kickout
     * target, so own it before planning rather than leaving a second formation
     * decision after the shape. */
    for (i = 1; i <= 3; i += 2) {
        if (covering[i] || !kickout_keeper_restart_applies(game, kicking, i)) continue;
        initializers[kicking][i] = kickout_own_restart_initialization(
            game, kicking, i, chasers, delta_time);
        initialized[kicking][i] = 1;
    }

    if (game->tactical_ai) {
        smart_kickout_target(game, kicking, &plan, &tx, &tz);
    } else {
        plan = game->kickout_plan > 0 ? game->kickout_plan : 2;
        kickout_spot(kicking, plan, &tx, &tz);
    }
    own_goal_x = goal_x_of(1 - kicking);

    /* Select receiver roles before arc movement.  A receiver with an arc
     * waypoint executes both under the composite decision recorded below. */
    for (i = 0; i < 2; i++) {
        int idx = kickout_receiver_index(game, kicking, plan, tz, i);
        if (idx == game->ball_player || game->players[kicking][idx].off || covering[idx]) continue;
        if (kicking == 0 && game->human_team[0] && idx == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && idx == game->team_selected[1]) continue;
        receiver_role[idx] = 1;
    }

    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *m = &game->players[kicking][i];
        float gd;
        if (i == game->ball_player || m->off || covering[i]) continue;
        if (kicking == 0 && game->human_team[0] && i == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && i == game->team_selected[1]) continue;
        gd = game_distance_to_goal(1 - kicking, m->x, m->z);
        if (gd < GAME_SCORING_ARC + 3.0f) {
            float dx = m->x - own_goal_x;
            float dz = m->z - GAME_PITCH_WIDTH * 0.5f;
            float gl = sqrtf(dx * dx + dz * dz);
            float out_x, out_z;
            if (!initialized[kicking][i]) {
                initializers[kicking][i] = kickout_own_restart_initialization(
                    game, kicking, i, chasers, delta_time);
                initialized[kicking][i] = 1;
            }
            if (gl < 1.0f) {
                dx = dir;
                dz = gaa_lateral_offset(kicking, (i & 1) ? 0.35f : -0.35f);
                gl = sqrtf(dx * dx + dz * dz);
            }
            out_x = own_goal_x + (dx / gl) * (GAME_SCORING_ARC + 5.0f);
            out_z = GAME_PITCH_WIDTH * 0.5f + (dz / gl) * (GAME_SCORING_ARC + 5.0f);
            ai_move_to(game, m, kicking, i, out_x, out_z, delta_time);
            roles[kicking][i] |= KICKOUT_ROLE_ARC_CLEAR;
            ai_handled[kicking][i] = 1;
            if (!receiver_role[i])
                kickout_record_role(game, m, initializers[kicking][i], roles[kicking][i]);
        }
    }
    for (i = 0; i < 2; i++) {
        int idx = kickout_receiver_index(game, kicking, plan, tz, i);
        float ox, oz;
        if (game->tactical_ai) {
            ox = tx + dir * (i ? 4.0f : -2.0f);
            oz = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (i ? 6.0f : -6.0f);
        } else {
            ox = tx + dir * (i ? 5.0f : -3.0f);
            oz = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (i ? 8.0f : -8.0f);
        }
        if (idx == game->ball_player || game->players[kicking][idx].off || covering[idx]) continue;
        if (kicking == 0 && game->human_team[0] && idx == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && idx == game->team_selected[1]) continue;
        if (game_distance_to_goal(1 - kicking, ox, oz) < GAME_SCORING_ARC + 4.0f)
            ox = own_goal_x + dir * (GAME_SCORING_ARC + 5.0f);
        if (!initialized[kicking][idx]) {
            initializers[kicking][idx] = kickout_own_restart_initialization(
                game, kicking, idx, chasers, delta_time);
            initialized[kicking][idx] = 1;
        }
        ai_move_to(game, &game->players[kicking][idx], kicking, idx, ox, oz, delta_time);
        roles[kicking][idx] |= KICKOUT_ROLE_RECEIVER;
        ai_handled[kicking][idx] = 1;
        kickout_record_role(game, &game->players[kicking][idx],
                            initializers[kicking][idx], roles[kicking][idx]);
    }
    depth = game->press_height == 2 ? 43.0f : game->press_height == 0 ? 70.0f : game->tactical_ai ? 42.0f : 54.0f;
    if (game->tactical_ai && game->tactical_shape[1 - kicking] == GAME_TACTIC_HIGH_PRESS)
        depth = fminf(depth, 43.0f);
    else if (game->tactical_ai && game->tactical_shape[1 - kicking] == GAME_TACTIC_ZONAL_12)
        depth = fmaxf(depth, 65.0f);
    line = (kicking == 0 ? 0.0f : GAME_PITCH_LENGTH) + dir * depth;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *m = &game->players[1 - kicking][i];
        if (m->off) continue;
        if ((1 - kicking) == 0 && game->human_team[0] && i == game->selected_player) continue;
        if ((1 - kicking) == 1 && game->human_team[1] && i == game->team_selected[1]) continue;
        if (ai_handled[1 - kicking][i]) continue;      /* keeping three in each half comes before pressing */
        if (!initialized[1 - kicking][i]) {
            initializers[1 - kicking][i] = kickout_own_restart_initialization(
                game, 1 - kicking, i, chasers, delta_time);
            initialized[1 - kicking][i] = 1;
        }
        if (fabsf(m->x - line) > 3.5f) {
            float fx, fz;
            gaa_formation_position(i, &fx, &fz);
            ai_move_to(game, m, 1 - kicking, i, line,
                       (1 - kicking) == 0 ? fz : GAME_PITCH_WIDTH - fz,
                       delta_time);
        } else {
            if (initializers[1 - kicking][i] == KICKOUT_INIT_HOLD)
                tactical_observe_hold(&m->tactical_observation, game->tactical_tick,
                                      "kickout_press", "hold kickout press line");
            m->movement *= 0.4f;
        }
        roles[1 - kicking][i] |= KICKOUT_ROLE_PRESS;
        ai_handled[1 - kicking][i] = 1;
        kickout_record_role(game, m, initializers[1 - kicking][i], roles[1 - kicking][i]);
    }

    /* A keeper waypoint without a later arc/receiver role is itself the one
     * authoritative restart decision. */
    for (i = 1; i <= 3; i += 2) {
        GamePlayer *m = &game->players[kicking][i];
        float rx, rz;
        if (initializers[kicking][i] != KICKOUT_INIT_KEEPER ||
            (roles[kicking][i] & (KICKOUT_ROLE_ARC_CLEAR | KICKOUT_ROLE_RECEIVER)))
            continue;
        rx = kicking == 0 ? 36.0f : GAME_PITCH_LENGTH - 36.0f;
        rz = i == 1 ? 14.0f : GAME_PITCH_WIDTH - 14.0f;
        tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                                rx, rz, -1, -1);
        set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER, "open short kickout pocket");
        ai_handled[kicking][i] = 1;
    }
}

/* Both sides take up their places while the keeper is still walking up with the ball (#1052). */
static void shape_kickout(GameState *game, float delta_time, const int *chasers)
{
    int walking = restart_walking(game);
    if (walking) {
        game->ball_team = game->restart_walk_team;
        game->ball_player = game->restart_walk_player;
    }
    shape_kickout_for(game, delta_time, chasers);
    if (walking) game->ball_team = game->ball_player = -1;
}

/* ---- Working the arc. With the defence back, a side does not run into it: the ball goes around the
 * 40 m arc and back until a man is free inside, there is a gap to run at, or a clear two-pointer.
 * Tactical AI, computer carriers only. ----------------------------------------------------------- */
#define CUT_OUT 0.55f
#define ARC_RADIUS 43.0f            /* metres from goal the ball is worked at */
#define ARC_WIDER 1.12f             /* two-pointers on the run go astray more: 37% went over in 2026 */
#define ARC_GIVE 2.1f               /* seconds: he moves it on before they step in on him */
#define ARC_OPEN 11.0f              /* metres of grass between him and the posts: he does not stop to go round */
#define ARC_JOG 4.6f                /* m/s with the ball */
#define ARC_FROM 51.0f              /* arriving */
#define ARC_BROKEN 33.5f            /* he is through */
#define ARC_LEFT 60.0f
#define ARC_DEFENCE 3               /* defenders back inside before it is worth being patient */
#define ARC_ANGLE 0.85f             /* radians either side of the posts */
#define ARC_CONTAIN 2.7f            /* metres the man on the ball stands off */
#define ARC_STEP_IN 2.8f            /* seconds on the ball before he comes in for the tackle */
#define ARC_SIT_OFF 5.0f            /* metres markers leave men outside the arc */
#define BACK_FROM 88.0f             /* metres from their goal at which the ball starts bringing them back */
#define BACK_SPEED 7.6f
#define ARC_PATIENCE 25.0f          /* seconds: after this a half chance will do */
#define COUNTER_BACK 1              /* defenders between him and goal */
#define COUNTER_SET 6               /* defenders inside 48 m of their goal: they are set, the counter is over */
#define COUNTER_LONGEST 14.0f       /* seconds */
#define GOAL_ON 12.5f               /* metres of grass in front of him that make a goal worth going for */
#define COUNTER_IN 21.0f            /* metres: on a counter he looks to get this close before he shoots */
#define BUILD_UP_SPEED 5.3f

static int defenders_back(const GameState *game, int att, float radius)
{
    int i, n = 0;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - att][i];
        n += !d->off && game_distance_to_goal(att, d->x, d->z) < radius;
    }
    return n;
}

/* Angle round the arc from straight in front of the posts, + towards +z. */
static float arc_angle(int att, float x, float z)
{
    return am_atan2f(z - GAME_PITCH_WIDTH * 0.5f, fmaxf(fabsf(goal_x_of(att) - x), 0.5f));
}

static void arc_point(int att, float angle, float radius, float *x, float *z)
{
    *x = goal_x_of(att) - (att == 0 ? 1.0f : -1.0f) * am_cosf(angle) * radius;
    *z = clampf(GAME_PITCH_WIDTH * 0.5f + am_sinf(angle) * radius, 3.0f, GAME_PITCH_WIDTH - 3.0f);
}

static void update_arc_spell(GameState *game, float delta_time)
{
    int att = game->ball_team;
    float gd;
    if (!game->tactical_ai || game->restart_pending || game->shootout_active) {
        game->arc_time = 0.0f;
        game->counter_on = 0;
        game->poss_team = -1;
        return;
    }
    if (att >= 0 && game->ball_player >= 0) {
        if (att != game->poss_team) {           /* taken off them, with their men the wrong side of the ball */
            game->counter_on = game->poss_team >= 0;
            game->poss_time = 0.0f;
            game->poss_team = att;
        } else game->poss_time += delta_time;
        /* on until they are set and back, or it has come to nothing */
        if (game->counter_on && (game->poss_time > COUNTER_LONGEST || defenders_back(game, att, 48.0f) >= COUNTER_SET))
            game->counter_on = 0;
    }
    if (att < 0 || game->ball_player < 0) {     /* on its way from one man to the next, or lost */
        if (game->arc_time > 0.0f && game->ball.in_flight && game->last_release_team == game->arc_team)
            game->arc_time += delta_time;
        else game->arc_time = 0.0f;
        return;
    }
    if (game->human_team[att] || (game->arc_time > 0.0f && att != game->arc_team)) { game->arc_time = 0.0f; return; }
    gd = game_distance_to_goal(att, game->ball.x, game->ball.z);
    if (game->arc_time > 0.0f) {
        game->arc_time = gd < ARC_BROKEN || gd > ARC_LEFT ? 0.0f : game->arc_time + delta_time;
    } else if (!game->counter_on && gd > GAME_SCORING_ARC && gd < ARC_FROM && defenders_back(game, att, 48.0f) >= ARC_DEFENCE) {
        const GamePlayer *c = &game->players[att][game->ball_player];
        game->arc_time = delta_time;
        game->arc_drive = game->arc_look = 0.0f;
        game->arc_looked = -ARC_LOOK_AGAIN;
        game->arc_had = 0;
        game->arc_team = att;
        /* on round the way he is running, or to the open side */
        game->arc_side = fabsf(c->vel_z) > 2.0f ? (c->vel_z > 0.0f ? 1 : -1) : (c->z < GAME_PITCH_WIDTH * 0.5f ? 1 : -1);
    }
    if (game->arc_time > 0.0f) {
        float a = arc_angle(att, game->ball.x, game->ball.z);
        if (a > ARC_ANGLE * 0.85f) game->arc_side = -1;          /* the end of the arc: back the other way */
        else if (a < -ARC_ANGLE * 0.85f) game->arc_side = 1;
        if (game->arc_drive > 0.0f) game->arc_drive -= delta_time;
        if (game->arc_look > 0.0f) game->arc_look = fmaxf(game->arc_look - delta_time, 0.0f);
        if (game->arc_had != 1 + game->ball_player) {       /* it has gone back to a man on his own: no hurry */
            const GamePlayer *c = &game->players[att][game->ball_player];
            game->arc_look = game->arc_had && game->arc_time - game->arc_looked >= ARC_LOOK_AGAIN && gd > ARC_LOOK_FROM && nearest_defender_distance(game, att, c->x, c->z) > ARC_LOOK_ROOM ?
                             ARC_LOOK_LEAST + ARC_LOOK_MORE * frand01(game) : 0.0f;
            game->arc_had = 1 + game->ball_player;
            if (game->arc_look > 0.0f) game->arc_looked = game->arc_time;
        }
    } else {
        game->arc_look = 0.0f;
        game->arc_had = 0;
    }
}

/* The man with it out behind is having a look, and nobody has come out to him. */
static int having_a_look(const GameState *game, int team)
{
    return game->arc_look > 0.0f && game->arc_time > 0.0f && game->arc_team == team && game->arc_drive <= 0.0f && game->ball_team == team && game->ball_player >= 0 &&
           nearest_defender_distance(game, team, game->players[team][game->ball_player].x, game->players[team][game->ball_player].z) > ARC_LOOK_ROOM;
}

/* Too few of them back to stop a run: this is a counter-attack, so go. Otherwise there is no hurry. */
static int counter_attack(const GameState *game, int team, float goal_distance)
{
    return (game->counter_on && game->poss_team == team) || defenders_back(game, team, goal_distance - 1.0f) <= COUNTER_BACK;
}

static int working_arc(const GameState *game, int team)
{
    return game->arc_time > 0.0f && game->arc_team == team;
}

/* The defender on the ball holds him up until he runs at them or keeps it too long. */
static int arc_contains(const GameState *game, int att)
{
    return working_arc(game, att) && game->ball_team == att && game->ball_player >= 0 && game->arc_drive <= 0.0f &&
           game->players[att][game->ball_player].held_time <= 0.0f && (game->team_possession_time[att] < ARC_STEP_IN || having_a_look(game, att));
}

static int half_can_spare(const GameState *game, int team, int player, float x);

/* Men either side of the ball around the arc, one behind it, and two making runs inside. */
static void arc_support(GameState *game, int att, const GamePlayer *c, const int *chasers, float delta_time)
{
    static const float along[5] = { 9.0f, -9.0f, 21.0f, -21.0f, 0.0f };
    float a = arc_angle(att, c->x, c->z);
    int k, player;
    for (k = 0; k < 7; k++) {
        float x, z, bd = 40.0f * 40.0f;
        int best = -1;
        if (k < 4) {
            float at = a + along[k] / ARC_RADIUS;
            if (fabsf(at) > ARC_ANGLE) at = a - along[k] * 1.45f / ARC_RADIUS;     /* no room that way */
            arc_point(att, at, ARC_RADIUS + (k < 2 ? 1.0f : 0.0f), &x, &z);
        } else if (k == 4) arc_point(att, a * 0.45f, ARC_OUT, &x, &z);      /* out behind it and towards the middle, so that he can send it either way */
        else {      /* out to show, then a hard run across the goal; the two take turns */
            float turn = fmodf(game->arc_time + (k == 5 ? 0.0f : 2.5f), 5.0f);
            float side = k == 5 ? 1.0f : -1.0f;
            if (turn < 2.4f) arc_point(att, a * 0.4f + side * 0.45f, 32.0f, &x, &z);
            else arc_point(att, a * 0.6f - side * 0.10f, 23.0f, &x, &z);
        }
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *m = &game->players[att][player];
            float d;
            if (!ai_free(game, att, player, chasers) || player <= 3) continue;
            if (!half_can_spare(game, att, player, x)) continue;
            d = distance_squared(m->x, m->z, x, z);
            if (k >= 5 && player < 9) d += 200.0f;      /* forwards inside */
            if (k < 5 && player >= 13) d += 200.0f;
            if (d < bd) { bd = d; best = player; }
        }
        if (best < 0) continue;
        ai_handled[att][best] = 1;
        ai_move_to(game, &game->players[att][best], att, best, x, z, delta_time);
        set_ai_intent(game, &game->players[att][best], k < 2 || k == 4 ? GAME_AI_SUPPORT_CLOSE : GAME_AI_SUPPORT_DEEP,
                      k < 4 ? "show for it around the arc" : k == 4 ? "sit behind the ball to recycle" :
                      "cut inside the arc");
    }
}

static float stamina_scale(const GamePlayer *p);

/* Three stay in each half. Would they still, if this man headed for x? Whoever a person plays is not counted on. */
static int half_can_spare(const GameState *game, int team, int player, float x)
{
    float half = GAME_PITCH_LENGTH * 0.5f, side;
    int i, left = 0;
    if (!game->enforce_three_v_three) return 1;
    side = game->players[team][player].x > half ? 1.0f : -1.0f;
    if ((x - half) * side > 1.0f) return 1;                 /* not leaving */
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *m = &game->players[team][i];
        if (i == player || m->off || human_controls(game, team, i)) continue;
        left += (fminf((m->x - half) * side, (m->x + m->vel_x * 0.8f - half) * side)) > 2.0f;
    }
    return left >= 3;
}

/* The other side is coming: half backs, midfield and half forwards get in behind the ball and fill the
 * space in front of goal. First those caught upfield, who run; after the marking, whoever has no man. */
static void get_men_back(GameState *game, float delta_time, const int *chasers, int caught)
{
    int att = game->ball_team, def = 1 - att, player;
    float near, dir;
    if (!game->tactical_ai || att < 0 || game->human_team[att] || game->restart_pending) return;
    near = clampf((BACK_FROM - game_distance_to_goal(att, game->ball.x, game->ball.z)) / 14.0f, 0.0f, 1.0f);
    if (near <= 0.0f) return;
    dir = def == 0 ? 1.0f : -1.0f;
    for (player = 4; player <= 11; player++) {
        GamePlayer *m = &game->players[def][player];
        float fx, fz, tx, tz, dx, dz, d, step, band = player <= 6 ? 27.0f : player <= 8 ? 34.0f : 38.0f;
        if (!ai_free(game, def, player, chasers)) continue;
        gaa_team_formation(def, player, &fx, &fz);
        tx = def == 0 ? band : GAME_PITCH_LENGTH - band;
        if (!half_can_spare(game, def, player, tx)) continue;
        tz = GAME_PITCH_WIDTH * 0.5f + (fz - GAME_PITCH_WIDTH * 0.5f) * 0.55f + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.35f;
        if (caught ? (m->x - tx) * dir < 6.0f || (m->x - game->ball.x) * dir < -12.0f : near < 1.0f) continue;
        spread_target(game, m, def, &tx, &tz);
        tactical_observe_target(&m->tactical_observation, game->tactical_tick, tx, tz, -1, -1);
        set_ai_intent(game, m, GAME_AI_FORMATION, caught ? "get back behind the ball" : "fill the space in front of goal");
        ai_handled[def][player] = 1;
        dx = tx - m->x; dz = tz - m->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d < 0.8f) { m->movement *= 0.5f; continue; }
        step = fminf(game_arrive_speed(game, caught ? BACK_SPEED * stamina_scale(m) : AI_JOG_SPEED, d) * delta_time, d);
        m->facing_x = dx / d; m->facing_z = dz / d;
        m->x += m->facing_x * step;
        m->z += m->facing_z * step;
        m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
    }
}

/* The man on the ball is being closed down: where near him could a team-mate take a hand-pass? The best of a ring
 * of spots round him - clear of defenders, an open line to it, not far for the man going there - away from
 * `other` if somebody is showing there already. Returns 0 when he has room and nobody need come. */
#define SHOW_WHEN 4.5f              /* metres between him and the nearest of them */
#define SHOW_FRESH 1.2f             /* and always as he takes it */
#define SHOW_SPOTS 12
static float pass_lane(const GameState *game, int team, float x1, float z1, float x2, float z2);

static int show_for_him(const GameState *game, int att, const GamePlayer *c, const float *other, float *x, float *z)
{
    float dir = att == 0 ? 1.0f : -1.0f, best = -1.0e9f, bx = 0.0f, bz = 0.0f;
    float cx = c->x + c->vel_x * 0.6f, cz = c->z + c->vel_z * 0.6f;
    int k, i;
    if (c->held_time <= 0.0f && game->team_possession_time[att] > SHOW_FRESH &&
        nearest_defender_distance(game, att, c->x, c->z) > SHOW_WHEN) return 0;
    for (k = 0; k < SHOW_SPOTS * 2; k++) {
        float a = (float)(k % SHOW_SPOTS) * 6.2831853f / (float)SHOW_SPOTS, r = k < SHOW_SPOTS ? 6.0f : 9.0f;
        float px = cx + am_cosf(a) * r, pz = cz + am_sinf(a) * r, room, lane, score, run = 1.0e9f;
        if (px < 3.0f || px > GAME_PITCH_LENGTH - 3.0f || pz < 3.0f || pz > GAME_PITCH_WIDTH - 3.0f) continue;
        if (other && distance_squared(px, pz, other[0], other[1]) < 6.0f * 6.0f) continue;
        room = nearest_defender_distance(game, att, px, pz);
        lane = pass_lane(game, att, cx, cz, px, pz);
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *m = &game->players[att][i];
            if (m->off || m == c || player_busy(m)) continue;
            run = fminf(run, distance_squared(m->x, m->z, px, pz));
        }
        score = fminf(room, 7.0f) + fminf(lane, 4.0f) - sqrtf(run) * 0.45f + (px - c->x) * dir * 0.12f;
        if (score > best) { best = score; bx = px; bz = pz; }
    }
    if (best < -1.0e8f) return 0;
    *x = bx;
    *z = bz;
    return 1;
}

#define SUPPORT_RUNS 4
#define COVER_MEN 2
static const float cover_depth[COVER_MEN] = { 6.5f, 7.5f };    /* metres goal-side of the ball */
static const float cover_across[COVER_MEN] = { 0.0f, 8.0f };   /* and towards the open side */

/* Who picks up whom. The best-placed pairs are settled first, and a man already between his opponent and the
 * goal is worth more than one who would have to run back round him. */
#define MARK_BEHIND 1.5f        /* metres of running each metre on the wrong side counts for */
#define MARK_REACH 26.0f
#define MARK_GOAL_SIDE 1.8f
#define MARK_LEAD 0.7f          /* seconds of his man's run he reads */
#define MARK_GET_BACK 0.60f     /* m/s faster than his man for each metre he is short of where he wants to be, goal side */
static void mark_up(GameState *game, int team, int markers, float from_goal, const int *chasers, float delta_time)
{
    int att = 1 - team, man[GAME_TEAM_SIZE], taken[GAME_TEAM_SIZE] = { 0 }, player, k;
    float goal = goal_x_of(att), out = goal < 1.0f ? 1.0f : -1.0f;      /* away from the goal he defends */
    for (player = 0; player < GAME_TEAM_SIZE; player++) man[player] = -1;
    for (;;) {
        float best = 1.0e9f;
        int who = -1, whom = -1;
        for (player = 1; player <= markers; player++) {
            const GamePlayer *d = &game->players[team][player];
            if (man[player] >= 0 || !ai_free(game, team, player, chasers)) continue;
            for (k = 1; k < GAME_TEAM_SIZE; k++) {
                const GamePlayer *a = &game->players[att][k];
                float gap, cost;
                if (a->off || taken[k] || k == game->ball_player || fabsf(a->x - goal) > from_goal) continue;
                gap = sqrtf(distance_squared(a->x, a->z, d->x, d->z));
                if (gap > MARK_REACH) continue;
                cost = gap + MARK_BEHIND * fmaxf((d->x - a->x) * out, 0.0f);
                if (cost < best) { best = cost; who = player; whom = k; }
            }
        }
        if (who < 0) break;
        man[who] = whom;
        taken[whom] = 1;
    }
    for (player = 1; player <= markers; player++) {
        GamePlayer *m = &game->players[team][player];
        const GamePlayer *a;
        float mx, mz;
        if (man[player] < 0) continue;
        a = &game->players[att][man[player]];
        ai_handled[team][player] = 1;
        /* He goes with his man's run towards goal, stays put when he comes away from it, and works harder the further he is on the wrong side of him. */
        gaa_goalside_point(a->x + (a->vel_x * out < 0.0f ? a->vel_x * MARK_LEAD : 0.0f), a->z + a->vel_z * MARK_LEAD, goal, GAME_PITCH_WIDTH * 0.5f,
                           /* around the arc markers hold the line inside it, not follow him out */
                           working_arc(game, att) && game_distance_to_goal(att, a->x, a->z) > GAME_SCORING_ARC - 2.0f ?
                           ARC_SIT_OFF : MARK_GOAL_SIDE, &mx, &mz);
        ai_run_to(game, m, team, player, mx, mz, player_speed_now(a) + MARK_GET_BACK * fmaxf((m->x - mx) * out, 0.0f), delta_time);
        tactical_observe_target(&m->tactical_observation, game->tactical_tick, mx, mz, att, man[player]);
        set_ai_intent(game, m, GAME_AI_MARK_GOALSIDE, "mark attacker goal-side");
    }
}

/* Runs off the ball. Forwards and midfielders who are not already supporting the man in possession lose their markers:
 * a step the wrong way, then a hard run - out in front to show for it, away to the wing, or in behind - into the best
 * space there is, a couple of them at a time and never two to the same place. The man he drags with him leaves a gap. */
#define DARTS_MOST 2
#define DART_LASTS 2.7f             /* seconds, the step the wrong way and all */
#define DART_FEINT 0.35f
#define DART_REST 2.4f
#define DART_PACE 7.4f
#define DART_NEAR 11.0f             /* metres from the man on the ball it has to end */
#define DART_FAR 40.0f
#define DART_WORTH 14.0f
#define DART_ROOM 2.0f             /* what a metre clear of the nearest opponent is worth: grass is the point of the run */
#define DART_ROOM_MOST 14.0f
#define DART_UP 0.08f               /* what a metre nearer goal is worth */
#define DART_SPOTS 7
static void make_runs(GameState *game, int att, const GamePlayer *c, const int *chasers, float delta_time)
{
    static const float up[DART_SPOTS] = { -11.0f, -9.0f, -9.0f, 3.0f, 3.0f, 13.0f, 13.0f };
    static const float over[DART_SPOTS] = { 0.0f, 9.0f, -9.0f, 13.0f, -13.0f, 6.0f, -6.0f };
    float dir = att == 0 ? 1.0f : -1.0f, best = DART_WORTH, bx = 0.0f, bz = 0.0f;
    int player, k, i, on = 0, who = -1;
    for (player = 7; player < GAME_TEAM_SIZE; player++) {
        GamePlayer *m = &game->players[att][player];
        if (m->dart_time > 0.0f && !ai_free(game, att, player, chasers)) m->dart_time = -DART_REST;      /* he has something else to do now */
        on += m->dart_time > 0.0f;
    }
    if (on < DARTS_MOST && game->tactical_tick % 6u == 0u)
        for (player = 7; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *m = &game->players[att][player];
            if (m->dart_time != 0.0f || !ai_free(game, att, player, chasers) || (m->x - c->x) * dir < 6.0f) continue;
            for (k = 0; k < DART_SPOTS; k++) {
                float x = m->x + up[k] * dir, z = m->z + over[k], d, room, score;
                if (z < 4.0f || z > GAME_PITCH_WIDTH - 4.0f || fabsf(goal_x_of(att) - x) < 12.0f) continue;
                if (player >= 12 && (x - (att == 0 ? 74.0f : 66.0f)) * dir < 0.0f) continue;
                if (player == 13 && (x - (att == 0 ? FULL_FORWARD_UP : GAME_PITCH_LENGTH - FULL_FORWARD_UP)) * dir < 0.0f) continue;
                if (!half_can_spare(game, att, player, x)) continue;
                d = sqrtf(distance_squared(x, z, c->x, c->z));
                if (d < DART_NEAR || d > DART_FAR || (x - c->x) * dir < 3.0f) continue;
                for (i = 1; i < GAME_TEAM_SIZE; i++) {      /* somebody is there, or on his way */
                    const GamePlayer *o = &game->players[att][i];
                    if (o == m || o->off) continue;
                    if (distance_squared(x, z, o->x, o->z) < 9.0f * 9.0f || (o->dart_time > 0.0f && distance_squared(x, z, o->dart_x, o->dart_z) < 12.0f * 12.0f)) break;
                }
                if (i < GAME_TEAM_SIZE) continue;
                room = nearest_defender_distance(game, att, x, z);
                score = DART_ROOM * fminf(room, DART_ROOM_MOST) + 0.5f * fminf(pass_lane(game, att, c->x, c->z, x, z), 4.0f) - fabsf(d - 24.0f) * 0.10f + up[k] * DART_UP;
                if (score > best) { best = score; who = player; bx = x; bz = z; }
            }
        }
    if (who >= 0) {
        GamePlayer *m = &game->players[att][who];
        m->dart_x = bx; m->dart_z = bz; m->dart_time = DART_LASTS;
    }
    for (player = 7; player < GAME_TEAM_SIZE; player++) {
        GamePlayer *m = &game->players[att][player];
        int feint;
        if (m->dart_time <= 0.0f || !ai_free(game, att, player, chasers)) continue;
        feint = m->dart_time > DART_LASTS - DART_FEINT;
        if (!feint && distance_squared(m->x, m->z, m->dart_x, m->dart_z) < 1.5f * 1.5f) { m->dart_time = -DART_REST; continue; }
        ai_handled[att][player] = 1;
        ai_run_to(game, m, att, player, feint ? 2.0f * m->x - m->dart_x : m->dart_x, feint ? 2.0f * m->z - m->dart_z : m->dart_z,
                  feint ? 0.0f : DART_PACE * (0.6f + 0.4f * stamina_scale(m)), delta_time);
        set_ai_intent(game, m, GAME_AI_SUPPORT_DEEP, feint ? "a step the wrong way to lose his man" : (m->dart_x - m->x) * dir < -4.0f ? "come out in front to show for it" : "run into space");
    }
}

static void update_support_and_marking(GameState *game, float delta_time, const int *chasers)
{
    int team, player, k;
    /* Symmetric 1-2 give-and-go overlap runs for teammates who just passed */
    for (team = 0; team < 2; team++) {
        float dir = team == 0 ? 1.0f : -1.0f;
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            GamePlayer *m = &game->players[team][player];
            if (m->off || m->give_and_go_time <= 0.0f) continue;
            if (team == 0 && game->human_team[0] && player == game->selected_player) continue;
            if (game->human_team[team] && player == game->team_selected[team]) continue;
            /* The chaser, picker and carrier already have their orders for this tick. */
            if (!ai_free(game, team, player, chasers)) continue;
            ai_handled[team][player] = 1;
            ai_move_to(game, m, team, player, m->x + dir * 16.0f, m->z, delta_time);
            set_ai_intent(game, m, GAME_AI_SUPPORT_DEEP, "1-2 overlap run");
        }
    }
    /* Symmetric support: loop off the shoulder + sprint into 40m arc / diagonal space */
    if (game->ball_team >= 0 && game->ball_player >= 0) {
        int att = game->ball_team;
        const GamePlayer *c = &game->players[att][game->ball_player];
        float side = c->z < GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
        float dir = att == 0 ? 1.0f : -1.0f;
        /* Tactical AI: a man off the shoulder, one ahead, one wide and one behind to recycle it, so the
         * carrier always has a pass on. Ahead and across are where he runs and the open side of the pitch. */
        static const float run_ahead[SUPPORT_RUNS] = { 2.2f, 14.0f, 4.0f, -8.0f };
        static const float run_across[SUPPORT_RUNS] = { -5.2f, 12.0f, 13.5f, 3.0f };
        int runs = game->tactical_ai ? SUPPORT_RUNS : 2;
        float shown[2] = { 0.0f, 0.0f };
        int showing = 0;
        if (working_arc(game, att)) {
            arc_support(game, att, c, chasers, delta_time);
            runs = 0;
        }
        for (k = 0; k < runs; k++) {
            int best = -1; float bd = 34.0f * 34.0f;
            float rx = c->x + dir * (game->tactical_ai ? run_ahead[k] : k == 0 ? 3.0f : 13.0f);
            float rz = c->z + side * (game->tactical_ai ? run_across[k] : k == 0 ? -7.5f : 11.0f);
            int show = game->tactical_ai && (k == 0 || k == 3) && show_for_him(game, att, c, showing ? shown : NULL, &rx, &rz);
            if (k == 3 && game->tactical_ai && game->human_team[att] && !game->counter_on && defenders_back(game, att, 48.0f) >= ARC_DEFENCE) {
                float out = game_distance_to_goal(att, c->x, c->z);      /* they are back and set: a man on his own out behind you, to start again through */
                if (out > ARC_BROKEN - 6.0f && out < ARC_LOOK_FROM) { arc_point(att, arc_angle(att, c->x, c->z) * 0.45f, ARC_OUT, &rx, &rz); show = 0; }
            }
            if (show) { shown[0] = rx; shown[1] = rz; showing = 1; }
            else if (k == 1 && game->tactical_ai && game_distance_to_goal(att, c->x, c->z) <= CROSS_FROM + 4.0f &&
                     fabsf(c->z - GAME_PITCH_WIDTH * 0.5f) >= CROSS_WIDE) {     /* he is in on one side: in at the far post */
                rx = goal_x_of(att) - dir * FAR_POST_OUT;
                rz = GAME_PITCH_WIDTH * 0.5f + side * FAR_POST_WIDE;
                show = 1;
            }
            for (player = 1; player < GAME_TEAM_SIZE; player++) {
                const GamePlayer *m = &game->players[att][player];
                float d;
                if (!ai_free(game, att, player, chasers)) continue;
                if (game->tactical_ai && game->enforce_three_v_three &&
                    !game_can_cross_half(game, att, player, rx))
                    continue;
                d = k < 2 && !show ? distance_squared(m->x, m->z, c->x, c->z) : distance_squared(m->x, m->z, rx, rz);
                if (d < bd) { bd = d; best = player; }
            }
            if (best < 0) break;
            ai_handled[att][best] = 1;
            ai_move_to(game, &game->players[att][best], att, best, rx, rz, delta_time);
            set_ai_intent(game, &game->players[att][best], k == 0 || k == 3 ? GAME_AI_SUPPORT_CLOSE : GAME_AI_SUPPORT_DEEP,
                          show && k == 1 ? "in at the far post" : show ? "show for the man being closed down" : k == 0 ? "loop off shoulder for handpass" : k == 1 ? "burst into arc / overlap pocket" :
                          k == 2 ? "hold the width for the switch" : "sit behind the ball to recycle");
        }
        if (game->tactical_ai && !game->counter_on && !working_arc(game, att)) make_runs(game, att, c, chasers, delta_time);
        if (game->tactical_ai) {
            /* Behind the man who presses: one covers the line to goal, one shuts the nearest pass inside. */
            int def = 1 - att;
            float gx = goal_x_of(att) - c->x, gz = GAME_PITCH_WIDTH * 0.5f - c->z;
            float gl = sqrtf(gx * gx + gz * gz);
            for (k = 0; k < COVER_MEN && gl > 12.0f; k++) {
                int best = -1; float bd = 24.0f * 24.0f;
                float cx = c->x + gx / gl * cover_depth[k] - gz / gl * side * dir * cover_across[k];
                float cz = c->z + gz / gl * cover_depth[k] + gx / gl * side * dir * cover_across[k];
                if (c->held_time > 0.0f) {      /* he is stopped: in from both sides */
                    float wing = k == 0 ? side * dir : -side * dir;
                    cx = c->x + gx / gl * 0.45f - gz / gl * wing * 0.95f;
                    cz = c->z + gz / gl * 0.45f + gx / gl * wing * 0.95f;
                }
                for (player = 1; player < GAME_TEAM_SIZE; player++) {
                    const GamePlayer *m = &game->players[def][player];
                    float d;
                    if (!ai_free(game, def, player, chasers)) continue;
                    if (game->enforce_three_v_three && !game_can_cross_half(game, def, player, cx)) continue;
                    d = distance_squared(m->x, m->z, cx, cz);
                    if (d < bd) { bd = d; best = player; }
                }
                if (best < 0) break;
                ai_handled[def][best] = 1;
                ai_move_to(game, &game->players[def][best], def, best, cx, cz, delta_time);
                if (c->held_time > 0.0f && bd < 1.5f * 1.5f) {      /* there: square up to him */
                    GamePlayer *m = &game->players[def][best];
                    float fx = c->x - m->x, fz = c->z - m->z, fl = sqrtf(fx * fx + fz * fz);
                    if (fl > 0.05f) { m->facing_x = fx / fl; m->facing_z = fz / fl; }
                }
                set_ai_intent(game, &game->players[def][best], GAME_AI_MARK_GOALSIDE,
                              k == 0 ? "cover behind the presser" : "shut the inside pass");
            }
        }
    }
    get_men_back(game, delta_time, chasers, 1);
    /* marking: backs (1-6, or 1-9 in high press; 1-3 only in zonal-12) pick up attackers goal-side */
    for (team = 0; team < 2; team++) {
        int att = 1 - team;
        float goal = goal_x_of(att);          /* the goal this team defends */
        int taken[GAME_TEAM_SIZE] = { 0 };
        int shape = game->tactical_ai ? game->tactical_shape[team] : GAME_TACTIC_TRADITIONAL;
        int max_marker = shape == GAME_TACTIC_HIGH_PRESS ? 9 :
                         shape == GAME_TACTIC_ZONAL_12 ? 3 : game->tactical_ai ? 9 : 6;
        if (game->ball_team != att) continue;
        if (game->tactical_ai) {
            mark_up(game, team, max_marker, shape == GAME_TACTIC_HIGH_PRESS ? 74.0f : 62.0f, chasers, delta_time);
            continue;
        }
        for (player = 1; player <= max_marker; player++) {
            int best = -1; float bd = 26.0f * 26.0f;
            if (!ai_free(game, team, player, chasers)) continue;
            for (k = 1; k < GAME_TEAM_SIZE; k++) {
                const GamePlayer *a = &game->players[att][k];
                float d;
                if (a->off || taken[k] || k == game->ball_player) continue;
                if (fabsf(a->x - goal) > (shape == GAME_TACTIC_HIGH_PRESS ? 74.0f : game->tactical_ai ? 62.0f : 50.0f)) continue;
                d = distance_squared(a->x, a->z, game->players[team][player].x, game->players[team][player].z);
                if (d < bd) { bd = d; best = k; }
            }
            if (best < 0) continue;
            taken[best] = 1;
            ai_handled[team][player] = 1;
            {
                const GamePlayer *a = &game->players[att][best];
                float mx, mz;
                gaa_goalside_point(a->x, a->z, goal, GAME_PITCH_WIDTH * 0.5f, 1.8f, &mx, &mz);
                ai_move_to(game, &game->players[team][player], team, player, mx, mz, delta_time);
                tactical_observe_target(&game->players[team][player].tactical_observation,
                                        game->tactical_tick, mx, mz, att, best);
                set_ai_intent(game, &game->players[team][player], GAME_AI_MARK_GOALSIDE, "mark attacker goal-side");
            }
        }
    }
    get_men_back(game, delta_time, chasers, 0);
}

static float stamina_scale(const GamePlayer *p)
{
    return gaa_stamina_scale(p->stamina);
}

static void update_stamina(GameState *game, const GameInput *home_in,
                           const GameInput *away_in, float delta_time)
{
    int team, player;
    const GaaSportProfile *profile = sport_profile();
    for (team = 0; team < 2; team++) {
        const GameInput *tin = (team == 0) ? home_in : away_in;
        int sel = (team == 0) ? game->selected_player : game->team_selected[1];
        float county_drain = game->use_role_profiles ?
            game_county_profile(team == 0 ? game->home_team : game->away_team).stamina_drain_scale : 1.0f;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            GamePlayer *p = &game->players[team][player];
            int sprint;
            if (p->stumble_time > 0.0f) {
                p->stumble_time -= delta_time;
                if (p->stumble_time < 0.0f) p->stumble_time = 0.0f;
            }
            if (p->stop_time < 0.0f) p->stop_time = fminf(p->stop_time + delta_time, 0.0f);
            if (p->stop_time > 0.0f && (game->ball_team != team || game->ball_player != player || game->restart_pending || p->stumble_time > 0.0f || p->held_time > 0.0f))
                p->stop_time = -STOP_REST;
            if (p->comes_down && (p->jump_time <= 0.0f || game->restart_pending)) {
                p->comes_down = 0;
                if (!game->restart_pending && !(game->ball_team == team && game->ball_player == player) && p->action == GAME_ACT_NONE) begin_action(p, GAME_ACT_FALL);
            }
            if (p->bowled_time > 0.0f) p->bowled_time = fmaxf(p->bowled_time - delta_time, 0.0f);
            if (p->punch_time > 0.0f) p->punch_time = fmaxf(p->punch_time - delta_time, 0.0f);
            if (p->jump_time <= 0.0f && (!human_controls(game, team, player) || game->ball_team >= 0 || !game->ball.in_flight || game->restart_pending)) p->up_for = 0;
            if (p->push_time < 0.0f) p->push_time = fminf(p->push_time + delta_time, 0.0f);
            if (p->push_time > 0.0f) update_push(game, team, player, delta_time);
            if (p->sold_time > 0.0f) p->sold_time = fmaxf(p->sold_time - delta_time, 0.0f);
            if (p->palm_time > 0.0f) p->palm_time = fmaxf(p->palm_time - delta_time, 0.0f);
            if (p->dart_time > 0.0f) {
                p->dart_time -= delta_time;
                if (p->dart_time <= 0.0f || game->restart_pending || game->ball_team == 1 - team) p->dart_time = -DART_REST;
            } else if (p->dart_time < 0.0f) p->dart_time = fminf(p->dart_time + delta_time, 0.0f);
            if (p->give_and_go_time > 0.0f) {
                p->give_and_go_time -= delta_time;
                if (p->give_and_go_time < 0.0f) p->give_and_go_time = 0.0f;
            }
            if (tin && player == sel)
                sprint = tin->sprint && !tin->jockey && !tin->shield && p->movement > 0.45f;
            else
                sprint = p->movement > 0.92f;
            if (p->off) p->shielding = 0;
            p->stamina = gaa_stamina_step(profile, p->stamina, p->off, sprint,
                                          p->movement, county_drain * cpu_tune(game, team)->stamina_drain,
                                          delta_time);
        }
    }
}

/* Where and when a runner can first take a ball in the air at chest height, running flat out.
 * Flown with the ball's own drag: a kick-pass loses a third of its pace on the way, and a man sent to
 * where it would go in a vacuum runs on past it. Returns 0 when it will be on the ground before he
 * gets there. */
static int meet_flight(const GameState *game, const GamePlayer *runner, float speed,
                       float *x, float *z, float *when)
{
    const float step = 0.05f, drag = game_ball_params()->drag_quadratic;
    float t, h = game->ball.height, bx = game->ball.x, bz = game->ball.z;
    float vx = game->ball.velocity_x, vy = game->ball.velocity_y, vz = game->ball.velocity_z;
    for (t = step; t < 2.6f; t += step) {
        float slow = 1.0f - drag * sqrtf(vx * vx + vy * vy + vz * vz) * step;
        float reach = speed * t + 0.6f;
        vx *= slow;
        vz *= slow;
        vy *= slow;
        bx += vx * step;
        bz += vz * step;
        h += vy * step - 0.5f * GAME_BALL_GRAVITY * step * step;
        vy -= GAME_BALL_GRAVITY * step;
        if (h < STRIDE_CATCH_LOW + 0.1f && vy < 0.0f) return 0;
        if (h > STRIDE_CATCH_HIGH - 0.2f) continue;
        if (distance_squared(runner->x, runner->z, bx, bz) > reach * reach) continue;
        *x = bx;
        *z = bz;
        *when = t;
        return 1;
    }
    return 0;
}

/* ---- High balls. Tactical AI only: a computer player goes up to meet the ball where a man can reach
 * it, instead of taking it out of the sky as he leaves the ground. ------------------------------- */
#define LEAP_TOP 2.80f              /* metres: ball height at full stretch, at the top of a good leap */
#define LEAP_LOW 2.00f              /* below this he takes it with his feet on the ground */
#define LEAP_NEAR 1.05f             /* metres from him, along the ground, that his hands cover */
#define LEAP_LEAD 0.42f             /* seconds from going up to being at the top */
#define LEAP_HANDS_UP 0.22f         /* seconds before his hands are above his head */
#define LEAP_LASTS 0.70f
#define LEAP_RIVAL 1.6f             /* a man of the other side in the air this near can break it */
#define LEAP_BREAK 0.5f
#define MARK_PLAYED_ON 0.7f         /* share of kick-out marks a computer player does not stop for */
#define THROW_IN_STEP 2.6f          /* m/s: midfielders shuffling under the throw-in */

static int leaps_to_meet(const GameState *game, int team, int player)
{
    return game->tactical_ai && !human_controls(game, team, player);
}

/* Seconds until the ball is in his reach overhead, or -1 if it is not going to be. */
static float leap_meets(const GameState *game, const GamePlayer *m)
{
    float t;
    for (t = 0.0f; t < 0.6f; t += 1.0f / 60.0f) {
        float h = game->ball.height + game->ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
        if (h < LEAP_LOW) { if (game->ball.velocity_y - GAME_BALL_GRAVITY * t < 0.0f) return -1.0f; continue; }
        if (h > LEAP_TOP) continue;
        if (distance_squared(m->x + m->vel_x * t, m->z + m->vel_z * t, game->ball.x + game->ball.velocity_x * t,
                             game->ball.z + game->ball.velocity_z * t) <= LEAP_NEAR * LEAP_NEAR)
            return t;
    }
    return -1.0f;
}

/* Where and when it drops to this height. */
static int comes_down(const GameState *game, float height, float *x, float *z, float *when)
{
    const float step = 0.02f, drag = game_ball_params()->drag_quadratic;
    float h = game->ball.height, bx = game->ball.x, bz = game->ball.z, t;
    float vx = game->ball.velocity_x, vy = game->ball.velocity_y, vz = game->ball.velocity_z;
    for (t = 0.0f; t < 3.0f; t += step) {
        float slow = 1.0f - drag * sqrtf(vx * vx + vy * vy + vz * vz) * step;
        if (h <= height && vy <= 0.0f) { *x = bx; *z = bz; *when = t; return t > 0.0f; }
        vx *= slow; vy *= slow; vz *= slow;
        bx += vx * step;
        bz += vz * step;
        h += vy * step - 0.5f * GAME_BALL_GRAVITY * step * step;
        vy -= GAME_BALL_GRAVITY * step;
    }
    return 0;
}

/* Where a dropping ball comes down into reach. Returns 0 if it already has, or never gets that high. */
static int overhead_spot(const GameState *game, float *x, float *z)
{
    /* flown with the ball's own drag, as meet_flight() does: a long kick drops metres short of the vacuum */
    const float step = 0.04f, drag = game_ball_params()->drag_quadratic, top = LEAP_TOP - 0.3f;
    float h = game->ball.height, bx = game->ball.x, bz = game->ball.z, t;
    float vx = game->ball.velocity_x, vy = game->ball.velocity_y, vz = game->ball.velocity_z;
    if (vy <= 0.0f && h <= top) return 0;
    for (t = 0.0f; t < 6.0f; t += step) {
        float slow = 1.0f - drag * sqrtf(vx * vx + vy * vy + vz * vz) * step, was = h;
        vx *= slow; vy *= slow; vz *= slow;
        bx += vx * step;
        bz += vz * step;
        h += vy * step - 0.5f * GAME_BALL_GRAVITY * step * step;
        vy -= GAME_BALL_GRAVITY * step;
        if (h > top || vy >= 0.0f) continue;
        if (was < top && t == 0.0f) return 0;
        *x = bx;
        *z = bz;
        return was >= top;          /* it did get up above him */
    }
    return 0;
}

/* ---- GAA-1102: tackles land when the players meet --------------------------------------------
 * Tactical AI only. The swing starts a stride away, the tackler runs with his man, and the outcome is
 * settled at contact from where both really are. Afterwards both carry on running, shoved apart. */
#define SHADOW_FROM 6.0f            /* metres from the carrier at which the man pressing mirrors him */
#define FLANK_FROM 1.9f             /* this close behind his man, a chaser draws level */
#define NEAR_PASS 1.7f              /* a runner going by nearer than this can be got at */
#define TACKLE_LANDS 0.20f          /* seconds from the swing to contact */
#define TACKLE_SOONEST 0.07f
#define TACKLE_WAITS 0.60f          /* seconds a person's tackle holds for a man still picking the ball up */
#define TACKLE_MEET 1.00f           /* metres: body to body, it lands now */
#define TACKLE_REACH 1.35f          /* metres at contact; further off he gets nothing */
#define TACKLE_BODY_GAP 0.78f       /* where he runs to, just off his man */
#define TACKLE_RUN_ACCEL 30.0f
#define TACKLE_FOUL_SHARE 0.10f
#define TACKLE_FOUL_COMPUTER 0.04f
#define TACKLE_FOUL_LATE 0.04f     /* and a computer player gets there late this often */
#define TACKLE_FOUL_ARC 0.11f       /* and more often still stepping out to a man lining it up at the arc */
#define TACKLE_WON_SHARE 0.20f      /* of the good ones; the rest are ridden */
#define TACKLE_WON_HUMAN 0.8f       /* a person picked his moment, and nobody else swings for him */
#define TACKLE_KNOCK_BACK 0.7f
#define TACKLE_SETTLE 0.9f          /* seconds he has his body round a ball he has just taken, */
#define TACKLE_SETTLE_WON 0.35f     /* so a computer player gets this share of what he would */
#define TACKLE_SETTLE_PACE 6.2f     /* unless he is going flat out: then he cannot shield it */
#define HELD_SHARE 0.5f            /* ridden hand tackles that stop the man all the same */
#define HELD_TIME 2.6f              /* s he has to get it away */
#define HELD_GATHER 0.75f           /* s before he can look up */
#define HELD_LOOK 2.2f              /* chances a second to get the ball away while he is held */
#define HELD_DRAGGED 0.2f           /* chances a second that two men or more bring him to the ground */
#define HELD_DOWN 0.15f            /* what happens to him then: down with it in his arms, */
#define HELD_TOO_LONG 0.23f         /* the whistle for holding it, */
#define HELD_PULLED 0.25f           /* or pulled down; or he gets away */
#define HELD_RING 1.8f              /* metres: a defender this close is in on him */
#define HELD_SPEED 1.3f
#define HELD_BRAKE 13.0f
#define SHOVE_DECAY 7.0f            /* m/s each second */

#define SHOULDER_CLOSES 0.28f       /* s a man has to get across to the shoulder he is going for */
#define SHOULDER_FROM 1.45f         /* metres: near enough to get across to him before he is gone */
#define SHOULDER_MEETS 0.58f        /* metres: they have met */
#define SHOULDER_MISSES 0.86f       /* and further off than this they never did */
#define SHOULDER_HOLDS 0.34f        /* s they stay leaning on each other */
#define SHOULDER_WHOLE (SHOULDER_CLOSES + SHOULDER_HOLDS + 0.06f)
#define SHOULDER_REST 1.6f          /* s before he goes in with another */

/* Rule 1.7: shoulder to shoulder on a man who has the ball or is playing it, or when both are going for it; never on a
 * goalkeeper in his small rectangle. */
static int may_be_shouldered(const GameState *game, int team, int index)
{
    const GamePlayer *p = &game->players[team][index];
    return !p->off && p->jump_time <= 0.0f && !(index == 0 && game_in_small_rectangle(team, p->x, p->z));
}

static void go_shoulder_to_shoulder(GamePlayer *who, int who_index, GamePlayer *man, int man_index, float lasts)
{
    who->shoulder_with = man_index + 1;
    man->shoulder_with = who_index + 1;
    who->shoulder_time = man->shoulder_time = lasts;
}

/* They have met. He gives, the man who went in gives, they both bounce off each other, or neither will: then they stay
 * shoulder to shoulder and run on. */
#define SHOULDER_PRESS 0.17f        /* s they push before anybody gives */
#define SHOULDER_STUCK 0.62f        /* s they stay on each other when neither gives */
#define SHOULDER_KNOCK 2.8f
#define SHOULDER_BOTH 2.1f
#define SHOULDER_STUMBLE 0.60f
typedef enum { SHOULDER_MAN_GIVES, SHOULDER_WHO_GIVES, SHOULDER_BOTH_GIVE, SHOULDER_NEITHER } ShoulderEnd;
static void shove(GamePlayer *p, float nx, float nz, float speed);
static void end_shoulder(GamePlayer *who, int who_index, GamePlayer *man, int man_index, ShoulderEnd how)
{
    float press = how == SHOULDER_NEITHER ? SHOULDER_STUCK : SHOULDER_PRESS;
    go_shoulder_to_shoulder(who, who_index, man, man_index, press + (how == SHOULDER_NEITHER ? 0.10f : SHOULDER_HOLDS));
    man->shoulder_end = man->shoulder_due = who->shoulder_due = 0;
    who->shoulder_end = (int)how + 1;
    who->shoulder_press = press;
}

/* Pushing: kept on each other, half the way each. Then whoever gives is knocked off his line. */
static void push_shoulders(GamePlayer *who, GamePlayer *man, float delta_time)
{
    float dx = man->x - who->x, dz = man->z - who->z, d = fmaxf(am_hypotf(dx, dz), 0.05f), in;
    ShoulderEnd how = (ShoulderEnd)(who->shoulder_end - 1);
    who->shoulder_press -= delta_time;
    if (who->shoulder_press > 0.0f) {
        in = clampf(d - SHOULDER_GAP, 0.0f, 2.4f * delta_time) * 0.5f;
        who->x += dx / d * in; who->z += dz / d * in; who->last_x += dx / d * in; who->last_z += dz / d * in;
        man->x -= dx / d * in; man->z -= dz / d * in; man->last_x -= dx / d * in; man->last_z -= dz / d * in;
        return;
    }
    who->shoulder_end = 0;
    if (how == SHOULDER_NEITHER || d > SHOULDER_MISSES) return;
    shove(man, dx / d, dz / d, how == SHOULDER_MAN_GIVES ? SHOULDER_KNOCK : how == SHOULDER_BOTH_GIVE ? SHOULDER_BOTH : 0.4f);
    shove(who, -dx / d, -dz / d, how == SHOULDER_WHO_GIVES ? SHOULDER_KNOCK : how == SHOULDER_BOTH_GIVE ? SHOULDER_BOTH : 0.4f);
    if (how != SHOULDER_WHO_GIVES) man->stumble_time = how == SHOULDER_BOTH_GIVE ? 0.7f * SHOULDER_STUMBLE : SHOULDER_STUMBLE;
    if (how != SHOULDER_MAN_GIVES) who->stumble_time = how == SHOULDER_BOTH_GIVE ? 0.7f * SHOULDER_STUMBLE : SHOULDER_STUMBLE;
}

static int tackle_style_for(const GameState *game, int def, const GamePlayer *who, const GamePlayer *carrier)
{
    float bx = who->x - carrier->x, bz = who->z - carrier->z, bl = sqrtf(bx * bx + bz * bz);
    float along = bl > 0.05f ? (bx * carrier->facing_x + bz * carrier->facing_z) / bl : 1.0f;
    float same_way = who->facing_x * carrier->facing_x + who->facing_z * carrier->facing_z;
    if (!may_be_shouldered(game, 1 - def, (int)(carrier - game->players[1 - def]))) return GAME_TACKLE_HAND;
    if (bl > SHOULDER_FROM) return GAME_TACKLE_HAND;
    return fabsf(along) < 0.75f && same_way > 0.5f && player_speed_now(carrier) > 3.0f &&
           player_speed_now(who) > 3.0f ? GAME_TACKLE_CHARGE : GAME_TACKLE_HAND;
}

static float closing_speed(const GamePlayer *a, const GamePlayer *b)
{
    float dx = b->x - a->x, dz = b->z - a->z, d = fmaxf(sqrtf(dx * dx + dz * dz), 0.05f);
    return ((a->vel_x - b->vel_x) * dx + (a->vel_z - b->vel_z) * dz) / d;
}

/* The carrier is running on to a man who would have to swing now to meet him. Weaker sides see it later. */
static int now_or_never(const GameState *game, int def, const GamePlayer *carrier)
{
    float lead = TACKLE_LANDS * 0.8f / cpu_tune(game, def)->tackle_commit;
    int i;
    if (!game->tactical_ai) return 0;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *m = &game->players[def][i];
        float dx = m->x - carrier->x, dz = m->z - carrier->z, d = sqrtf(dx * dx + dz * dz);
        float vx = carrier->vel_x - m->vel_x, vz = carrier->vel_z - m->vel_z, vv = vx * vx + vz * vz, when, by;
        if (m->off || d > 3.2f || d < 0.05f || m->tackle_cooldown > 0.0f || player_busy(m)) continue;
        if (dx * carrier->facing_x + dz * carrier->facing_z < 0.5f * d) continue;
        if (vv < 2.5f * 2.5f) continue;
        when = (vx * dx + vz * dz) / vv;                    /* until they are at their closest, */
        by = fabsf(vx * dz - vz * dx) / sqrtf(vv);          /* and how far apart he goes past */
        if (when > 0.0f && by < NEAR_PASS && (d - TACKLE_BODY_GAP) / sqrtf(vv) < lead) return 1;
    }
    return 0;
}

static void shove(GamePlayer *p, float nx, float nz, float speed)
{
    p->shove_x = nx * speed;
    p->shove_z = nz * speed;
}

static void knock_ball_loose(GameState *game, int def, float dx, float dz, float speed, float lift)
{
    game->ball_team = game->ball_player = -1;
    game->steps_carried = 0;
    game->ball.velocity_x = dx * speed;
    game->ball.velocity_z = dz * speed;
    game->ball.velocity_y = lift;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.25f;
    game->event_team = def;
}

static void land_tackle(GameState *game, int def, int tackler)
{
    int att = 1 - def, due, call, heavy, charge;
    GamePlayer *who = &game->players[def][tackler], *carrier;
    float dx, dz, d, nx, nz, roll, miss_at, foul_at, won_at, skill = 1.0f / cpu_tune(game, def)->tackle_commit;
    due = who->tackle_due;
    who->tackle_due = 0;
    if (game->ball_team != att || game->ball_player < 0 || game->protect_time > 0.0f) return;
    carrier = &game->players[att][game->ball_player];
    dx = carrier->x - who->x;
    dz = carrier->z - who->z;
    d = sqrtf(dx * dx + dz * dz);
    charge = who->tackle_style == GAME_TACKLE_CHARGE;
    if (player_busy(carrier)) {                             /* the ball is on its way: too late */
        if (charge && !is_kick_action(carrier->action) && carrier->jump_time <= 0.0f && d > 0.05f && d <= SHOULDER_MISSES) {     /* but he still feels it, unless he is kicking */
            go_shoulder_to_shoulder(who, tackler, carrier, game->ball_player, SHOULDER_HOLDS);
            shove(carrier, dx / d, dz / d, 1.0f);
        }
        return;
    }
    if (d > (charge ? SHOULDER_MISSES : TACKLE_REACH)) return;
    nx = d > 0.01f ? dx / d : who->facing_x;
    nz = d > 0.01f ? dz / d : who->facing_z;
    call = game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                            who->x, who->z, who->facing_x, who->facing_z);
    /* A person is judged on where he was when he pressed; only a man who has gone clean past him is away. */
    if (due == 1 && call == GAME_TACKLE_SHOULDER && human_controls(game, def, tackler)) call = GAME_TACKLE_OK;
    if (call != GAME_TACKLE_OK) {
        if (due != 2) return;                               /* beaten: he pulls out of it */
        separate_contact_pair(carrier, who, 0.90f, 0.50f);
        commit_foul(game, def, tackler, game->ball_player, GAME_FOUL_TECHNICAL, carrier->x, carrier->z,
                    call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND : GAME_EVENT_TACKLE_SHOULDER);
        return;
    }
    heavy = carrier->action == GAME_ACT_SOLO || carrier->action == GAME_ACT_BOUNCE;
    roll = frand01(game);
    miss_at = heavy ? 0.62f : 0.74f;    /* a solo or bounce leaves less of it to ride */
    if (carrier->shielding) miss_at *= 0.45f;
    foul_at = (human_controls(game, def, tackler) ? TACKLE_FOUL_SHARE : TACKLE_FOUL_COMPUTER) / skill;                    /* better sides time it: fewer frees, more ball */
    won_at = heavy ? 1.0f : human_controls(game, def, tackler) ? TACKLE_WON_HUMAN : fminf(TACKLE_WON_SHARE * skill, 0.85f);
    if (!human_controls(game, def, tackler) && game->team_possession_time[att] < TACKLE_SETTLE &&
        player_speed_now(carrier) < TACKLE_SETTLE_PACE) won_at *= TACKLE_SETTLE_WON;
    if (roll < foul_at || (!human_controls(game, def, tackler) && roll > 1.0f - (working_arc(game, 1 - def) ? TACKLE_FOUL_ARC : TACKLE_FOUL_LATE) / skill)) {
        int foul = pick_cynical_foul(game);
        if (foul != GAME_FOUL_TECHNICAL) begin_action(who, GAME_ACT_TRIP);
        separate_contact_pair(carrier, who, 0.90f, 0.50f);
        commit_foul(game, def, tackler, game->ball_player, foul, carrier->x, carrier->z, GAME_EVENT_FOUL_TACKLE);
        return;
    }
    if (!charge) separate_contact_pair(carrier, who, 0.92f, 0.55f);
    if (roll > foul_at + (miss_at - foul_at) * won_at) {
        /* He rides it and keeps the ball: whoever a shoulder knocks off his stride, or brushed by a hand. */
        if (charge) {
            float give = frand01(game);
            end_shoulder(who, tackler, carrier, game->ball_player, give < 0.36f ? SHOULDER_MAN_GIVES : give < 0.52f ? SHOULDER_WHO_GIVES :
                         give < 0.72f ? SHOULDER_BOTH_GIVE : SHOULDER_NEITHER);
            return;
        }
        shove(carrier, nx, nz, 0.7f);
        shove(who, -nx, -nz, 0.5f);
        if (roll <= miss_at) carrier->stumble_time = 0.30f;
        if (!human_controls(game, att, game->ball_player) && frand01(game) < HELD_SHARE)
            carrier->held_time = HELD_TIME;
        return;
    }
    if (charge) {
        float spill = 3.2f;
        SportsContestResult contest;
        if (gaelic_contest_impulse(game, carrier, who, SPORTS_CONTEST_SHOULDER, &contest))
            spill *= clampf(contest.normal_impulse / 250.0f, 0.7f, 1.3f);
        end_shoulder(who, tackler, carrier, game->ball_player, frand01(game) < 0.3f ? SHOULDER_BOTH_GIVE : SHOULDER_MAN_GIVES);
        knock_ball_loose(game, def, carrier->facing_x * 0.8f + nx * 0.6f, carrier->facing_z * 0.8f + nz * 0.6f,
                         spill, 2.0f);
        set_event(game, GAME_EVENT_SHOULDER_BARGE);
        return;
    }
    shove(carrier, nx, nz, 0.9f);
    carrier->stumble_time = 0.35f;
    if (frand01(game) < 0.5f) {                             /* knocked out of his hands, there to be won */
        /* Mostly back behind the man who had it, so that he has to turn; now and then on ahead of him. */
        float on = frand01(game) < TACKLE_KNOCK_BACK ? -0.8f : 0.8f;
        knock_ball_loose(game, def, carrier->facing_x * on - nx * 0.5f, carrier->facing_z * on - nz * 0.5f, 3.4f, 1.4f);
        set_event(game, GAME_EVENT_TACKLE);
        return;
    }
    game->ball_team = def;
    game->ball_player = tackler;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->last_was_bounce = 0;
    game->last_touch_team = def;
    game->cpu_possession_time = 0.0f;
    game->team_possession_time[def] = 0.0f;
    game->ball.velocity_x = game->ball.velocity_z = game->ball.velocity_y = 0.0f;
    game->ball.curve = 0.0f;
    set_event(game, GAME_EVENT_TACKLE);
}

/* Run in with the swing, meet the man, and run on out of it. */
static void run_tackle(GameState *game, int def, GamePlayer *who, int by_hand, float delta_time)
{
    float vx = who->vel_x, vz = who->vel_z, wx = vx, wz = vz, dv, most = TACKLE_RUN_ACCEL * delta_time;
    if (who->tackle_due && game->ball_team == 1 - def && game->ball_player >= 0) {
        const GamePlayer *c = &game->players[1 - def][game->ball_player];
        float left = fmaxf(TACKLE_LANDS - who->action_time, 0.05f), bx = who->x - c->x, bz = who->z - c->z;
        float bl = fmaxf(sqrtf(bx * bx + bz * bz), 0.05f), sp;
        float gx = c->x + bx / bl * TACKLE_BODY_GAP, gz = c->z + bz / bl * TACKLE_BODY_GAP;
        if (who->tackle_style == GAME_TACKLE_CHARGE) {      /* level with him, and across into his shoulder */
            float side = bz * c->facing_x - bx * c->facing_z >= 0.0f ? SHOULDER_GAP : -SHOULDER_GAP;
            left = fmaxf(SHOULDER_CLOSES - who->action_time, 0.08f);
            gx = c->x + c->facing_x * 0.06f - c->facing_z * side;
            gz = c->z + c->facing_z * 0.06f + c->facing_x * side;
        } else if (by_hand && who->tackle_due == 1 && (bx * c->facing_x + bz * c->facing_z) / bl < 0.5f) {
            /* Going by him: a person's tackle goes across to the near shoulder, not to where the man was. */
            float side = bz * c->facing_x - bx * c->facing_z >= 0.0f ? 0.70f : -0.70f;
            gx = c->x + c->facing_x * 0.35f - c->facing_z * side;
            gz = c->z + c->facing_z * 0.35f + c->facing_x * side;
        }
        wx = c->vel_x + (gx - who->x) / left;
        wz = c->vel_z + (gz - who->z) / left;
        sp = sqrtf(wx * wx + wz * wz);
        if (sp > AI_SPEED) { wx *= AI_SPEED / sp; wz *= AI_SPEED / sp; }
        if (who->tackle_style == GAME_TACKLE_CHARGE) {
            who->facing_x = c->facing_x;
            who->facing_z = c->facing_z;
        } else {
            who->facing_x = -bx / bl;
            who->facing_z = -bz / bl;
        }
    } else if (game->ball_team == 1 - def && game->ball_player >= 0 &&
               game->players[1 - def][game->ball_player].held_time > 0.0f) {       /* stay on him */
        const GamePlayer *c = &game->players[1 - def][game->ball_player];
        float bx = who->x - c->x, bz = who->z - c->z, bl = fmaxf(sqrtf(bx * bx + bz * bz), 0.05f), sp;
        wx = c->vel_x + (c->x + bx / bl * TACKLE_BODY_GAP - who->x) * 5.0f;
        wz = c->vel_z + (c->z + bz / bl * TACKLE_BODY_GAP - who->z) * 5.0f;
        sp = sqrtf(wx * wx + wz * wz);
        if (sp > 5.0f) { wx *= 5.0f / sp; wz *= 5.0f / sp; }
        who->facing_x = -bx / bl;
        who->facing_z = -bz / bl;
        most = 14.0f * delta_time;
    } else {
        float sp = sqrtf(vx * vx + vz * vz), to = fminf(sp, who->tackle_style == GAME_TACKLE_CHARGE ? 5.6f : 3.4f);     /* a shoulder does not stop him */
        if (sp > 0.05f) { wx = vx / sp * to; wz = vz / sp * to; }
        most = 6.0f * delta_time;
        if (who->tackle_style == GAME_TACKLE_CHARGE && sp > 0.05f) {       /* they have met: he runs on the way they were going, not on through him */
            wx = who->facing_x * to;
            wz = who->facing_z * to;
            most = TACKLE_RUN_ACCEL * delta_time;
        }
    }
    dv = sqrtf((wx - vx) * (wx - vx) + (wz - vz) * (wz - vz));
    if (dv > most) { wx = vx + (wx - vx) * most / dv; wz = vz + (wz - vz) * most / dv; }
    who->x = clampf(who->x + wx * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    who->z = clampf(who->z + wz * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    who->movement = clampf(sqrtf(wx * wx + wz * wz) / AI_SPEED, 0.0f, 1.0f);
}

/* A man running at him arrives before the swing is through. */
static int tackle_met(const GameState *game, int def, const GamePlayer *who)
{
    const GamePlayer *c;
    if (who->action_time < TACKLE_SOONEST || game->ball_team != 1 - def || game->ball_player < 0) return 0;
    c = &game->players[1 - def][game->ball_player];
    if (who->tackle_style == GAME_TACKLE_CHARGE) return distance_squared(who->x, who->z, c->x, c->z) <= SHOULDER_MEETS * SHOULDER_MEETS;
    return distance_squared(who->x, who->z, c->x, c->z) <= TACKLE_MEET * TACKLE_MEET;
}

/* Picking it up, landing with it, or coming out of the tackle that won it. */
static int still_gathering(const GameState *game, int att)
{
    const GamePlayer *c;
    if (game->ball_team != att || game->ball_player < 0) return 0;
    c = &game->players[att][game->ball_player];
    return (c->action == GAME_ACT_PICKUP || c->action == GAME_ACT_CATCH || c->action == GAME_ACT_TACKLE) && player_busy(c);
}

static void update_tackles(GameState *game, float delta_time)
{
    int team, i;
    if (!game->tactical_ai || game->shootout_active) return;
    for (team = 0; team < 2; team++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[team][i];
            if (p->off || game->restart_pending || p->action != GAME_ACT_TACKLE) p->tackle_due = 0;
            if (game->restart_pending || game->ball_team != team || game->ball_player != i) p->held_time = 0.0f;
            if (p->off || game->restart_pending) continue;
            if (p->action != GAME_ACT_TACKLE) continue;
            if (human_controls(game, team, i) && !p->tackle_due) continue;      /* landed: the stick has him back */
            run_tackle(game, team, p, human_controls(game, team, i), delta_time);
            /* A person who gets there as his man gathers the ball waits on him, rather than wasting the press. */
            if (human_controls(game, team, i) && p->action_time < TACKLE_WAITS && still_gathering(game, 1 - team)) continue;
            if (p->tackle_due && (p->action_time >= (p->tackle_style == GAME_TACKLE_CHARGE ? SHOULDER_CLOSES : TACKLE_LANDS) || tackle_met(game, team, p))) {
                land_tackle(game, team, i);
                if (p->shoulder_with && !p->shoulder_end && p->shoulder_time > SHOULDER_HOLDS + 0.01f) {        /* never got to him, or the ball was gone */
                    GamePlayer *q = &game->players[1 - team][p->shoulder_with - 1];
                    p->shoulder_time = q->shoulder_time = -SHOULDER_REST;
                    p->shoulder_with = q->shoulder_with = 0;
                }
            }
        }
}

/* ---- Two men running for the same ball --------------------------------------------------------
 * Side by side, one of them goes in with the shoulder. The man who takes it is knocked off his line and loses a stride; the
 * ball is still there for either of them. Nobody is ever whistled for it: it only starts when it is fair. */
#define RACE_NEAR 14.0f             /* metres from the ball: further off they are only running */
#define RACE_LAST 1.1f              /* and this close he is reaching for it */
#define RACE_BESIDE 1.45f
#define RACE_PACE 3.2f
#define RACE_KEEN 4.0f              /* chances a second that a computer player goes in */

static int races_for_it(const GameState *game, int team, int index)
{
    const GamePlayer *p = &game->players[team][index];
    float bx = game->ball.x - p->x, bz = game->ball.z - p->z, d = am_hypotf(bx, bz), sp = player_speed_now(p);
    return may_be_shouldered(game, team, index) && p->action == GAME_ACT_NONE && p->shoulder_time == 0.0f && p->stumble_time <= 0.0f &&
           d < RACE_NEAR && d > RACE_LAST && sp > RACE_PACE && p->vel_x * bx + p->vel_z * bz > 0.8f * sp * d;
}

static int shoulder_for_the_ball(GameState *game, int team, int index)
{
    GamePlayer *who = &game->players[team][index], *best = NULL;
    float near = RACE_BESIDE;
    int j;
    if (!game->tactical_ai || !game->shoulder_barge || game->ball_team >= 0 || game->restart_pending || game->throw_in_active ||
        game->scramble_time > 0.0f || game->ball.height > 1.6f || !races_for_it(game, team, index)) return 0;
    for (j = 0; j < GAME_TEAM_SIZE; j++) {
        GamePlayer *q = &game->players[1 - team][j];
        float dx = q->x - who->x, dz = q->z - who->z, d = am_hypotf(dx, dz), sp = player_speed_now(who);
        if (d >= near || d < 0.05f || !races_for_it(game, 1 - team, j)) continue;
        if (fabsf(dx * who->vel_x + dz * who->vel_z) > 0.55f * d * sp) continue;                                     /* side on */
        if (who->vel_x * q->vel_x + who->vel_z * q->vel_z < 0.8f * sp * player_speed_now(q)) continue;     /* and the same way */
        near = d;
        best = q;
    }
    if (!best) return 0;
    go_shoulder_to_shoulder(who, index, best, (int)(best - game->players[1 - team]), SHOULDER_WHOLE);
    who->shoulder_due = 1;
    return 1;
}

/* ---- Hit as he picks it up (owner's clip, 2 Jan 2027) --------------------------------------------------------------
 * He is bent double over it. A man of the other side arrives running, upright and side on, and goes into him: the man who was
 * bent over is put off it. It is no shoulder to shoulder when one of them is bent down, so it is a free nearly every time
 * (the owner, 2 Jan 2027); now and then the referee has not seen it, and the ball comes loose the way he was going. */
#define HIT_REACH 1.30f
#define HIT_PACE 3.6f
#define HIT_BENT 0.42f          /* s into picking it up after which he is upright again */
#define HIT_KEEN 1.2f           /* chances a second that a computer player does not pull up */
#define HIT_SEEN 0.90f          /* of them the referee gives */
#define HIT_LEAVES 0.95f        /* s before he has his feet back */
static int can_hit_him_bent(const GameState *game, int team, int index, float reach)
{
    const GamePlayer *who = &game->players[team][index], *p;
    float dx, dz, d, sp = player_speed_now(who);
    if (!game->tactical_ai || !game->shoulder_barge || game->pickup_team != 1 - team || game->pickup_player < 1 || game->restart_pending || index == 0) return 0;
    p = &game->players[1 - team][game->pickup_player];
    if (p->action != GAME_ACT_PICKUP || p->action_time > HIT_BENT || who->off || who->action != GAME_ACT_NONE || who->stumble_time > 0.0f || who->jump_time > 0.0f || sp < HIT_PACE) return 0;
    dx = p->x - who->x; dz = p->z - who->z;
    d = fmaxf(am_hypotf(dx, dz), 0.05f);
    return d < reach && who->vel_x * dx + who->vel_z * dz > 0.25f * sp * d && fabsf(dx * p->facing_x + dz * p->facing_z) < 0.72f * d;
}
static void hit_him_bent(GameState *game, int team, int index)
{
    GamePlayer *who = &game->players[team][index], *p = &game->players[1 - team][game->pickup_player];
    float dx = p->x - who->x, dz = p->z - who->z, d = fmaxf(am_hypotf(dx, dz), 0.05f);
    int man = game->pickup_player;
    go_shoulder_to_shoulder(who, index, p, man, 0.30f);
    shove(p, dx / d, dz / d, 2.0f);
    p->action = GAME_ACT_NONE;
    p->action_time = 0.0f;
    p->stumble_time = p->bowled_time = HIT_LEAVES;
    p->tackle_cooldown = fmaxf(p->tackle_cooldown, HIT_LEAVES);
    game->pickup_team = game->pickup_player = -1;
    game->pickup_time = 0.0f;
    game->pickup_running = 0;
    game->ball_team = game->ball_player = -1;
    game->ball.height = GAME_BALL_REST;
    game->ball.velocity_x = who->vel_x * 0.80f;      /* on in front of him, where he can have it */
    game->ball.velocity_z = who->vel_z * 0.80f;
    game->ball.velocity_y = 0.8f;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.12f;
    game->last_touch_team = game->event_team = team;
    set_event(game, GAME_EVENT_SHOULDER_BARGE);
    if (frand01(game) < HIT_SEEN) {
        commit_foul(game, team, index, man, GAME_FOUL_TECHNICAL, p->x, p->z, GAME_EVENT_FOUL_TACKLE);
        p->action = GAME_ACT_NONE;      /* knocked forward over the ball, and up to take it: not laid out */
        p->action_time = 0.0f;
    }
}

static void update_shoulders(GameState *game, float delta_time)
{
    int team, i;
    if (!game->tactical_ai || game->shootout_active) return;
    for (i = 1; i < GAME_TEAM_SIZE && game->pickup_team >= 0; i++)
        if (!human_controls(game, 1 - game->pickup_team, i) && can_hit_him_bent(game, 1 - game->pickup_team, i, HIT_REACH) && frand01(game) < HIT_KEEN * delta_time) {
            hit_him_bent(game, 1 - game->pickup_team, i);
            break;
        }
    for (team = 0; team < 2; team++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[team][i], *q;
            float dx, dz, d, across;
            if (p->shoulder_time < 0.0f) p->shoulder_time = fminf(p->shoulder_time + delta_time, 0.0f);
            if (p->shoulder_time > 0.0f) {
                p->shoulder_time -= delta_time;
                if (p->shoulder_time <= 0.0f || p->off || game->restart_pending) {
                    p->shoulder_time = -SHOULDER_REST;
                    p->shoulder_with = p->shoulder_due = p->shoulder_end = 0;
                }
            }
            if (p->shoulder_end && p->shoulder_with) push_shoulders(p, &game->players[1 - team][p->shoulder_with - 1], delta_time);
            if (p->shoulder_with && p->shoulder_time > 0.0f &&
                (p->stumble_time > 0.0f || game->players[1 - team][p->shoulder_with - 1].stumble_time > 0.0f)) {
                float in;       /* somebody has been knocked off: neither runs straight back in at the other */
                q = &game->players[1 - team][p->shoulder_with - 1];
                dx = q->x - p->x;
                dz = q->z - p->z;
                d = fmaxf(am_hypotf(dx, dz), 0.05f);
                in = ((p->x - p->last_x) * dx + (p->z - p->last_z) * dz) / d - ((q->x - q->last_x) * dx + (q->z - q->last_z) * dz) / d;
                if (in > 0.0f) { p->x -= 0.5f * in * dx / d; p->z -= 0.5f * in * dz / d; }
            }
            if (!p->shoulder_due) continue;
            q = &game->players[1 - team][p->shoulder_with - 1];
            dx = q->x - p->x;
            dz = q->z - p->z;
            d = fmaxf(am_hypotf(dx, dz), 0.05f);
            if (d > RACE_BESIDE + 0.3f || game->ball_team >= 0 || player_busy(p) || player_busy(q) || q->jump_time > 0.0f ||
                (d > SHOULDER_MEETS && p->shoulder_time < SHOULDER_HOLDS)) {      /* he did not get there, or it is over */
                p->shoulder_due = 0;
                p->shoulder_time = q->shoulder_time = -SHOULDER_REST;
                p->shoulder_with = q->shoulder_with = 0;
                continue;
            }
            if (d > SHOULDER_MEETS) {      /* across to him, on top of the running he is doing */
                across = fminf((d - SHOULDER_GAP) / fmaxf(p->shoulder_time - SHOULDER_HOLDS, 0.06f), 2.8f) * delta_time;
                p->x += dx / d * across;
                p->z += dz / d * across;
                p->last_x += dx / d * across;       /* a lean, not a new line to run */
                p->last_z += dz / d * across;
                continue;
            }
            p->shoulder_due = 0;
            {
                float good = 0.55f + 0.3f * (p->stamina - q->stamina), give = frand01(game);      /* he picked his moment */
                end_shoulder(p, i, q, p->shoulder_with - 1, give < 0.22f ? SHOULDER_NEITHER : give < 0.42f ? SHOULDER_BOTH_GIVE :
                             give < 0.42f + 0.58f * (good + 0.10f) ? SHOULDER_MAN_GIVES : SHOULDER_WHO_GIVES);
            }
        }
    if (game->ball_team >= 0 || game->restart_pending) return;
    for (team = 0; team < 2; team++)
        for (i = 1; i < GAME_TEAM_SIZE; i++)
            if (!human_controls(game, team, i) && races_for_it(game, team, i) && frand01(game) < RACE_KEEN * delta_time)
                shoulder_for_the_ball(game, team, i);
}

/* Also after the inertia pass: a man running past a dead ball is not carried inside the 13 m by his own momentum. He was
 * outside it, so he slides along it. */
static void hold_the_ring(GameState *game)
{
    int team, i, taker = game_restart_team(game);
    if (!staged_restart(game) || !game->restart_pending || !game->restart_clear || taker < 0 || game->restart_type == GAME_RESTART_PENALTY) return;
    for (team = 0; team < 2; team++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[team][i];
            float x = p->x - game->ball.x, z = p->z - game->ball.z, d = am_hypotf(x, z), was = am_hypotf(p->last_x - game->ball.x, p->last_z - game->ball.z);
            if (p->off || (team == taker && (i == game->ball_player || i == game->restart_walk_player)) || was < GAME_KICKOUT_ARC_RADIUS || d >= GAME_KICKOUT_ARC_RADIUS || d < 1.0f) continue;
            p->x = clampf(game->ball.x + x / d * GAME_KICKOUT_ARC_RADIUS, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            p->z = clampf(game->ball.z + z / d * GAME_KICKOUT_ARC_RADIUS, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        }
}

/* After the inertia pass, which would otherwise smooth a knock away. */
static void apply_shoves(GameState *game, float delta_time)
{
    int team, i;
    for (team = 0; team < 2; team++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[team][i];
            float sp = sqrtf(p->shove_x * p->shove_x + p->shove_z * p->shove_z), to;
            if (sp <= 0.0f) continue;
            if (p->off || game->restart_pending) { p->shove_x = p->shove_z = 0.0f; continue; }
            p->x = clampf(p->x + p->shove_x * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            p->z = clampf(p->z + p->shove_z * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            p->last_x += p->shove_x * delta_time;       /* carried, not running: no part of his own speed */
            p->last_z += p->shove_z * delta_time;
            to = fmaxf(sp - SHOVE_DECAY * delta_time, 0.0f);
            p->shove_x *= to / sp;
            p->shove_z *= to / sp;
        }
}

/* Where a man stands to put a free-taker off: on the line from the ball to the posts, as near as the rules let him. */
#define IN_THE_LINE (GAME_KICKOUT_ARC_RADIUS + 0.4f)
static int spot_in_the_line(const GameState *game, float *x, float *z)
{
    float gx, gz, l;
    if (!game->tactical_ai || game->shootout_active || !game_free_at_posts(game) || game->mark_play_on) return 0;
    gx = goal_x_of(game->ball_team) - game->ball.x;
    gz = GAME_PITCH_WIDTH * 0.5f - game->ball.z;
    l = am_hypotf(gx, gz);
    if (l < IN_THE_LINE + 4.0f) return 0;       /* he would be in on top of his goalkeeper */
    *x = game->ball.x + gx / l * IN_THE_LINE;
    *z = game->ball.z + gz / l * IN_THE_LINE;
    return 1;
}
static int nearest_to_the_line(const GameState *game, float x, float z, float within)
{
    int i, who = -1, team = 1 - game->ball_team;
    float best = within * within;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game->players[team][i];
        float d = distance_squared(p->x, p->z, x, z);
        if (p->off || d >= best || human_controls(game, team, i) || i == game_stands_in(game)) continue;
        best = d;
        who = i;
    }
    return who;
}
int game_in_the_line(const GameState *game)
{
    float x, z;
    return spot_in_the_line(game, &x, &z) ? nearest_to_the_line(game, x, z, 1.2f) : -1;
}
static void stand_in_the_line(GameState *game, float delta_time)
{
    float x, z, fx, fz, l;
    int who, team = 1 - game->ball_team;
    GamePlayer *p;
    if (!spot_in_the_line(game, &x, &z)) return;
    who = nearest_to_the_line(game, x, z, 26.0f);
    if (who < 0 || ai_handled[team][who] || player_busy(&game->players[team][who])) return;
    p = &game->players[team][who];
    ai_move_to(game, p, team, who, x, z, delta_time);
    if (distance_squared(p->x, p->z, x, z) < 1.0f) {        /* facing the man with the ball */
        fx = game->ball.x - p->x; fz = game->ball.z - p->z;
        l = fmaxf(am_hypotf(fx, fz), 0.1f);
        p->facing_x = fx / l;
        p->facing_z = fz / l;
    }
    set_ai_intent(game, p, GAME_AI_HOLD_RESTART, "stand in the line of the free");
    ai_handled[team][who] = 1;
}

/* A long ball dropping: besides the man who goes for it, the next nearest on each side goes up with him and
 * two more wait a few metres off for the break. They spread out again as soon as somebody has it. */
static void gather_under_high_ball(GameState *game, const int *chasers, float delta_time)
{
    static const float off[3] = { 0.8f, 2.8f, 3.6f };
    float x, z;
    int team, k, player;
    if (!game->tactical_ai || game->ball_team >= 0 || !game->ball.in_flight || game->restart_pending ||
        (!game->from_kickout && game->ball.height < 5.0f) || !overhead_spot(game, &x, &z) ||
        x < 6.0f || x > GAME_PITCH_LENGTH - 6.0f || z < 2.0f || z > GAME_PITCH_WIDTH - 2.0f) return;
    for (team = 0; team < 2; team++)
        for (k = 0; k < 3; k++) {
            float best = 24.0f * 24.0f, dx, dz, d;
            int who = -1;
            for (player = 1; player < GAME_TEAM_SIZE; player++) {
                const GamePlayer *p = &game->players[team][player];
                if (!ai_free(game, team, player, chasers)) continue;
                if (team == game->last_release_team && player == game->last_release_player) continue;
                d = distance_squared(p->x, p->z, x, z);
                if (d < best) { best = d; who = player; }
            }
            if (who < 0) break;
            dx = game->players[team][who].x - x;
            dz = game->players[team][who].z - z;
            d = fmaxf(sqrtf(dx * dx + dz * dz), 0.1f);
            ai_move_to(game, &game->players[team][who], team, who, x + dx / d * off[k], z + dz / d * off[k], delta_time);
            set_ai_intent(game, &game->players[team][who], GAME_AI_CONTEST_LOOSE,
                          k ? "wait for the break" : "contest the high ball");
            ai_handled[team][who] = 1;
        }
}

static int update_cpu_players_impl(GameState *game, float delta_time)
{
    int team;
    int player;
    int chasers[2] = { -1, -1 };
    if (game->shootout_active) return 2;
    if (game->restart_type == GAME_RESTART_THROW_IN && game->ball_team < 0) {
        /* 1v1 or 2v2 throw-in: contesting midfielders jump; everyone else holds */
        int count = game->two_v_two_throw_in ? 2 : 1;
        int k;
        /* The throw-in branch intentionally holds everyone except the
         * contesting midfielders. Record that authoritative ownership too. */
        for (team = 0; team < 2; ++team) {
            int player;
            for (player = 0; player < GAME_TEAM_SIZE; ++player) {
                GamePlayer *m = &game->players[team][player];
                if (m->off) continue;
                if (player == game->throw_in_men[team][0] || (count > 1 && player == game->throw_in_men[team][1])) {
                    tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                                            game->ball.x, game->ball.z, -1, -1);
                    tactical_observe_decision(&m->tactical_observation, game->tactical_tick,
                                              "contest_loose", "contest throw-in",
                                              TACTICAL_OWNER_CHASER);
                } else {
                    tactical_observe_hold_owner(&m->tactical_observation, game->tactical_tick,
                                                "throw_in_hold", "hold throw-in shape",
                                                TACTICAL_OWNER_RESTART);
                }
            }
        }
        for (team = 0; team < 2; team++)
            for (int c = 0; c < 2; c++) {          /* whichever men are in the middle, not a shirt number */
                GamePlayer *m = &game->players[team][k = game->throw_in_men[team][c]];
                float dx, dz, meets, gap, step, ox, oz;
                if (m->off || !leaps_to_meet(game, team, k) ||
                    distance_squared(m->x, m->z, game->ball.x, game->ball.z) > 5.0f * 5.0f) continue;
                if (m->jump_time > 0.0f) m->jump_time = fmaxf(0.0f, m->jump_time - delta_time);
                /* in under the ball, then up for it as it drops */
                meets = leap_meets(game, m);
                if (meets >= 0.0f && meets <= LEAP_LEAD && m->jump_time <= 0.0f) { m->jump_time = LEAP_LASTS; continue; }
                if (m->jump_time > 0.0f || !overhead_spot(game, &ox, &oz)) continue;
                dx = ox + clampf(m->x - ox, -0.50f, 0.50f) - m->x;
                dz = oz + clampf(m->z - oz, -0.50f, 0.50f) - m->z;
                gap = sqrtf(dx * dx + dz * dz);
                step = fminf(THROW_IN_STEP * delta_time, gap);
                m->movement = gap > 0.02f ? clampf(THROW_IN_STEP / PLAYER_SPEED, 0.0f, 1.0f) : 0.0f;
                if (gap <= 0.02f) continue;
                m->x += dx / gap * step;
                m->z += dz / gap * step;
            }
        for (k = 0; k < count; k++) {
            /* One roll per shirt, shared by both sides, so the break mirrors. */
            float roll = frand01(game);
            for (team = 0; team < 2; team++) {
                int man = game->throw_in_men[team][k];
                GamePlayer *m = &game->players[team][man];
                if (leaps_to_meet(game, team, man)) continue;
                if (m->jump_time > 0.0f) m->jump_time -= delta_time;
                if (game->ball.velocity_y < 0.0f && game->ball.height < 3.6f &&
                    m->jump_time <= 0.0f && roll < 0.25f)
                    m->jump_time = 0.7f;
            }
        }
        return 3;
    }
    float target_x = game->ball.x;
    float target_z = game->ball.z;
    if (game->ball_team < 0 && game->ball.in_flight) {
        ball_landing_position(game, &target_x, &target_z);
        /* a kick-out is fought for in the air, not where it bounces */
        if (game->tactical_ai && game->from_kickout) overhead_spot(game, &target_x, &target_z);
    }

    for (team = 0; team < 2; team++) {
        int closest = -1, meeting = 0, flank;
        float closest_distance = 1000000.0f, soonest = 1000000.0f;
        float chase_x = target_x;
        float chase_z = target_z;
        float meet_x = target_x, meet_z = target_z;
        int in_the_air = game->tactical_ai && game->ball_team < 0 && game->ball.in_flight &&
                         !game->from_kickout && game->restart_type != GAME_RESTART_THROW_IN;

        if (game->ball_team >= 0 && game->ball_player >= 0 &&
            game->ball_team != team) {
            const GamePlayer *carrier =
                &game->players[game->ball_team][game->ball_player];
            chase_x = carrier->x;
            chase_z = carrier->z;
            if (game->tactical_ai && !game->restart_pending) {
                /* cut a runner off: the man in front of him steps out, not the one left behind */
                chase_x = clampf(chase_x + carrier->vel_x * CUT_OFF_TIME, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                chase_z = clampf(chase_z + carrier->vel_z * CUT_OFF_TIME, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            }
        }

        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            if (member->jump_time > 0.0f) {
                member->jump_time -= delta_time;
                if (member->jump_time < 0.0f) member->jump_time = 0.0f;
            }
            if (team == 0 && game->human_team[0] && player == game->selected_player) continue;
            if (game->human_team[team] && player == game->team_selected[team]) continue;
            member->ai_intent = GAME_AI_NONE;
            member->ai_reason = NULL;
            member->movement *= 0.2f;
            if (player_busy(member)) {
                if (runs_through(member->action) && !game->restart_pending)
                    member->movement = clampf(player_speed_now(member) / PLAYER_SPEED, 0.0f, 1.0f);
                int is_carrier = game->ball_team == team && game->ball_player == player;
                /* A release earlier in this tick is already the authoritative
                 * decision; do not replace it with a second generic hold. */
                if (member->tactical_observation.decision_count == 0)
                    tactical_observe_hold_owner(&member->tactical_observation, game->tactical_tick,
                                                is_carrier ? "carrier_action_hold" : "action_hold",
                                                is_carrier ? "carrier action in progress" :
                                                             "authoritative action in progress",
                                                is_carrier ? TACTICAL_OWNER_CARRIER : TACTICAL_OWNER_OTHER_AI);
                continue;
            }
            /* Restart shape/planner functions below record the actual movement
             * decision. This candidate-selection skip is not another decision. */
            if (game->restart_pending) continue;
            if (game->pickup_team == team &&
                game->pickup_player == player) {
                tactical_observe_hold_owner(&member->tactical_observation, game->tactical_tick,
                                            "pickup_hold", "authoritative pickup in progress",
                                            TACTICAL_OWNER_OTHER_AI);
                continue;
            }
            if (member->jump_time <= 0.0f && game->ball_team < 0 && game->ball.in_flight &&
                player != 0 && !game->tactical_ai &&
                game->ball.height >= 1.2f && game->ball.height <= 4.8f &&
                !(game->kickout_in_progress && team == game->kickout_team &&
                  game_distance_to_goal(1 - team, game->ball.x, game->ball.z) < GAME_SCORING_ARC) &&
                distance_squared(member->x, member->z, game->ball.x,
                                 game->ball.z) <= 4.0f * 4.0f) {
                member->jump_time = 0.7f;   /* start the leap once; do not freeze it at the takeoff */
            }
            if (game->tactical_ai && member->jump_time <= 0.0f && game->ball_team < 0 && game->ball.in_flight &&
                player != 0 && member->stumble_time <= 0.0f && game->pickup_delay <= LEAP_LEAD &&
                !(team == game->last_release_team && player == game->last_release_player) &&
                !(game->kickout_in_progress && team == game->kickout_team &&
                  game_distance_to_goal(1 - team, game->ball.x, game->ball.z) < GAME_SCORING_ARC)) {
                float meets = leap_meets(game, member);
                if (meets >= 0.0f && meets <= LEAP_LEAD) {
                    member->jump_time = LEAP_LASTS;
                    if (!human_controls(game, team, player))
                        goes_up_for(game, team, player, game->ball.x + game->ball.velocity_x * meets, game->ball.z + game->ball.velocity_z * meets);
                }
            }
            if (game->ball_team != team && !(game->ball_team < 0 && may_not_play_again(game, team, player))) {
                float distance;
                if (player == 0) {
                    int sweep = game->keeper_sweeper && game->ball_team < 0 &&
                                fabsf(chase_x - goal_x_of(1 - team)) <= 22.0f;
                    if (!sweep && !game_in_small_rectangle(team, chase_x, chase_z))
                        continue;   /* goalkeeper holds the goal unless sweeping 20m or ball in small rect */
                }
                if (game->enforce_three_v_three &&
                    !game_can_cross_half(game, team, player, chase_x))
                    continue;
                if (game->kickout_in_progress && team == game->kickout_team &&
                    game_distance_to_goal(1 - team, chase_x, chase_z) < GAME_SCORING_ARC)
                    continue;
                distance = distance_squared(member->x, member->z, chase_x, chase_z);
                if (in_the_air && player != 0 &&
                    !(team == game->last_release_team && player == game->last_release_player)) {
                    float mx, mz, when;
                    if (meet_flight(game, member, AI_SPEED * stamina_scale(member), &mx, &mz, &when) &&
                        when < soonest &&
                        (!game->enforce_three_v_three || game_can_cross_half(game, team, player, mx))) {
                        soonest = when;
                        meeting = player + 1;
                        meet_x = mx;
                        meet_z = mz;
                    }
                }
#ifdef GA_AI_CHASER_PROBE
                ga_ai_chaser_observe(game, team, player, chase_x, chase_z,
                                     distance, closest, closest_distance);
#endif
                if (distance < closest_distance) {
                    closest_distance = distance;
                    closest = player;
                }
            }
        }

        if (in_the_air && game->cross_to && team == game->last_release_team && !game->kick_touched) {     /* it was put up for him */
            const GamePlayer *m = &game->players[team][game->cross_to - 1];
            float mx, mz, when;
            if (!m->off && !player_busy(m) && !human_controls(game, team, game->cross_to - 1) && comes_down(game, CROSS_UP, &mx, &mz, &when)) {
                meeting = game->cross_to;
                meet_x = mx;
                meet_z = mz;
                soonest = when;
            }
        }
        if (meeting) {      /* somebody can take it on the full: he goes, not the man under the bounce */
            closest = meeting - 1;
            chase_x = meet_x;
            chase_z = meet_z;
            closest_distance = distance_squared(game->players[team][closest].x,
                                                game->players[team][closest].z, meet_x, meet_z);
            soonest = fmaxf(soonest, 0.05f);
        }
        if (closest >= 0) {
            chasers[team] = closest;
            set_ai_intent(game, &game->players[team][closest],
                          game->ball_team >= 0 ? GAME_AI_PRESS_CARRIER : GAME_AI_CONTEST_LOOSE,
                          game->ball_team >= 0 ? "press ball carrier" : "contest loose ball");
        }
        if (closest >= 0 && game->tactical_ai && game->ball_team == 1 - team && game->ball_player >= 0) {
            const GamePlayer *carrier = &game->players[game->ball_team][game->ball_player];
            float to_carrier = distance_squared(game->players[team][closest].x,
                                                game->players[team][closest].z, carrier->x, carrier->z);
            if (to_carrier < 2.6f * 2.6f) {     /* arrived: close on the man himself */
                chase_x = carrier->x;
                chase_z = carrier->z;
                closest_distance = to_carrier;
            } else if (to_carrier < SHADOW_FROM * SHADOW_FROM) {    /* near: shift across with him as he swerves */
                float lead = fminf(CUT_OFF_TIME, sqrtf(to_carrier) / 12.0f);
                chase_x = clampf(carrier->x + carrier->vel_x * lead, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                chase_z = clampf(carrier->z + carrier->vel_z * lead, 1.0f, GAME_PITCH_WIDTH - 1.0f);
                closest_distance = distance_squared(game->players[team][closest].x, game->players[team][closest].z,
                                                    chase_x, chase_z);
            }
        }
        flank = 0;
        if (closest >= 0 && game->tactical_ai && game->players[team][closest].action == GAME_ACT_TACKLE)
            continue;                       /* run_tackle() is moving him */
        if (closest >= 0 && arc_contains(game, 1 - team)) {      /* stand him up, do not dive in */
            const GamePlayer *car = &game->players[1 - team][game->ball_player];
            GamePlayer *m = &game->players[team][closest];
            float cx, cz, fx, fz, fl;
            gaa_goalside_point(car->x + car->vel_x * 0.25f, car->z + car->vel_z * 0.25f, goal_x_of(1 - team),
                               GAME_PITCH_WIDTH * 0.5f, having_a_look(game, 1 - team) ? ARC_LINE : ARC_CONTAIN, &cx, &cz);
            ai_move_to(game, m, team, closest, cx, cz, delta_time);
            fx = car->x - m->x; fz = car->z - m->z; fl = sqrtf(fx * fx + fz * fz);
            if (fl > 0.05f && fl < 6.0f) { m->facing_x = fx / fl; m->facing_z = fz / fl; }
            continue;
        }
        if (closest >= 0 && game->tactical_ai && game->ball_team == 1 - team && game->ball_player >= 0 &&
            !game->human_team[game->ball_team] && closest_distance < FLANK_FROM * FLANK_FROM) {
            const GamePlayer *car = &game->players[game->ball_team][game->ball_player];
            const GamePlayer *m = &game->players[team][closest];
            float ax = m->x - car->x, az = m->z - car->z;
            flank = player_speed_now(car) > 3.0f && ax * car->facing_x + az * car->facing_z < 0.35f;
        }
        if (closest >= 0 && !player_busy(&game->players[team][closest]) && flank) {
            /* On his heels is no place to tackle from: draw level at the shoulder he is nearest. */
            GamePlayer *m = &game->players[team][closest];
            const GamePlayer *car = &game->players[game->ball_team][game->ball_player];
            float px = -car->facing_z, pz = car->facing_x;
            float side = (m->x - car->x) * px + (m->z - car->z) * pz >= 0.0f ? 1.0f : -1.0f;
            float dx = car->x + car->facing_x * 0.45f + px * side * 0.85f - m->x;
            float dz = car->z + car->facing_z * 0.45f + pz * side * 0.85f - m->z;
            float length = sqrtf(dx * dx + dz * dz);
            float cap = fminf(AI_SPEED * stamina_scale(m) / cpu_tune(game, team)->reaction,
                              player_speed_now(car) + 1.5f);
            float step = fminf(cap * delta_time, length);
            tactical_observe_target(&m->tactical_observation, game->tactical_tick, m->x + dx, m->z + dz,
                                    game->ball_team, game->ball_player);
            if (length > 0.001f) {
                m->x = clampf(m->x + dx / length * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                m->z = clampf(m->z + dz / length * step, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            }
            m->facing_x = car->facing_x;
            m->facing_z = car->facing_z;
            m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
        } else if (closest >= 0 && closest_distance >
            (game->tactical_ai && game->ball_team < 0 ? 0.25f * 0.25f : 1.2f * 1.2f)) {
            GamePlayer *chaser = &game->players[team][closest];
            float dx = chase_x - chaser->x;
            float dz = chase_z - chaser->z;
            float length = sqrtf(dx * dx + dz * dz);
            if (length > 0.001f) {
                float cap = AI_SPEED * stamina_scale(chaser) / cpu_tune(game, team)->reaction;
                float step;
                float gap = length;
                /* a CPU defender closing on a human carrier holds his line
                 * instead of sprinting through him. Both-CPU matches do not. */
                if (game->ball_team >= 0 && game->ball_team <= 1 &&
                    game->human_team[game->ball_team] && game->ball_player >= 0 &&
                    team != game->ball_team)
                    cap = (gap > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) * stamina_scale(chaser) / cpu_tune(game, team)->reaction;
                /* Most defenders get in front before they tackle. About one
                 * approach in six dives in from behind and takes the free. */
                if (game->ball_team >= 0 && game->ball_player >= 0 && game->ball_team != team) {
                    const GamePlayer *car = &game->players[game->ball_team][game->ball_player];
                    float ax = chaser->x - car->x, az = chaser->z - car->z;
                    float al = sqrtf(ax * ax + az * az);
                    float ap = al > 0.05f ? (ax * car->facing_x + az * car->facing_z) / al : 1.0f;
                    if (game->human_team[game->ball_team] && team != game->ball_team)
                        cap = (al > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) * stamina_scale(chaser) / cpu_tune(game, team)->reaction;
                    if (ap < -0.26f && al > 1.8f && al < 8.0f) {
                        int *plan = game->tactical_ai ? &game->team_tackle_plan[team]
                                                     : &game->cpu_tackle_plan;
                        if (*plan == 0)
                            *plan = frand01(game) < 0.16f * cpu_tune(game, team)->pressing ? 1 : 2;
                        if (*plan == 2) {
                            float fx = car->facing_x, fz = car->facing_z;
                            float fl = sqrtf(fx * fx + fz * fz);
                            if (fl < 0.2f) {
                                fx = goal_x_of(game->ball_team) > car->x ? 1.0f : -1.0f;
                                fz = 0.0f;
                                fl = 1.0f;
                            }
                            dx = car->x + fx / fl * 1.65f - chaser->x;
                            dz = car->z + fz / fl * 1.65f - chaser->z;
                            length = sqrtf(dx * dx + dz * dz);
                        }
                    } else if (ap >= -0.10f) {
                        if (game->tactical_ai) game->team_tackle_plan[team] = 0;
                        else game->cpu_tackle_plan = 0;
                    }
                }
                tactical_observe_target(&chaser->tactical_observation, game->tactical_tick,
                                        chaser->x + dx, chaser->z + dz,
                                        game->ball_team >= 0 ? game->ball_team : -1,
                                        game->ball_team >= 0 ? game->ball_player : -1);
                if (length <= 0.001f) continue;
                if (game->tactical_ai && game->ball_team >= 0 && !game->human_team[game->ball_team])   /* arrive at his pace, not through him */
                    cap = fminf(cap, player_speed_now(&game->players[game->ball_team][game->ball_player]) +
                                     sqrtf(2.0f * RUN_BRAKE * fmaxf(length - 1.0f, 0.0f)) + 1.0f);
                if (game->tactical_ai && game->ball_team < 0 && chaser->shoulder_time != 0.0f && chaser->stumble_time > 0.0f) cap *= 0.60f;   /* knocked off his stride */
                if (meeting && (game->kick_clean || meeting == game->cross_to))      /* be there when it drops: a man flat out runs on past it */
                    cap = fminf(cap, fmaxf(game_arrive_speed(game, cap, length), length / soonest * MEET_HURRY));
                step = cap * delta_time;
                if (game->ball_team >= 0 && step > length - 1.0f) step = length - 1.0f;
                if (step < 0.0f) step = 0.0f;
                chaser->facing_x = dx / length;
                chaser->facing_z = dz / length;
                if (meeting && meeting == game->cross_to && soonest < 0.7f) {       /* opens up to the goal as he goes up */
                    float gx = goal_x_of(team) - chaser->x, gz = GAME_PITCH_WIDTH * 0.5f - chaser->z, gl = fmaxf(am_hypotf(gx, gz), 0.1f);
                    float fx = gx / gl + 0.5f * (game->ball.x - chaser->x) / fmaxf(am_hypotf(game->ball.x - chaser->x, game->ball.z - chaser->z), 0.1f);
                    float fz = gz / gl + 0.5f * (game->ball.z - chaser->z) / fmaxf(am_hypotf(game->ball.x - chaser->x, game->ball.z - chaser->z), 0.1f), fl = fmaxf(am_hypotf(fx, fz), 0.1f);
                    chaser->facing_x = fx / fl;
                    chaser->facing_z = fz / fl;
                }
                chaser->x = clampf(chaser->x + chaser->facing_x * step,
                                   1.0f, GAME_PITCH_LENGTH - 1.0f);
                chaser->z = clampf(chaser->z + chaser->facing_z * step,
                                   1.0f, GAME_PITCH_WIDTH - 1.0f);
                chaser->movement = clampf(step / (AI_SPEED * delta_time),
                                          0.0f, 1.0f);
            }
        }
    }

    if (game->ball_team >= 0 && game->ball_player >= 0 &&
        ((game->ball_team == 0 && !game->tactical_ai) ||
         (game->tactical_ai && !game->human_team[1 - game->ball_team]))) {
        int att = game->ball_team;
        int def = 1 - att;
        const GamePlayer *carrier = &game->players[att][game->ball_player];
        float *t_time = game->tactical_ai ? &game->team_tackle_time[def] : &game->cpu_tackle_time;
        int *t_plan = game->tactical_ai ? &game->team_tackle_plan[def] : &game->cpu_tackle_plan;
        float nearest_distance = 1000000.0f;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[def][player].off) continue;
            float distance = distance_squared(
                game->players[def][player].x, game->players[def][player].z,
                carrier->x, carrier->z);
            if (distance < nearest_distance) nearest_distance = distance;
        }
        if (nearest_distance <= CPU_TACKLE_RANGE * CPU_TACKLE_RANGE || now_or_never(game, def, carrier)) {
            *t_time += delta_time;
            if ((*t_time >= (game->tactical_ai ? TACTICAL_TACKLE_COMMIT : CPU_TACKLE_COMMIT_TIME) * cpu_tune(game, def)->tackle_commit ||
                 now_or_never(game, def, carrier)) && carrier->held_time <= 0.0f &&
                game->protect_time <= 0.0f && !game->restart_pending &&
                !player_busy(carrier)) {
                int tackler = 0;
                float roll;
                nearest_distance = 1000000.0f;
                for (player = 0; player < GAME_TEAM_SIZE; player++) {
                    if (game->players[def][player].off) continue;
                    float distance = distance_squared(
                        game->players[def][player].x,
                        game->players[def][player].z, carrier->x, carrier->z);
                    if (distance < nearest_distance) {
                        nearest_distance = distance;
                        tackler = player;
                    }
                }
                *t_time = 0.0f;
                {
                    /* from behind or over the shoulder is a free; a frontal
                     * tackle is less certain, and a solo or bounce is easier */
                    GamePlayer *who = &game->players[def][tackler];
                    GamePlayer *carrier_mut = &game->players[att][game->ball_player];
                    float bx = who->x - carrier->x, bz = who->z - carrier->z;
                    float bl = sqrtf(bx * bx + bz * bz);
                    int call = game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                                                who->x, who->z, who->facing_x, who->facing_z);
                    int heavy = carrier->action == GAME_ACT_SOLO || carrier->action == GAME_ACT_BOUNCE;
                    float miss_at;
                    int swung = 0;
                    if (call != GAME_TACKLE_OK && (*t_plan == 2 || (game->tactical_ai && *t_plan != 1))) {
                        /* still getting in front: no swing this time */
                    } else if (game->tactical_ai && bl - TACKLE_LANDS * closing_speed(who, carrier) > TACKLE_REACH) {
                        /* he would not get there: keep running */
                    } else if (who->tackle_cooldown > 0.0f) {
                        /* Returning here skipped the off-ball planners, so everybody else on the
                         * pitch missed a stride. With carriers on the move that is every 0.2 s. */
                        if (game->tactical_ai) goto position_off_ball;
                        return 1;
                    } else {
                        begin_action(who, GAME_ACT_TACKLE);
                        who->tackle_cooldown = 1.15f;
                        if (game->tactical_ai) {    /* lands when he gets there: land_tackle() */
                            who->tackle_style = tackle_style_for(game, def, who, carrier);
                            if (who->tackle_style == GAME_TACKLE_CHARGE)
                                go_shoulder_to_shoulder(who, tackler, carrier_mut, game->ball_player, SHOULDER_WHOLE);
                            who->tackle_due = call == GAME_TACKLE_OK ? 1 : 2;
                            /* The inertia pass leaves a tackler alone, so undo the planner's jump for this tick. */
                            who->x = who->last_x + who->vel_x * delta_time;
                            who->z = who->last_z + who->vel_z * delta_time;
                            if (who->tactical_observation.decision_count == 0) {    /* not the man who was pressing */
                                tactical_observe_target(&who->tactical_observation, game->tactical_tick,
                                                        carrier->x, carrier->z, att, game->ball_player);
                                tactical_observe_decision(&who->tactical_observation, game->tactical_tick,
                                                          "tackle", "goes in on the carrier", TACTICAL_OWNER_OTHER_AI);
                            }
                            goto position_off_ball;
                        }
                        if (bl < 3.2f && call != GAME_TACKLE_OK) {
                            separate_contact_pair(carrier_mut, who, 0.90f, 0.50f);
                            commit_foul(game, def, tackler, game->ball_player, GAME_FOUL_TECHNICAL,
                                        carrier->x, carrier->z,
                                        call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND
                                                                  : GAME_EVENT_TACKLE_SHOULDER);
                            return 1;
                        }
                        roll = frand01(game);
                        miss_at = heavy ? 0.40f : 0.62f;
                        if (carrier->shielding) miss_at *= 0.45f;
                        if (roll < 0.10f) {
                            int foul = pick_cynical_foul(game);
                            if (foul != GAME_FOUL_TECHNICAL)
                                begin_action(&game->players[def][tackler], GAME_ACT_TRIP);
                            separate_contact_pair(carrier_mut, who, 0.90f, 0.50f);
                            commit_foul(game, def, tackler, game->ball_player, foul, carrier->x, carrier->z,
                                        GAME_EVENT_FOUL_TACKLE);
                            return 1;
                        }
                        if (roll > miss_at) {
                            separate_contact_pair(carrier_mut, who, GAME_PLAYER_MIN_SEP, 0.45f);
                            goto position_off_ball; /* missed: possession and play continue */
                        }
                        swung = 1;
                    }
                    if (swung) {
                        /* Legal shoulder-to-shoulder contact can stumble the carrier and spill loose */
                        if (game->shoulder_barge && !carrier->shielding && !heavy &&
                            game->players[att][game->ball_player].movement > 0.5f &&
                            frand01(game) < 0.25f) {
                            float spill = 4.5f;
                            float stumble = 0.42f;
                            SportsContestResult contest;
                            if (gaelic_contest_impulse(game, carrier_mut, who,
                                                       SPORTS_CONTEST_SHOULDER, &contest)) {
                                spill = 4.5f * clampf(contest.normal_impulse / 250.0f, 0.35f, 1.3f);
                                stumble = 0.42f * contest.stumble;
                            }
                            separate_contact_pair(carrier_mut, who, 1.02f, 0.72f);
                            game->players[att][game->ball_player].stumble_time = stumble;
                            game->ball_team = -1;
                            game->ball_player = -1;
                            game->ball.velocity_x = who->facing_x * spill;
                            game->ball.velocity_z = who->facing_z * spill;
                            game->ball.velocity_y = 2.4f;
                            game->ball.in_flight = 1;
                            game->pickup_delay = 0.25f;
                            game->event_team = def;
                            set_event(game, GAME_EVENT_SHOULDER_BARGE);
                            return 1;
                        }
                        separate_contact_pair(carrier_mut, who, 0.92f, 0.55f);
                        game->ball_team = def;
                        game->ball_player = tackler;
                        game->steps_carried = 0;
                        game->step_time = 0.0f;
                        game->last_was_bounce = 0;
                        game->last_touch_team = def;
                        game->cpu_possession_time = 0.0f;
                        game->team_possession_time[def] = 0.0f;
                        game->ball.velocity_x = 0.0f;
                        game->ball.velocity_z = 0.0f;
                        game->ball.velocity_y = 0.0f;
                        game->ball.curve = 0.0f;
                        set_event(game, GAME_EVENT_TACKLE);
                    }
                }
            }
        } else {
            *t_time = 0.0f;
        }
    } else {
        game->cpu_tackle_time = 0.0f;
        game->cpu_tackle_plan = 0;
        game->team_tackle_time[0] = game->team_tackle_time[1] = 0.0f;
        game->team_tackle_plan[0] = game->team_tackle_plan[1] = 0;
    }

position_off_ball:
    if (!game->ai_support && !game->tactical_ai && game->ball_team == 1 && game->ball_player >= 0) {
        static const int support_players[3] = {7, 8, 12};
        int support;
        const GamePlayer *carrier =
            &game->players[1][game->ball_player];
        for (support = 0; support < 3; support++) {
            int index = support_players[support];
            GamePlayer *member = &game->players[1][index];
            float target_x, target_z;
            if (index == game->ball_player || member->off) continue;
            target_x = carrier->x - 9.0f - (float)support * 6.0f;
            target_z = GAME_PITCH_WIDTH * 0.5f +
                (support == 0 ? -13.0f : support == 1 ? 13.0f : 0.0f);
            ai_move_to(game, member, 1, index, target_x, target_z, delta_time);
            set_ai_intent(game, member, support < 2 ? GAME_AI_SUPPORT_CLOSE : GAME_AI_SUPPORT_DEEP,
                          "support cpu carrier");
        }
    }
    memset(ai_handled, 0, sizeof ai_handled);
    memset(ai_composite, 0, sizeof ai_composite);
    enforce_three_v_three_cover(game, chasers, delta_time);
    gather_under_high_ball(game, chasers, delta_time);
    stand_in_the_line(game, delta_time);
    if (game->tactical_ai && !game->ai_support && !game->restart_pending) {
        update_tactical_formation_composite(game, chasers, delta_time);
    } else {
        if (game->ai_support && !game->restart_pending)
            update_support_and_marking(game, delta_time, chasers);
        shape_kickout(game, delta_time, chasers);
        update_formation(game, delta_time, chasers);
    }
    return 0;
}

static void update_cpu_players(GameState *game, float delta_time)
{
    int team, player;
    int early = update_cpu_players_impl(game, delta_time);
    /* Only status 1 returns after the candidate loop's actual movement *= 0.2.
     * Shootout returns before that loop; throw-in records its own planners.
     * Never invent a hold for those paths or relabel a human-skipped candidate. */
    if (early != 1) return;
    for (team = 0; team < 2; ++team) {
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            GamePlayer *member = &game->players[team][player];
            if (member->off || member->tactical_observation.decision_count != 0) continue;
            if ((team == 0 && game->human_team[0] && player == game->selected_player) ||
                (game->human_team[team] && player == game->team_selected[team])) continue;
            tactical_observe_hold_owner(&member->tactical_observation, game->tactical_tick,
                                        "candidate_decay",
                                        "candidate selection decayed movement before CPU planner early return",
                                        TACTICAL_OWNER_OTHER_AI);
        }
    }
}

/* The nearest man who is free to go runs to the half that is short: up to `short_of` of them. */
static void cover_half(GameState *game, int team, int own_half, int short_of, int chaser, float delta_time)
{
    float half = GAME_PITCH_LENGTH * 0.5f, dir = team == 0 ? 1.0f : -1.0f;
    float tx = half + (own_half ? -6.0f : 6.0f) * dir;
    while (short_of-- > 0) {
        GamePlayer *m;
        float best = 1e9f, dx, d;
        int player, who = -1;
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *cp = &game->players[team][player];
            /* metres into the half; on a person's side, where he is drifting to, so he is stopped in time */
            float in = (cp->x + (game->human_team[team] ? cp->vel_x * 0.8f : 0.0f) - half) * dir * (own_half ? -1.0f : 1.0f);
            if (cp->off || in > 2.0f || player == chaser || ai_handled[team][player] || human_controls(game, team, player) ||
                (game->ball_team == team && game->ball_player == player) ||
                (game->pickup_team == team && game->pickup_player == player) || player_busy(cp)) continue;
            d = game->human_team[team] ? -in : fabsf(cp->x - half);     /* the man already turning finishes the job */
            if (d < best) { best = d; who = player; }
        }
        if (who < 0) return;
        m = &game->players[team][who];
        dx = tx - m->x;
        d = fabsf(dx);
        if (d > 0.2f) {
            float step = fminf(game_arrive_speed(game, AI_SPEED, d) * delta_time, d);
            m->facing_x = dx > 0.0f ? 1.0f : -1.0f;
            m->facing_z = 0.0f;
            m->x = clampf(m->x + m->facing_x * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
        }
        tactical_observe_target(&m->tactical_observation, game->tactical_tick, tx, m->z, -1, -1);
        set_ai_intent_owner(game, m, GAME_AI_CARRY_HOLD_HALF,
                            own_half ? "cover own half for 3v3 shape" : "cover attacking half for 3v3 shape",
                            TACTICAL_OWNER_FORMATION);
        ai_handled[team][who] = 1;
    }
}

static void enforce_three_v_three_cover(GameState *game, const int *chasers, float delta_time)
{
    int team, player;
    float half = GAME_PITCH_LENGTH * 0.5f;
    if (!game->enforce_three_v_three) return;
    for (team = 0; team < 2; team++) {
        int own = 0, opp = 0, need_own = 3, need_opp = 3;
        /* Players walk to a restart in a watched match and put the shape right on the way. When a person is
         * playing it is taken at once, so both sides have to get back into shape while the ball is being set; and for
         * a kick-out there is time to, whoever is playing. */
        if (game->restart_pending && (!(game->human_team[0] || game->human_team[1] || game->restart_type == GAME_RESTART_KICKOUT) ||
                                     game->restart_type == GAME_RESTART_THROW_IN)) continue;
        if (!game->players[team][0].off && (game->players[team][0].x - half) * (team == 0 ? 1.0f : -1.0f) > -2.0f) need_own++;     /* he is one of the four */
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *cp = &game->players[team][player];
            float x;
            if (cp->off) {
                if (player <= 3) need_own--;
                if (player >= 12) need_opp--;
                continue;
            }
            /* Whoever a person is playing can run off at any moment: the others keep the shape without him. */
            if (human_controls(game, team, player)) continue;
            /* and see a man on his way out before he has gone */
            x = cp->x + (game->human_team[team] || game->tactical_ai ? cp->vel_x * 0.8f : 0.0f);
            if (team == 0 ? x < half - 2.0f : x > half + 2.0f) own++;
            if (team == 0 ? x > half + 2.0f : x < half - 2.0f) opp++;
        }
        cover_half(game, team, 1, need_own - own, chasers[team], delta_time);
        cover_half(game, team, 0, need_opp - opp, chasers[team], delta_time);
    }
}

/* The last three stay: a computer player whose next stride over halfway would leave fewer than three
 * team-mates behind him pulls up at the line. A man a person is playing is not counted on. */
static void last_three_stay(GameState *game)
{
    float half = GAME_PITCH_LENGTH * 0.5f;
    int team, player, k;
    if (!game->tactical_ai || !game->enforce_three_v_three || game->restart_pending || game->shootout_active ||
        game->restart_type == GAME_RESTART_THROW_IN) return;
    for (team = 0; team < 2; team++)
        for (k = 0; k < 2; k++) {
            float side = k ? 1.0f : -1.0f;                      /* the half being left */
            int own = (team == 0) == (k == 0), need = 3, there = 0;
            for (player = 1; player < GAME_TEAM_SIZE; player++) {
                const GamePlayer *m = &game->players[team][player];
                if (m->off) { need -= own ? player <= 3 : player >= 12; continue; }
                if (human_controls(game, team, player)) continue;
                there += (m->x - half) * side > 0.0f;
            }
            for (player = 1; player < GAME_TEAM_SIZE && there < need; player++) {
                GamePlayer *m = &game->players[team][player];
                if (m->off || human_controls(game, team, player) || (m->x - half) * side > 0.0f || (m->last_x - half) * side <= 0.0f) continue;
                m->x = half + side * 0.05f;
                there++;
            }
        }
}

/* Everyone not chasing/supporting drifts to a ball-relative formation spot.
 * 3v3 rule: full-backs (1-3) stay in their own half, full-forwards (12-14)
 * stay in the opposition half, so each team always keeps 3 in each half. */
static void update_formation(GameState *game, float delta_time, const int *chasers)
{
    int team, player;
    int possession = game->ball_team >= 0 ? game->ball_team : game->last_touch_team;
    for (team = 0; team < 2; team++) {
        float dir = team == 0 ? 1.0f : -1.0f;
        int shape = game->tactical_ai ? game->tactical_shape[team] : GAME_TACTIC_TRADITIONAL;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *m = &game->players[team][player];
            float fx, fz;
            gaa_formation_position(player, &fx, &fz);
            float hx = team == 0 ? fx : GAME_PITCH_LENGTH - fx;
            float hz = team == 0 ? fz : GAME_PITCH_WIDTH - fz;
            float tx, tz, dx, dz, d, step;
            if (!formation_player_available_ex(game, team, player, chasers,
                                               ai_composite[team][player])) continue;
            tx = hx + (game->ball.x - GAME_PITCH_LENGTH * 0.5f) * 0.45f +
                 (possession == team ? 9.0f : -5.0f) * dir;
            tz = hz + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.3f;
            if (game->tactical_ai && player > 0) {      /* slide over and close up towards the ball */
                float pull = possession == team ? 0.14f : 0.24f;
                tx += (game->ball.x - tx) * pull;
                tz += (game->ball.z - tz) * pull;
            }
            if (shape == GAME_TACTIC_ZONAL_12) {
                if (possession != team && player >= 4 && player <= 11) {
                    /* 12-behind-the-ball screen: bands between 24m and 44m from own goal */
                    float band = (player <= 6) ? 26.0f : (player <= 8) ? 35.0f : 43.0f;
                    tx = (team == 0 ? band : GAME_PITCH_LENGTH - band);
                    tz = GAME_PITCH_WIDTH * 0.5f +
                         (hz - GAME_PITCH_WIDTH * 0.5f) * 0.45f +
                         (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.45f;
                } else if (possession == team && player >= 12) {
                    /* Inside target forwards hold depth near the 13-20m line */
                    tx = team == 0 ? GAME_PITCH_LENGTH - 18.0f : 18.0f;
                }
            } else if (shape == GAME_TACTIC_HIGH_PRESS && player >= 4 && player <= 8) {
                tx += dir * 6.0f;
            }
            if (player == 0) {
                if (game->tactical_ai && game->keeper_sweeper &&
                    possession == team &&
                    (team == 0 ? game->ball.x > 82.0f : game->ball.x < 58.0f)) {
                    /* 12v11 overload: keeper joins outside the opposition 45 as pivot */
                    tx = team == 0 ? 74.0f : 66.0f;
                    tz = GAME_PITCH_WIDTH * 0.5f +
                         (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.25f;
                } else {
                    SportsGoalTarget tgt = gaelic_goal_target_for(team);
                    SportsGoalDefenceInput kin;
                    SportsGoalDefenceDecision kdec;
                    fill_keeper_defence_input(game, team, m, game->ball.x, game->ball.height,
                                              game->ball.z, game->ball.in_flight, &kin);
                    gaelic_keeper_decide(&tgt, &kin, &kdec);
                    tx = kdec.target_x;
                    tz = kdec.target_z;
                }
            }
            if (player >= 1 && player <= 3)
                tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
            if (player >= 12)
                tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
            if (player == 13 && game->tactical_ai)
                tx = team == 0 ? fmaxf(tx, FULL_FORWARD_UP) : fminf(tx, GAME_PITCH_LENGTH - FULL_FORWARD_UP);
            tx = clampf(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            tz = clampf(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            if (game->restart_pending) {      /* hold position during a restart */
                if (game->restart_type == GAME_RESTART_KICKOUT &&
                    game->keeper_sweeper && team == game->ball_team &&
                    (player == 1 || player == 3)) {
                    float rx = team == 0 ? 36.0f : GAME_PITCH_LENGTH - 36.0f;
                    float rz = player == 1 ? 14.0f : GAME_PITCH_WIDTH - 14.0f;
                    float rdx = rx - m->x, rdz = rz - m->z;
                    float rd = sqrtf(rdx * rdx + rdz * rdz);
                    if (rd > 0.8f) {
                        float rstep = fminf(game_arrive_speed(game, AI_SPEED, rd) * delta_time, rd);
                        m->facing_x = rdx / rd;
                        m->facing_z = rdz / rd;
                        m->x += m->facing_x * rstep;
                        m->z += m->facing_z * rstep;
                        m->movement = clampf(rstep / (AI_SPEED * delta_time), 0.0f, 1.0f);
                    } else {
                        m->movement = 0.0f;
                    }
                    tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                                            rx, rz, -1, -1);
                    set_ai_intent(game, m, GAME_AI_KICKOUT_RECEIVER, "open short kickout pocket");
                    continue;
                }
                m->movement = 0.0f;
                set_ai_intent(game, m, GAME_AI_HOLD_RESTART, "hold shape for restart");
                tactical_observe_hold(&m->tactical_observation, game->tactical_tick,
                                      "hold_restart", "hold shape for restart");
                continue;
            }
            tactical_observe_target(&m->tactical_observation, game->tactical_tick, tx, tz, -1, -1);
            set_ai_intent(game, m, GAME_AI_FORMATION, "hold team formation");
            dx = tx - m->x; dz = tz - m->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 1.0f) { m->movement = 0.0f; continue; }
            {
                int recovering = game->tactical_ai && possession != team &&
                                 player >= 4 && player <= 11 &&
                                 (team == 0 ? (m->x > game->ball.x + 2.0f && tx < m->x - 1.5f)
                                            : (m->x < game->ball.x - 2.0f && tx > m->x + 1.5f)) &&
                                 fabsf(m->x - game->ball.x) < 25.0f;     /* tracking back, not from the far end */
                step = fminf(game_arrive_speed(game, recovering ? AI_SPEED :
                             effort_speed(game, team, m, d > 10.0f ? AI_SPEED : AI_JOG_SPEED, d), d) * delta_time, d);
            }
            m->facing_x = dx / d; m->facing_z = dz / d;
            m->x += m->facing_x * step;
            m->z += m->facing_z * step;
            m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
        }
    }
}

static void update_tactical_formation_composite(GameState *game, const int *chasers,
                                                float delta_time)
{
    GameState deferred;

    /* Keep the dirty tree's private planner snapshot, but arbitrate the
     * adapter and formation writes while they run. No observation is folded
     * or filtered after the fact: the helper records a conflict if the
     * single-decision precondition is not met. */
    memcpy(&deferred, game, sizeof deferred);
    ga_ai_update_shared(&deferred, chasers, delta_time);
    shape_kickout(&deferred, delta_time, chasers);
    update_formation(&deferred, delta_time, chasers);

    /* One authoritative commit publishes the adapter, kickout and formation
     * waypoints together. The planner marks remain explicit for the ownership
     * contracts and are reset at the next CPU planner tick or game_init. */
    memcpy(game, &deferred, sizeof *game);
}

static float nearest_defender_distance(const GameState *game, int team,
                                       float x, float z)
{
    int player;
    float nearest = 1000000.0f;
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[1 - team][player].off) continue;
        const GamePlayer *member = &game->players[1 - team][player];
        float distance = distance_squared(member->x, member->z, x, z);
        if (distance < nearest) nearest = distance;
    }
    return sqrtf(nearest);
}

/* Advance the step count for any carrier. The 5th step (past GAME_CARRY_STEPS) is overcarrying. */
static int count_steps(GameState *game, float distance)
{
    return gaa_count_steps(&game->steps_carried, &game->step_time, distance, GAME_CARRY_STEPS);
}

static void start_solo(GameState *game, GamePlayer *carrier)
{
    begin_action(carrier, GAME_ACT_SOLO);
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->touched_by = 1 + game->ball_team * GAME_TEAM_SIZE + game->ball_player;
    game->last_was_bounce = 0;
    set_event(game, GAME_EVENT_SOLOED);
}

static int start_bounce(GameState *game, int team, GamePlayer *carrier)
{
    if (game->last_was_bounce) {     /* only one bounce in a row: free to opposition */
        award_free(game, 1 - team, carrier->x, carrier->z, GAME_EVENT_ILLEGAL_BOUNCE);
        return 0;
    }
    begin_action(carrier, GAME_ACT_BOUNCE);
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->touched_by = 1 + game->ball_team * GAME_TEAM_SIZE + game->ball_player;
    game->last_was_bounce = 1;
    set_event(game, GAME_EVENT_BOUNCED);
    return 1;
}

#define FIRST_TOUCH_ROOM 1.5f   /* metres of room he wants to solo it as soon as he has it */
#define FIRST_TOUCH_STEPS 2
#define FIRST_BOUNCES 3u        /* in eight of them it is a bounce */
#define CARRY_ACCEL 7.0f    /* m/s^2 */
#define CARRY_TURN 7.0f     /* how fast a carrier can bend his run, 1/s */

/* Bend the run around defenders in front and away from the sidelines. */
static void steer_past_defenders(const GameState *game, int team, const GamePlayer *carrier,
                                 float *dx, float *dz)
{
    float side = 0.0f, length;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float ox, oz, along, across, distance;
        if (d->off) continue;
        ox = d->x + d->vel_x * 0.25f - carrier->x;
        oz = d->z + d->vel_z * 0.25f - carrier->z;
        distance = sqrtf(ox * ox + oz * oz);
        if (distance > 8.0f || distance < 0.01f) continue;
        along = (ox * *dx + oz * *dz) / distance;
        if (along < 0.15f) continue;
        across = (*dx * oz - *dz * ox) / distance;      /* + : he is on the +90 degree side */
        side -= (across >= 0.0f ? 1.0f : -1.0f) * (1.0f - distance / 8.0f) * 1.5f * along;
    }
    side = clampf(side, -1.6f, 1.6f);
    {
        float nx = *dx - *dz * side, nz = *dz + *dx * side;
        if (carrier->z < 7.0f) nz += (7.0f - carrier->z) * 0.3f;
        if (carrier->z > GAME_PITCH_WIDTH - 7.0f) nz -= (carrier->z - GAME_PITCH_WIDTH + 7.0f) * 0.3f;
        length = sqrtf(nx * nx + nz * nz);
        if (length < 0.05f) return;
        *dx = nx / length;
        *dz = nz / length;
    }
}

/* Smallest gap between a pass along the ground plan and any defender near it. */
static float pass_lane(const GameState *game, int team, float x1, float z1, float x2, float z2)
{
    float best = 1000000.0f;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float f, distance;
        if (d->off) continue;
        f = segment_closest_fraction(x1, z1, x2, z2, d->x, d->z);
        distance = distance_squared(d->x, d->z, x1 + (x2 - x1) * f, z1 + (z2 - z1) * f);
        if (f > 0.05f && distance < best) best = distance;
    }
    return sqrtf(best);
}

/* Width in metres, at the posts, that a point attempt on the run can land in. The posts are
 * 6.5 m apart: most go over from 20 m, about three in five from 35 m, fewer with a man on him. */
static float shot_spread(float distance, float pressure)
{
    return 1.6f + distance * 0.27f + (pressure < 2.5f ? 2.0f : 0.0f);
}

/* Distance to the nearest defender inside a wide cone in front of the carrier. */
static float defender_ahead(const GameState *game, int team, const GamePlayer *carrier)
{
    float best = 1000000.0f;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float ox = d->x - carrier->x, oz = d->z - carrier->z;
        float distance = sqrtf(ox * ox + oz * oz);
        if (d->off || distance >= best) continue;
        if (ox * carrier->facing_x + oz * carrier->facing_z > 0.6f * distance) best = distance;
    }
    return best;
}

#define SPACE_AHEAD 7.0f            /* metres */
#define SPACE_ROUND 2.5f
#define SPACE_LONGEST 7.0f          /* seconds */

/* A computer player's kick-pass drops into the chest: lofted enough to come down at the man it is for,
 * not to go through at head height and bounce four metres behind him. */
#define KICK_RACE 0.6f          /* a defender has this share of the receiver's distance to spare, and then */
#define KICK_SPARE 2.5f         /* these metres more, or the ball is not on */
#define KICK_FAR 26.0f          /* metres: past this it hangs longer, */
#define KICK_FAR_CARE 0.60f     /* and each metre more wants this much more room round him */
#define KICK_LANE 3.5f          /* metres clear of a defender where the ball is low enough to cut out */

static float kick_pass_speed(float distance) { return 12.0f + distance * 0.30f; }

/* Seconds in the air, slowed by drag on the way. */
static float kick_flight_time(float distance)
{
    float slow = game_ball_params()->drag_quadratic * distance;
    return distance / kick_pass_speed(distance) * (1.0f + slow * 0.5f + slow * slow / 6.0f);
}

/* Smallest gap to a defender where he could reach it: leaving the boot, or coming down. */
static float kick_lane(const GameState *game, int team, float x1, float z1, float x2, float z2, float length)
{
    float best = 1000000.0f;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float f, distance;
        if (d->off) continue;
        f = segment_closest_fraction(x1, z1, x2, z2, d->x, d->z);
        if (f * length > 9.0f && (1.0f - f) * length > 9.0f) continue;      /* over his head */
        if (f <= 0.02f) continue;
        distance = distance_squared(d->x, d->z, x1 + (x2 - x1) * f, z1 + (z2 - z1) * f);
        if (distance < best) best = distance;
    }
    return sqrtf(best);
}

/* Could one of them get to it on the way? He sees it kicked, runs, and goes up for it: the least any of them would miss it
 * by, in metres, wherever it is low enough to reach. Less than nothing, and it is his. */
#define KICK_SEEN 0.30f             /* seconds before he moves */
#define KICK_AFTER 6.0f             /* m/s he goes after it */
#define KICK_SAFE -1.0f             /* a metre in hand for him is as far as he will chance it */
static float kick_missed_by(const GameState *game, int team, float x1, float z1, float x2, float z2, float length)
{
    float time = fmaxf(kick_flight_time(length), 0.1f), up = (KICK_CHEST - 0.28f) / time + 0.5f * GAME_BALL_GRAVITY * time, least = 99.0f;
    int i, k;
    for (k = 1; k <= 10; k++) {
        float t = time * (float)k / 10.0f, u = t / time, x = x1 + (x2 - x1) * u, z = z1 + (z2 - z1) * u;
        if (0.28f + up * t - 0.5f * GAME_BALL_GRAVITY * t * t > LEAP_TOP) continue;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *d = &game->players[1 - team][i];
            float gone = fmaxf(t - KICK_SEEN, 0.0f);
            if (d->off) continue;
            least = fminf(least, sqrtf(distance_squared(d->x + d->vel_x * fminf(t, KICK_SEEN), d->z + d->vel_z * fminf(t, KICK_SEEN), x, z)) - LEAP_NEAR - KICK_AFTER * gone);
        }
    }
    return least;
}

#define CARRY_PRESSED_TIME 0.62f    /* seconds: a man on him, he pops it off as soon as he has it */
#define HAND_LANE 2.0f              /* metres clear of a defender on the way */
#define HAND_SPACE 3.5f             /* and round the man it is for */
#define KICK_ROOM 2.2f              /* metres he needs to get a kick away without it being smothered */
#define CARRY_LEAST 0.9f            /* seconds a man keeps the ball before he looks to move it on, */
#define CARRY_MORE 1.2f             /* and up to this much longer */
#define WAIT_TIME 14.0f              /* seconds with the ball before a set attack takes a point that is not on a plate, */
#define WAIT_ROOM 5.0f              /* unless he has this much room, */
#define WAIT_IN 24.0f               /* or is this near */
#define GOAL_NEAR 18.0f            /* metres out, */
#define GOAL_ROOM 3.7f             /* and with this much round him, he goes for goal */
#define KICK_WORTH 3.0f            /* with time on the ball he only kicks it for something this good */
#define KICK_WAIT 0.8f              /* seconds past his run he will look for a hand-pass first */
#define KICK_OVER -2.0f             /* this much better than the hand-pass that is on, and he kicks it instead */
#define KICK_RUNNER 3.0f           /* a man who has made a run for it is worth more */
#define KICK_UP 1.0f               /* metres up the pitch it has to gain */
#define ARC_KICK_LIKED 9.0f         /* around the arc, a kick across to the far side is worth this much more than another short one */
#define HAND_NEAR 7.0f              /* metres: a free man this close gets it from the hand, not a kick over his head */
#define HANDPASS_EARLY_TIME 0.6f
#define HANDPASS_EARLY_SCORE 8.0f   /* metres of space and progress, roughly */

/* The CPU carrier's choice between running on, a hand-pass and a kick-pass (#1050).
 *
 * He runs while there is grass in front of him and his run is young. Closed down, or once he
 * has had his run, he gives it to a supporting player, by hand when one is close enough and
 * by foot when only a longer ball is on. Returns 1 when a release was started. */
static int cpu_carrier_pass(GameState *game, int team, float t, float pressure, float dir, int can_kick)
{
    GamePlayer *carrier = &game->players[team][game->ball_player];
    int hold_half = game->enforce_three_v_three &&
                    !game_can_cross_half(game, team, game->ball_player, carrier->x + dir * 2.0f);
    float ahead = defender_ahead(game, team, carrier);
    int pressed = pressure < 1.4f || ahead < 3.2f || carrier->stumble_time > 0.0f;
    /* grass in front of him, nobody at his shoulder: he keeps going, and takes them on */
    int in_space = ahead > SPACE_AHEAD && pressure > SPACE_ROUND && t < SPACE_LONGEST;
    int tired_of_it = (t > game->carry_budget && !in_space) || hold_half;
    int in_no_hurry = !counter_attack(game, team, game_distance_to_goal(team, carrier->x, carrier->z));
    int hand = -1, foot = -1, near = -1, beside = 0, player;
    float hand_score = -1000000.0f, foot_score = -1000000.0f;
    float hand_x = 0.0f, hand_z = 0.0f, hand_d = 0.0f, foot_x = 0.0f, foot_z = 0.0f, foot_d = 0.0f;
    float near_x = 0.0f, near_z = 0.0f, near_d = HAND_NEAR;
    float hx, hz, kx, kz;

    if (t < (pressed ? CARRY_PRESSED_TIME : CARRY_MIN_TIME) || !(pressed || tired_of_it || t > 0.9f)) return 0;
    release_point(carrier, GAME_ACT_HANDPASS, &hx, &hz);
    release_point(carrier, GAME_ACT_KICK, &kx, &kz);
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *mate = &game->players[team][player];
        float space, forward, d, x, z, lane, score, time;
        if (mate->off || player == game->ball_player || player_busy(mate)) continue;
        space = nearest_defender_distance(game, team, mate->x, mate->z);
        /* hand-pass, led to where he will be */
        d = sqrtf(distance_squared(hx, hz, mate->x, mate->z));
        time = game_action_contact(GAME_ACT_HANDPASS) + d / (HANDPASS_SPEED + d * 0.45f);
        x = clampf(mate->x + mate->vel_x * time, 2.0f, GAME_PITCH_LENGTH - 2.0f);
        z = clampf(mate->z + mate->vel_z * time, 2.0f, GAME_PITCH_WIDTH - 2.0f);
        d = sqrtf(distance_squared(hx, hz, x, z));
        forward = (x - hx) * dir;
        lane = pass_lane(game, team, hx, hz, x, z);
        if (d >= 3.0f && d <= 14.0f && forward > (pressed ? -9.0f : in_no_hurry ? -7.0f : -2.0f) && lane > HAND_LANE + d * 0.10f && space > HAND_SPACE) {
            score = forward * 0.35f + fminf(space, 8.0f) + fminf(lane, 4.0f) - d * 0.15f;
            if (score > hand_score) { hand_score = score; hand = player; hand_x = x; hand_z = z; hand_d = d; }
        }
        if (d >= 2.5f && d < near_d && lane > 1.1f && space > HAND_SPACE) { near = player; near_x = x; near_z = z; near_d = d; }
        beside |= d < HAND_NEAR + 0.5f && space > 2.8f;
        /* kick-pass: to where he will be when it drops, if he is the man who gets there */
        d = sqrtf(distance_squared(kx, kz, mate->x, mate->z));
        time = game_action_contact(GAME_ACT_KICK) + kick_flight_time(d);
        x = clampf(mate->x + mate->vel_x * time * KICK_LEAD, 4.0f, GAME_PITCH_LENGTH - 4.0f);
        z = clampf(mate->z + mate->vel_z * time * KICK_LEAD, 4.0f, GAME_PITCH_WIDTH - 4.0f);
        no_further_than_his_run(mate, &x, &z);
        d = sqrtf(distance_squared(kx, kz, x, z));
        if (space < KICK_TIGHT && d > 1.0f) {   /* a man tight behind him: into the space in front, for him to come to */
            x -= (x - kx) / d * KICK_FRONT;
            z -= (z - kz) / d * KICK_FRONT;
            d -= KICK_FRONT;
        }
        forward = (x - kx) * dir;
        if (d >= 14.0f && d <= 42.0f && forward > KICK_UP &&
            (!game->enforce_three_v_three || game_can_cross_half(game, team, player, x))) {
            float goal = game_distance_to_goal(team, x, z);
            float spare = nearest_defender_distance(game, team, x, z) -
                          sqrtf(distance_squared(mate->x, mate->z, x, z)) * KICK_RACE;
            lane = kick_lane(game, team, kx, kz, x, z, d);
            score = forward * 0.35f + fminf(fmaxf(space, 2.0f * spare), 12.0f) - d * 0.12f +
                    (goal < 40.0f ? 3.0f : 0.0f) + (mate->dart_time > 0.0f && mate->dart_time < DART_LASTS - 0.7f ? KICK_RUNNER : 0.0f);
            if (spare > KICK_SPARE + KICK_FAR_CARE * fmaxf(d - KICK_FAR, 0.0f) && lane > KICK_LANE && kick_missed_by(game, team, kx, kz, x, z, d) > KICK_SAFE && score > foot_score) {
                foot_score = score; foot = player; foot_x = x; foot_z = z; foot_d = d;
            }
        }
    }
    /* A really good ball over the top is worth an early kick; otherwise work it by hand. */
    if (can_kick && foot >= 0 && near < 0 && !pressed && t > 0.9f && foot_score > KICK_EARLY_SCORE &&
        frand01(game) < 0.03f) hand = -1;
    else if (!pressed && !tired_of_it &&      /* a free man in a better place, and somebody coming */
             !(hand >= 0 && !in_space && t > HANDPASS_EARLY_TIME && pressure < 6.0f && hand_score > HANDPASS_EARLY_SCORE)) return 0;
    /* a long one up the field to a man on his own is better than another short one, with time to pick him out */
    if (hand >= 0 && foot >= 0 && near < 0 && !beside && can_kick && !pressed && !hold_half && pressure > KICK_ROOM && foot_score > hand_score + KICK_OVER) hand = -1;
    if (hand < 0 && foot >= 0 && near >= 0) { hand = near; hand_x = near_x; hand_z = near_z; hand_d = near_d; }
    if (hand >= 0) {
        float speed = HANDPASS_SPEED + hand_d * 0.45f;
        set_ai_intent(game, carrier, GAME_AI_HANDPASS, "handpass to open support");
        cpu_release_toward_team_player(game, team, game->ball_player, hand_x, hand_z, speed,
                                       lift_for(hand_d, speed, 0.6f, 1.25f), GAME_EVENT_HANDPASSED, hand);
        carrier->give_and_go_time = 1.6f;
        return 1;
    }
    if (foot >= 0 && !pressed && !hold_half && in_no_hurry && foot_score < KICK_WORTH && t < game->carry_budget + KICK_WAIT) return 0;
    if (foot >= 0 && beside && !pressed && t < game->carry_budget + 2.0f * KICK_WAIT) return 0;      /* he waits for the man beside him to get clear */
    if (foot >= 0 && can_kick && pressure > KICK_ROOM && (!pressed || t > 0.8f)) {
        float speed = kick_pass_speed(foot_d);
        set_ai_intent(game, carrier, GAME_AI_KICKPASS, "kickpass forward into space");
        cpu_release_toward_team_player(game, team, game->ball_player, foot_x, foot_z, speed,
                                       lift_for(foot_d, speed, 0.28f, KICK_CHEST), GAME_EVENT_KICKED, foot);
        return 1;
    }
    return 0;       /* nothing on: keep the ball and keep running */
}

/* Metres of open grass between him and the posts, in a lane he could run or shoot down. */
static float gap_to_goal(const GameState *game, int team, float x, float z, float half_width)
{
    float gx = goal_x_of(team) - x, gz = GAME_PITCH_WIDTH * 0.5f - z, l = fmaxf(sqrtf(gx * gx + gz * gz), 0.1f), best = l;
    int i;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float ox = d->x - x, oz = d->z - z, along = (ox * gx + oz * gz) / l, across = fabsf(ox * gz - oz * gx) / l;
        if (d->off || along < -0.5f || across > half_width + along * 0.12f) continue;
        best = fminf(best, fmaxf(along, 0.0f));
    }
    return best;
}

/* Give it to the man round the arc, or in to a runner who has got free. Returns 1 when it has gone. */
static int arc_pass(GameState *game, int team, float t, float pressure, int can_kick, int look_in)
{
    GamePlayer *carrier = &game->players[team][game->ball_player];
    float hx, hz, kx, kz, best = 0.0f, bx = 0.0f, bz = 0.0f, bd = 0.0f, goal = game_distance_to_goal(team, carrier->x, carrier->z);
    float here = arc_angle(team, carrier->x, carrier->z), eager = clampf(game->arc_time / ARC_PATIENCE, 0.0f, 1.0f);
    int who = -1, by_hand = 0, inside = 0, player, near = -1, beside = 0;
    float nx = 0.0f, nz = 0.0f, nd = HAND_NEAR;
    int move_it = pressure < 2.4f || t > fminf(game->carry_budget, ARC_GIVE);
    int looked = game->arc_looked >= 0.0f && game->arc_time - game->arc_looked < ARC_LOOK_LEAST + ARC_LOOK_MORE + 2.0f && goal > ARC_LOOK_FROM - 2.0f;
    release_point(carrier, GAME_ACT_HANDPASS, &hx, &hz);
    release_point(carrier, GAME_ACT_KICK, &kx, &kz);
    for (player = 1; player < GAME_TEAM_SIZE; player++) {      /* a free man beside him: no call to kick it */
        const GamePlayer *m = &game->players[team][player];
        beside |= !m->off && player != game->ball_player && distance_squared(carrier->x, carrier->z, m->x, m->z) < HAND_NEAR * HAND_NEAR &&
                  nearest_defender_distance(game, team, m->x, m->z) > 3.0f;
    }
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *m = &game->players[team][player];
        float d = sqrtf(distance_squared(carrier->x, carrier->z, m->x, m->z)), x, z, time, space, lane, score, mg;
        int hand = d <= 14.0f, in;
        if (m->off || player == game->ball_player || player_busy(m) || d < 3.5f || d > 32.0f || (!hand && !can_kick)) continue;
        time = game_action_contact(hand ? GAME_ACT_HANDPASS : GAME_ACT_KICK) +
               (hand ? d / (HANDPASS_SPEED + d * 0.45f) : kick_flight_time(d));
        x = clampf(m->x + m->vel_x * time * (hand ? 1.0f : KICK_LEAD), 4.0f, GAME_PITCH_LENGTH - 4.0f);
        z = clampf(m->z + m->vel_z * time * (hand ? 1.0f : KICK_LEAD), 4.0f, GAME_PITCH_WIDTH - 4.0f);
        mg = game_distance_to_goal(team, x, z);
        in = mg < 33.0f;
        if (hand && d < nd && nearest_defender_distance(game, team, x, z) > HAND_SPACE && pass_lane(game, team, hx, hz, x, z) > 1.1f) {
            near = player; nd = d; nx = x; nz = z;
        }
        if (in && !look_in) continue;
        if (!in && (mg < 38.0f || mg > goal + 14.0f)) continue;
        space = nearest_defender_distance(game, team, x, z);
        lane = hand ? pass_lane(game, team, hx, hz, x, z) : kick_lane(game, team, kx, kz, x, z, d) - 1.2f;
        if (space < (in ? 5.0f - 1.8f * eager : 2.6f) || lane < (in ? 2.8f - 0.6f * eager : hand ? 1.3f + d * 0.05f : 2.2f)) continue;
        if (!hand && kick_missed_by(game, team, kx, kz, x, z, d) <= KICK_SAFE) continue;
        score = fminf(space, 7.0f) + fminf(lane, 4.0f) - d * 0.08f + (d <= HAND_NEAR ? 3.0f : 0.0f) + (hand ? 0.0f : beside ? -3.0f : ARC_KICK_LIKED);
        if (looked && d < 10.0f && pressure > ARC_STOPPED) score -= 5.0f;        /* he had time to look: across to somebody, not to the man beside him */
        if (in) score += 6.0f;
        else {
            if (!move_it) continue;
            if ((arc_angle(team, x, z) - here) * (float)game->arc_side > 0.05f) score += 3.0f;
            if (mg > goal + 6.0f) score += (pressure < ARC_STOPPED || carrier->held_time > 0.0f) && space > ARC_OUT_ROOM && game->arc_time - game->arc_looked >= ARC_LOOK_AGAIN ? 3.5f : -2.5f;      /* stopped: back out to the man on his own */
        }
        if (score > best) {
            best = score; who = player; by_hand = hand; inside = in;
            bx = x; bz = z;
            bd = sqrtf(distance_squared(hand ? hx : kx, hand ? hz : kz, x, z));
        }
    }
    if (who >= 0 && !by_hand && near >= 0 && !looked) {        /* not a kick over the head of a free man */
        who = near; by_hand = 1; inside = 0; bx = nx; bz = nz;
        bd = sqrtf(distance_squared(hx, hz, nx, nz));
    }
    if (who < 0 || t < (inside ? 0.7f : pressure < 1.6f ? CARRY_PRESSED_TIME : CARRY_MIN_TIME)) return 0;
    if (!inside) game->arc_side = arc_angle(team, bx, bz) > here ? 1 : -1;
    {
        float speed = by_hand ? HANDPASS_SPEED + bd * 0.45f : kick_pass_speed(bd);
        set_ai_intent(game, carrier, by_hand ? GAME_AI_HANDPASS : GAME_AI_KICKPASS,
                      inside ? "in to the runner" : "around the arc");
        cpu_release_toward_team_player(game, team, game->ball_player, bx, bz, speed,
                                       by_hand ? lift_for(bd, speed, 0.6f, 1.25f) : lift_for(bd, speed, 0.28f, KICK_CHEST),
                                       by_hand ? GAME_EVENT_HANDPASSED : GAME_EVENT_KICKED, who);
        if (inside) carrier->give_and_go_time = 1.6f;
    }
    return 1;
}

/* Held up (GAA-1102): he slows, turns his body between ball and tackler and looks for a man. With no pass
 * on before the others are in, it comes loose, goes to ground or is whistled. Returns 1 while he is held. */
#define SCRAMBLE_FROM 12.0f          /* metres: how far the nearest two on each side come from */
#define SCRAMBLE_ROUND 0.62f        /* metres they stand off the ball */
#define SCRAMBLE_RUN 6.0f
/* A ball on the grass: the man over it turns his back to them, spreads himself round it and gets his toe under it. */
#define SHIELD_LIFTS 0.75f          /* he comes up with it */
#define SHIELD_POKED 0.10f          /* a boot gets past him to it */
#define SHIELD_PUSHED 0.08f         /* the man at his back pushes him, or puts both arms round him: a free. The rest is a hand on it on the grass */
#define SHIELD_KNOWN 0.36f          /* seconds before the end that it is settled, so that a push is seen before the whistle */
#define SHIELD_STAND 0.36f          /* metres his feet are off the ball */
#define SHIELD_BACK 0.60f           /* and the man at his back is behind him */
#define SHIELD_RING 1.10f           /* the rest of them are this far from it */
#define SHIELD_TURNS 2.6f           /* radians a second he can come round to keep his back to them */
/* A man who has gone down with it in his arms. */
#define DOWN_UP_WITH_IT 0.60f       /* it comes out to somebody's feet */
#define DOWN_BREAKS 0.20f           /* it squirts away; otherwise the whistle */

static void begin_scramble(GameState *game, int team, float x, float z, float seconds)
{
    game->ball_team = game->ball_player = -1;
    game->steps_carried = 0;
    game->ball.x = x;
    game->ball.z = z;
    game->ball.velocity_x = game->ball.velocity_z = game->ball.velocity_y = 0.0f;
    game->ball.curve = 0.0f;
    game->ball.in_flight = 0;
    game->from_kickout = 0;
    game->scramble_time = seconds;
    game->scramble_team = team;
    game->scramble_held = 0;
    game->scramble_shield = game->scramble_rival = game->scramble_pushed = 0;
    game->scramble_roll = 0.0f;
    game->scramble_winner = 0;
    game->pickup_delay = seconds + 0.1f;
}

/* Two from each side get down round the ball. It ends with a man coming up with it, the ball breaking out
 * to the side, or the whistle when nobody can. */
/* The man over it: picked once, and he keeps between it and the nearest of them. */
static void shield_it(GameState *game, float delta_time)
{
    int team = game->scramble_team, i, near = -1;
    float best = SCRAMBLE_FROM * SCRAMBLE_FROM, fx, fz, d, turn, c, s, wx, wz, sp;
    GamePlayer *p = game->scramble_shield ? &game->players[team][game->scramble_shield - 1] : NULL;
    if (!p || p->off || player_busy(p) || human_controls(game, team, game->scramble_shield - 1) ||
        distance_squared(p->x, p->z, game->ball.x, game->ball.z) > 2.5f * 2.5f) {
        game->scramble_shield = 0;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *m = &game->players[team][i];
            d = distance_squared(m->x, m->z, game->ball.x, game->ball.z);
            if (m->off || player_busy(m) || human_controls(game, team, i) || d >= best) continue;
            best = d;
            near = i;
        }
        if (near < 0) return;
        game->scramble_shield = 1 + near;
        p = &game->players[team][near];
    }
    best = 4.0f * 4.0f;
    near = -1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[1 - team][i];
        d = distance_squared(o->x, o->z, p->x, p->z) * (game->scramble_rival == i + 1 ? 0.2f : 1.0f);     /* the man who is on him stays on him */
        if (o->off || player_busy(o) || d >= best) continue;
        best = d;
        near = i;
    }
    game->scramble_rival = near + 1;
    fx = p->facing_x; fz = p->facing_z;
    d = sqrtf(fx * fx + fz * fz);
    if (d < 0.05f) { fx = 1.0f; fz = 0.0f; } else { fx /= d; fz /= d; }
    if (near >= 0) {
        float ax = game->ball.x - game->players[1 - team][near].x, az = game->ball.z - game->players[1 - team][near].z;
        turn = fx * az - fz * ax;
        c = fx * ax + fz * az;
        d = fmaxf(sqrtf(ax * ax + az * az), 0.05f);
        turn /= d; c /= d;
        s = SHIELD_TURNS * delta_time;
        s = turn > 0.0f ? (c > 0.0f ? fminf(s, turn) : s) : (c > 0.0f ? fmaxf(-s, turn) : -s);
        wx = fx - fz * s; wz = fz + fx * s;
        d = sqrtf(wx * wx + wz * wz);
        fx = wx / d; fz = wz / d;
    }
    p->facing_x = fx; p->facing_z = fz;
    wx = (game->ball.x - fx * SHIELD_STAND - p->x) * 9.0f;
    wz = (game->ball.z - fz * SHIELD_STAND - p->z) * 9.0f;
    sp = sqrtf(wx * wx + wz * wz);
    if (sp > 4.5f) { wx *= 4.5f / sp; wz *= 4.5f / sp; sp = 4.5f; }
    p->x = clampf(p->last_x + wx * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    p->z = clampf(p->last_z + wz * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    p->movement = clampf(sp / AI_SPEED, 0.0f, 1.0f);
}

static void update_scramble(GameState *game, float delta_time)
{
    int in[4], team[4], n = 0, near[2] = { 0, 0 }, t, i, k;
    if (game->scramble_time <= 0.0f) {
        if (game->scramble_winner && (game->ball_team >= 0 || game->pickup_team >= 0 || game->restart_pending ||
                                      (game->scramble_time -= delta_time) < -1.2f)) {
            game->scramble_winner = 0;
            game->scramble_time = 0.0f;
        }
        return;
    }
    if (game->restart_pending || game->ball_team >= 0) { game->scramble_time = 0.0f; game->scramble_winner = 0; return; }
    if (game->scramble_time > SHIELD_KNOWN) { game->scramble_roll = 0.0f; game->scramble_pushed = 0; }
    game->ball.height = fmaxf(GAME_BALL_REST, game->ball.height - 3.0f * delta_time);   /* down with him */
    for (t = 0; t < 2; t++) {
        int taken = -1;
        for (k = 0; k < 2; k++) {
            float best = SCRAMBLE_FROM * SCRAMBLE_FROM;
            int who = -1;
            for (i = 1; i < GAME_TEAM_SIZE; i++) {
                const GamePlayer *p = &game->players[t][i];
                float d = distance_squared(p->x, p->z, game->ball.x, game->ball.z);
                if (p->off || i == taken || player_busy(p) || human_controls(game, t, i) || d >= best) continue;
                best = d;
                who = i;
            }
            if (who < 0) break;
            taken = who;
            in[n] = who;
            team[n++] = t;
            near[t] += best < SCRAMBLE_NEAR * SCRAMBLE_NEAR;
        }
    }
    if (!game->scramble_held) shield_it(game, delta_time);
    if (game->scramble_time <= SHIELD_KNOWN && game->scramble_roll == 0.0f) {
        const GamePlayer *a = &game->players[game->scramble_team][game->scramble_shield > 0 ? game->scramble_shield - 1 : 0];
        const GamePlayer *b = &game->players[1 - game->scramble_team][game->scramble_rival > 0 ? game->scramble_rival - 1 : 0];
        float roll = frand01(game);
        game->scramble_roll = 1.0f + roll;
        game->scramble_pushed = !game->scramble_held && game->scramble_shield > 0 && game->scramble_rival > 0 &&
                                roll >= SHIELD_LIFTS + SHIELD_POKED && roll < SHIELD_LIFTS + SHIELD_POKED + SHIELD_PUSHED &&
                                distance_squared(a->x, a->z, b->x, b->z) < 1.3f * 1.3f;
    }
    for (k = 0; k < n; k++) {
        GamePlayer *p = &game->players[team[k]][in[k]];
        float room = game->scramble_held ? 0.75f : 0.95f, push = game->scramble_held ? 6.0f : 11.0f;
        int back = !game->scramble_held && game->scramble_shield && team[k] == 1 - game->scramble_team && in[k] + 1 == game->scramble_rival;
        float round = game->scramble_held ? SCRAMBLE_ROUND : SHIELD_RING;
        float bx = p->x - game->ball.x, bz = p->z - game->ball.z, d = fmaxf(sqrtf(bx * bx + bz * bz), 0.05f), sp;
        float wx = (game->ball.x + bx / d * round - p->x) * 5.0f, wz = (game->ball.z + bz / d * round - p->z) * 5.0f;
        if (!game->scramble_held && team[k] == game->scramble_team && in[k] + 1 == game->scramble_shield) continue;     /* shield_it() has him */
        if (back) {
            const GamePlayer *s = &game->players[game->scramble_team][game->scramble_shield - 1];
            float side = (p->x - s->x) * s->facing_z - (p->z - s->z) * s->facing_x >= 0.0f ? 0.18f : -0.18f;
            wx = (s->x - s->facing_x * SHIELD_BACK + s->facing_z * side - p->x) * 5.0f;
            wz = (s->z - s->facing_z * SHIELD_BACK - s->facing_x * side - p->z) * 5.0f;
            if (bx * s->facing_x + bz * s->facing_z > -0.30f) {     /* from in front he has to go round him, not over the ball */
                side = side > 0.0f ? 1.15f : -1.15f;
                wx = (game->ball.x + s->facing_z * side - s->facing_x * 0.55f - p->x) * 5.0f;
                wz = (game->ball.z - s->facing_x * side - s->facing_z * 0.55f - p->z) * 5.0f;
            }
        }
        else if (!game->scramble_held && game->scramble_shield) {      /* nobody goes through the man bent over it: round to one side of him */
            const GamePlayer *s = &game->players[game->scramble_team][game->scramble_shield - 1];
            float behind = -(bx * s->facing_x + bz * s->facing_z) / d, side = bx * s->facing_z - bz * s->facing_x >= 0.0f ? 1.0f : -1.0f;
            if (behind > 0.35f) {
                wx = (game->ball.x + (s->facing_z * side * 0.95f - s->facing_x * 0.30f) * round - p->x) * 5.0f;
                wz = (game->ball.z + (-s->facing_x * side * 0.95f - s->facing_z * 0.30f) * round - p->z) * 5.0f;
            }
        }
        sp = sqrtf(wx * wx + wz * wz);
        if (!game->scramble_held && sp > sqrtf(1.6f * sp) + 0.3f) {      /* he can pull up in the ground he has left */
            float slow = (sqrtf(1.6f * sp) + 0.3f) / sp;
            wx *= slow; wz *= slow;
        }
        for (t = 0; t < 2; t++)
            for (i = 0; i < GAME_TEAM_SIZE; i++) {      /* shoulder room */
                const GamePlayer *o = &game->players[t][i];
                float ox = p->x - o->x, oz = p->z - o->z, od = sqrtf(ox * ox + oz * oz);
                if (o == p || o->off || od < 0.01f) continue;
                if (od > (back ? 0.55f : room)) continue;       /* the others make room for the man who is on him */
                wx += ox / od * (room - od) * push;
                wz += oz / od * (room - od) * push;
            }
        sp = sqrtf(wx * wx + wz * wz);
        if (sp > SCRAMBLE_RUN) { wx *= SCRAMBLE_RUN / sp; wz *= SCRAMBLE_RUN / sp; sp = SCRAMBLE_RUN; }
        p->x = clampf(p->last_x + wx * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        p->z = clampf(p->last_z + wz * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        p->movement = clampf(sp / AI_SPEED, 0.0f, 1.0f);
        if (d < 2.0f) { p->facing_x = -bx / d; p->facing_z = -bz / d; }
    }
    /* with only the two of them there he holds him off a little longer, and the others get to it */
    game->scramble_time -= delta_time * (!game->scramble_held && near[0] + near[1] < 3 && game->scramble_time > SHIELD_KNOWN && game->scramble_time < 0.8f ? 0.4f : 1.0f);
    if (game->scramble_time > 0.0f) { game->pickup_delay = fmaxf(game->pickup_delay, game->scramble_time + 0.1f); return; }
    game->scramble_time = 0.0f;
    {
        float roll = game->scramble_roll - 1.0f;
        int had = game->scramble_team, all = near[0] + near[1], held = game->scramble_held != 0;
        int rival = game->scramble_rival - 1, over = game->scramble_shield - 1;
        float lifts = held ? DOWN_UP_WITH_IT : SHIELD_LIFTS, breaks = lifts + (held ? DOWN_BREAKS : SHIELD_POKED);
        if (roll < lifts && all > 0) {
            int keeps = !held || frand01(game) * (float)all < (float)near[had];
            game->scramble_winner = 1 + (keeps ? had : 1 - had);
            game->pickup_delay = 0.0f;
        } else if (roll < breaks || !near[1 - had]) {
            float dx = 1.0f, dz = 0.0f, d;
            if (n > 0) {        /* out past the shoulder of the nearest man, away from the crowd */
                const GamePlayer *p = &game->players[team[0]][in[0]];
                float bx = p->x - game->ball.x, bz = p->z - game->ball.z;
                d = fmaxf(sqrtf(bx * bx + bz * bz), 0.05f);
                dx = -bz / d * 0.8f - bx / d * 0.6f;
                dz = bx / d * 0.8f - bz / d * 0.6f;
            }
            knock_ball_loose(game, 1 - had, dx, dz, 3.8f, 1.6f);
        } else if (held) {
            if (near[1 - had] >= 2) award_free(game, 1 - had, game->ball.x, game->ball.z, GAME_EVENT_FREE);       /* lying on the ball (4.4) */
            else award_free(game, had, game->ball.x, game->ball.z, GAME_EVENT_PUSHED);     /* one man, and he brought him down */
        } else if (game->scramble_pushed && rival >= 0 && over >= 0) {
            GamePlayer *o = &game->players[had][over];
            o->stumble_time = 0.5f;
            shove(o, o->facing_x, o->facing_z, 2.0f);
            commit_foul(game, 1 - had, rival, over, GAME_FOUL_TECHNICAL, game->ball.x, game->ball.z, GAME_EVENT_PUSHED);      /* 5.5, 5.8 */
        }
        else {                      /* down on the grass, and one of them puts a hand to it (4.5) */
            int who = (int)(frand01(game) * (float)n);
            if (who >= n) who = n - 1;
            for (k = 0; k < n; k++, who = (who + 1) % n) {
                const GamePlayer *p = &game->players[team[who]][in[who]];
                if (distance_squared(p->x, p->z, game->ball.x, game->ball.z) < SCRAMBLE_NEAR * SCRAMBLE_NEAR &&
                    !game_hand_on_ground_ball_allowed(game, team[who], in[who])) break;
            }
            if (k == n) { game->scramble_winner = 1 + had; game->pickup_delay = 0.0f; return; }
            game->ground_hand_team = team[who];
            game->ground_hand_player = in[who];
            award_free(game, 1 - team[who], game->ball.x, game->ball.z, GAME_EVENT_GROUND_HAND);
        }
    }
}

/* Somebody coming in at the far post with nobody goal-side near him: up and across to him. Returns 1 when it has gone. */
static int put_it_across(GameState *game, int team, float hx, float hz)
{
    float mid = GAME_PITCH_WIDTH * 0.5f, gx = goal_x_of(team), dir = team == 0 ? 1.0f : -1.0f, best = CROSS_CLEAR, bx = 0.0f, bz = 0.0f, bd = 0.0f, speed;
    GamePlayer *from = &game->players[team][game->ball_player];
    int player, who = -1;
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *m = &game->players[team][player];
        float x, z, d, time, space;
        if (m->off || player == game->ball_player || player_busy(m) || game_in_small_rectangle(1 - team, m->x, m->z)) continue;    /* not a square ball */
        x = gx - dir * clampf((gx - m->x - m->vel_x * 0.6f) * dir, 5.4f, 7.0f);
        z = mid + clampf(m->z + m->vel_z * 0.6f - mid, -3.2f, 3.2f);
        d = sqrtf(distance_squared(hx, hz, x, z));
        time = game_action_contact(GAME_ACT_HANDPASS) + d / cross_speed(d);
        if (d < 5.0f || d > CROSS_LONGEST || sqrtf(distance_squared(m->x + m->vel_x * 0.2f, m->z + m->vel_z * 0.2f, x, z)) > 5.5f * time) continue;
        space = nearest_defender_distance(game, team, x, z);
        if (space > best) { best = space; who = player; bx = x; bz = z; bd = d; }
    }
    if (who < 0) return 0;
    speed = cross_speed(bd);
    set_ai_intent(game, from, GAME_AI_HANDPASS, "across to the far post to be palmed in");
    cpu_release_toward_team_player(game, team, game->ball_player, bx, bz, speed, lift_for(bd, speed, 0.6f, CROSS_UP), GAME_EVENT_HANDPASSED, who);
    if (from->action == GAME_ACT_HANDPASS && from->pass_to == who + 1) from->pass_up = 1;      /* unless he was pulled for steps as he struck it */
    return 1;
}

static int held_carrier(GameState *game, int team, GamePlayer *carrier, float dir, float pressure, float delta_time)
{
    int def = 1 - team, i, ring = 0, nearest = -1;
    float best = 1.0e9f, now = player_speed_now(carrier), step, ux, uz, away_x = -dir, away_z = 0.0f, d;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *m = &game->players[def][i];
        float d2 = distance_squared(m->x, m->z, carrier->x, carrier->z);
        if (m->off) continue;
        if (d2 < HELD_RING * HELD_RING) ring++;
        if (d2 < best) { best = d2; nearest = i; }
    }
    carrier->held_time -= delta_time;
    if (nearest < 0 || best > 3.0f * 3.0f) { carrier->held_time = 0.0f; return 0; }     /* they let him go */
    d = fmaxf(sqrtf(best), 0.05f);
    away_x = (carrier->x - game->players[def][nearest].x) / d;
    away_z = (carrier->z - game->players[def][nearest].z) / d;
    if (carrier->held_time < HELD_TIME - HELD_GATHER && frand01(game) < HELD_LOOK * (ring > 1 ? 0.5f : 1.0f) * delta_time &&
        cpu_carrier_pass(game, team, fmaxf(game->team_possession_time[team], 0.9f), pressure, dir, 0)) {
        carrier->held_time = 0.0f;
        return 1;
    }
    if (carrier->held_time <= 0.0f || (ring >= 2 && carrier->held_time < HELD_TIME - 1.2f && frand01(game) < HELD_DRAGGED * delta_time)) {
        float roll = carrier->held_time > 0.0f ? 0.0f : frand01(game);
        carrier->held_time = 0.0f;
        if (ring < 2 || roll > HELD_PULLED) return 0;                     /* he wriggles out */
        if (carrier->tactical_observation.decision_count == 0)
            tactical_observe_hold_owner(&carrier->tactical_observation, game->tactical_tick, "held_carrier",
                                        "stopped where he is: the hold ends here", TACTICAL_OWNER_CARRIER);
        if (roll < HELD_DOWN) {                                     /* down he goes, on top of it */
            begin_action(carrier, GAME_ACT_FALL);
            begin_scramble(game, team, carrier->x + carrier->facing_x * 0.35f, carrier->z + carrier->facing_z * 0.35f,
                           1.5f + 0.9f * frand01(game));
            game->scramble_held = 1 + (int)(carrier - game->players[team]);      /* in his arms */
            game->event_team = def;
            set_event(game, GAME_EVENT_TACKLE);
        } else if (roll < HELD_TOO_LONG)                            /* they are all round him and he hangs on to it (4.1) */
            award_free(game, def, carrier->x, carrier->z, GAME_EVENT_OVERHELD);
        else                                                        /* pulled down */
            commit_foul(game, def, nearest, game->ball_player, GAME_FOUL_TECHNICAL, carrier->x, carrier->z,
                        GAME_EVENT_FOUL_TACKLE);
        return 1;
    }
    step = fmaxf(now - HELD_BRAKE * delta_time, HELD_SPEED);
    if (now > 1.6f) { ux = carrier->vel_x / now; uz = carrier->vel_z / now; }
    else { ux = away_x; uz = away_z; }
    /* body between them: he turns from the tackler as he slows */
    carrier->facing_x += (away_x - carrier->facing_x) * fminf(6.0f * delta_time, 1.0f);
    carrier->facing_z += (away_z - carrier->facing_z) * fminf(6.0f * delta_time, 1.0f);
    d = sqrtf(carrier->facing_x * carrier->facing_x + carrier->facing_z * carrier->facing_z);
    if (d > 0.05f) { carrier->facing_x /= d; carrier->facing_z /= d; }
    carrier->x = clampf(carrier->x + ux * step * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    carrier->z = clampf(carrier->z + uz * step * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    carrier->movement = clampf(step / PLAYER_SPEED, 0.0f, 1.0f);
    tactical_observe_target(&carrier->tactical_observation, game->tactical_tick,
                            carrier->x + ux, carrier->z + uz, -1, -1);
    set_ai_intent(game, carrier, GAME_AI_CARRY_ADVANCE, "held up: shield it and look for a man");
    return 1;
}

/* Somebody is running at his shoulder, flat out and the same way: is it on to stop and let him go by? */
static int stop_is_on(const GameState *game, int team, const GamePlayer *c, int *man, float *side)
{
    float sp = player_speed_now(c), near = 2.4f;
    int i;
    *man = -1;
    if (sp < STOP_PACE || c->stop_time != 0.0f || c->stumble_time > 0.0f || c->shoulder_time > 0.0f || !hands_free(c) ||
        game->steps_carried > 2 || c->action != GAME_ACT_NONE) return 0;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float dx = d->x - c->x, dz = d->z - c->z, away = am_hypotf(dx, dz), along, across, ds = player_speed_now(d);
        if (d->off || away > 4.0f) continue;
        along = (dx * c->vel_x + dz * c->vel_z) / sp;
        across = (dz * c->vel_x - dx * c->vel_z) / sp;
        if (along > 0.9f && fabsf(across) < 2.5f) return 0;         /* somebody in front: he would stop into him */
        if (away >= near || away < 0.65f || along < -2.0f || fabsf(across) < 0.35f || ds < 0.85f * STOP_PACE ||
            d->vel_x * c->vel_x + d->vel_z * c->vel_z < 0.85f * ds * sp || player_busy(d)) continue;
        near = away;
        *man = i;
        *side = across > 0.0f ? 1.0f : -1.0f;
    }
    return *man >= 0;
}

/* A person's: away from the nearest man running with him, or the way the stick points if there is nobody. */
static int stop_side(const GameState *game, int team, const GamePlayer *c, float move_x, float move_z, float *side)
{
    float near = 2.8f, cross = c->vel_x * move_z - c->vel_z * move_x;
    int i, man = -1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float dx = d->x - c->x, dz = d->z - c->z, away = am_hypotf(dx, dz);
        if (d->off || away >= near || d->vel_x * c->vel_x + d->vel_z * c->vel_z <= 0.0f || player_speed_now(d) < 3.0f) continue;
        near = away;
        man = i;
        *side = dz * c->vel_x - dx * c->vel_z > 0.0f ? 1.0f : -1.0f;
    }
    if (man < 0) *side = cross > 0.0f ? -1.0f : 1.0f;
    return man;
}

static void start_stop(GameState *game, int team, GamePlayer *c, int man, float side)
{
    GamePlayer *d = man >= 0 ? &game->players[1 - team][man] : NULL;
    float sp = player_speed_now(c), ux = c->vel_x / sp, uz = c->vel_z / sp, turn = STOP_ROUND, ox, oz, cs = am_cosf(turn), sn = am_sinf(turn) * -side;
    ox = ux * cs - uz * sn;         /* round the side the man is not on */
    oz = ux * sn + uz * cs;
    c->stop_time = 1e-4f;
    c->stop_in_x = ux; c->stop_in_z = uz;
    c->stop_out_x = ox; c->stop_out_z = oz;
    c->stop_at_x = c->x + ux * 0.5f * sp * STOP_BRAKES;
    c->stop_at_z = c->z + uz * 0.5f * sp * STOP_BRAKES;
    if (d && frand01(game) < STOP_SELLS) {
        d->sold_time = STOP_SOLD;
        d->tackle_cooldown = fmaxf(d->tackle_cooldown, STOP_SOLD + 0.25f);
    }
}

/* He is in the middle of it. Nothing else until he is out the other side. */
static void carry_stop(GameState *game, GamePlayer *c, float delta_time)
{
    float t = (c->stop_time += delta_time), sp = player_speed_now(c), dx = c->stop_in_x, dz = c->stop_in_z, step, raw_x, raw_z;
    if (t < STOP_BRAKES) {
        float left = (c->stop_at_x - c->x) * dx + (c->stop_at_z - c->z) * dz;
        step = clampf(2.0f * left / fmaxf(STOP_BRAKES - t + delta_time, delta_time) , 0.0f, sp);
    } else {
        float u = clampf((t - STOP_BRAKES) / STOP_TURNS, 0.0f, 1.0f), a = (dx * c->stop_out_z - dz * c->stop_out_x < 0.0f ? -STOP_ROUND : STOP_ROUND) * u * u * (3.0f - 2.0f * u);
        float cs = am_cosf(a), sn = am_sinf(a);
        dx = c->stop_in_x * cs - c->stop_in_z * sn;
        dz = c->stop_in_x * sn + c->stop_in_z * cs;
        step = t < STOP_BRAKES + 0.5f * STOP_TURNS ? 0.5f : fminf(sp + 9.5f * delta_time, 5.5f);
    }
    c->facing_x = dx; c->facing_z = dz;
    raw_x = c->x + dx * step * delta_time; raw_z = c->z + dz * step * delta_time;
    c->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    c->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    c->movement = clampf(step / PLAYER_SPEED, 0.0f, 1.0f);
    tactical_observe_boundary_clamp(&c->tactical_observation, raw_x, raw_z, c->x, c->z);
    tactical_observe_target(&c->tactical_observation, game->tactical_tick, c->x + c->stop_out_x * 3.0f, c->z + c->stop_out_z * 3.0f, -1, -1);
    set_ai_intent(game, c, GAME_AI_CARRY_SOLO_OR_BOUNCE, "stops dead to let his man go by, and turns back");
    if (t >= STOP_ALL) c->stop_time = -STOP_REST;
}

static void update_cpu_carrier_team(GameState *game, int team, float delta_time)
{
    GamePlayer *carrier = &game->players[team][game->ball_player];
    int player;
    int receiver = -1;
    float best_receiver_score = -1000000.0f;
    float target_goal_x = goal_x_of(team);
    float dir = team == 0 ? 1.0f : -1.0f;
    float goal_distance = game_distance_to_goal(team, carrier->x, carrier->z);
    float goal_offset = fabsf(carrier->z - GAME_PITCH_WIDTH * 0.5f);
    float pressure = nearest_defender_distance(game, team, carrier->x, carrier->z);
    float t = game->tactical_ai ? game->team_possession_time[team] : game->cpu_possession_time;
    float kick_x, kick_z, hand_x, hand_z, kick_distance;
    int can_kick, running_at_them;

    if (player_busy(carrier)) {
        /* The candidate loop recorded the authoritative action hold. */
        return;
    }
    if (game->restart_pending) {
        /* This exact branch holds the carrier; do not replace an earlier
         * restart release or kickout-shape decision with a second owner. */
        if (carrier->tactical_observation.decision_count == 0)
            tactical_observe_hold_owner(&carrier->tactical_observation, game->tactical_tick,
                                        "restart_carrier_hold",
                                        "restart pending; CPU carrier planner holds position",
                                        TACTICAL_OWNER_RESTART);
        return;
    }

    if (game->tactical_ai && carrier->held_time > 0.0f &&
        held_carrier(game, team, carrier, dir, pressure, delta_time)) return;
    if (game->tactical_ai && carrier->stop_time > 0.0f) { carry_stop(game, carrier, delta_time); return; }
    if (game->tactical_ai) {
        int man = man_to_push(game, team, game->ball_player, 0);
        if (man >= 0 && frand01(game) < PUSH_KEEN * delta_time) start_push(carrier, man);
    }
    if (game->tactical_ai && goal_distance > 16.0f) {
        float side = 1.0f;
        int man;
        if (stop_is_on(game, team, carrier, &man, &side) && frand01(game) < STOP_KEEN * delta_time) {
            float out = side * (carrier->vel_x > 0.0f ? -1.0f : 1.0f);      /* not out over the sideline */
            if (carrier->z + out * 7.0f > 2.0f && carrier->z + out * 7.0f < GAME_PITCH_WIDTH - 2.0f) {
                start_stop(game, team, carrier, man, side);
                carry_stop(game, carrier, delta_time);
                return;
            }
        }
    }

    /* The run goes on through the wind-up, so aim and weight every release from where the
     * ball will leave. A kick takes up to two more steps: solo first if they are not there. */
    release_point(carrier, GAME_ACT_KICK, &kick_x, &kick_z);
    release_point(carrier, GAME_ACT_HANDPASS, &hand_x, &hand_z);
    kick_distance = game_distance_to_goal(team, kick_x, kick_z);
    can_kick = game->steps_carried <= GAME_CARRY_STEPS - 2;
    running_at_them = game->tactical_ai && game->counter_on && game->poss_team == team;

    if (game->tactical_ai && t > 0.35f && goal_distance <= CROSS_FROM && goal_offset >= CROSS_WIDE &&
        frand01(game) < CROSS_SEEN * delta_time && put_it_across(game, team, hand_x, hand_z)) return;
    if (game->tactical_ai) {
        /* 1. Fisted 1-pointer inside 15m when angled or tight */
        if (t > 0.35f && goal_distance <= 15.0f && goal_offset >= 5.2f && goal_offset <= 12.5f) {
            float speed = 13.0f + goal_distance * 0.35f;
            float target_z = GAME_PITCH_WIDTH * 0.5f +
                             gaa_lateral_offset(team, (frand01(game) - 0.5f) * 2.2f * cpu_tune(game, team)->error);
            set_ai_intent(game, carrier, GAME_AI_SHOOT, "fist point inside 13m line");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, target_z,
                                    speed, lift_for(game_distance_to_goal(team, hand_x, hand_z), speed, 1.1f, 3.8f),
                                    GAME_EVENT_HANDPASSED);
            return;
        }
        /* 2. Goal or close-range point inside 35m. With a clear run at goal he takes it further in. */
        if (t > 0.35f && can_kick && goal_distance <= 35.0f && goal_offset <= 20.0f &&
            (running_at_them || goal_distance < WAIT_IN || game->poss_time > WAIT_TIME || pressure > WAIT_ROOM) &&
            (goal_distance <= (running_at_them ? COUNTER_IN : 24.0f) || (pressure < (running_at_them ? 2.4f : 4.5f)) ||
             (!running_at_them && t > game->carry_budget)) &&
            /* the way to goal is open: on he goes, for the goal */
            !(goal_offset < 13.0f && goal_distance > 18.0f && pressure > 2.0f &&
              gap_to_goal(game, team, carrier->x, carrier->z, 1.6f) > GOAL_ON)) {
            int go_for_goal = goal_distance <= GOAL_NEAR && goal_offset < 10.0f && pressure > GOAL_ROOM;
            float speed = go_for_goal ? 28.5f : 26.0f;
            float raw_z = go_for_goal ? (frand01(game) < 0.5f ? -1.8f : 1.8f) * cpu_tune(game, team)->error
                                       : (frand01(game) - 0.5f) * shot_spread(kick_distance, pressure) * cpu_tune(game, team)->error;
            float target_z = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(team, raw_z);
            float lift = lift_for(kick_distance, speed, 1.0f, go_for_goal ? 1.3f : 4.2f);
            set_ai_intent(game, carrier, GAME_AI_SHOOT, go_for_goal ? "shoot for goal" : "take point shot");
            if (go_for_goal) cpu_release_toward_team(game, team, game->ball_player, target_goal_x, target_z, speed, lift, GAME_EVENT_KICKED);
            else cpu_kick_at_posts(game, team, game->ball_player, target_z, speed, lift, 0);
            return;
        }
        if (having_a_look(game, team)) { /* not yet */ }
        else if (working_arc(game, team) && game->arc_drive <= 0.0f) {
            float gap = gap_to_goal(game, team, carrier->x, carrier->z, 2.2f);
            float eager = clampf(game->arc_time / ARC_PATIENCE, 0.0f, 1.0f);
            int open = game->arc_time < 0.8f && pressure > 2.4f && defender_ahead(game, team, carrier) > 6.0f &&
                       gap_to_goal(game, team, carrier->x, carrier->z, 5.0f) > ARC_OPEN;
            /* Openings come and go: he sees some of them, and more of them the longer it goes on. */
            int look_in = frand01(game) < delta_time * (0.18f + 0.70f * eager);
            /* a clear sight of the posts, running on to it */
            if (t > 0.8f && can_kick && kick_distance >= GAME_SCORING_ARC + 0.3f && goal_distance <= 47.0f && goal_offset <= 24.0f &&
                pressure > 4.2f - 1.8f * eager && gap > 8.0f - 5.0f * eager &&
                frand01(game) < delta_time * (0.07f + 0.25f * eager)) {
                float speed = 29.5f;
                float spread = gaa_lateral_offset(team, (frand01(game) - 0.5f) * shot_spread(kick_distance, pressure) * ARC_WIDER);
                set_ai_intent(game, carrier, GAME_AI_SHOOT, "clear chance: two-pointer from the arc");
                cpu_kick_at_posts(game, team, game->ball_player, GAME_PITCH_WIDTH * 0.5f + spread, speed, lift_for(kick_distance, speed, 1.0f, 4.9f), 0);
                return;
            }
            /* a gap to run at */
            if (open) game->arc_drive = 2.2f;       /* nobody in front of him: straight on */
            else if (t > 0.6f && look_in && gap > 13.0f - 6.0f * eager && pressure > 2.4f) game->arc_drive = 2.2f;
            else if (arc_pass(game, team, t, pressure, can_kick, look_in)) return;
        }
        /* 3. Deliberate 40m 2-point arc shot when blocked inside or open outside arc */
        else if (t > 0.40f && can_kick && goal_distance >= GAME_SCORING_ARC + 0.6f && goal_distance <= 48.0f &&
            goal_offset <= 17.5f && (pressure > 2.8f || t > 0.65f)) {
            int inside_packed = nearest_defender_distance(game, team,
                                    target_goal_x - dir * 24.0f, GAME_PITCH_WIDTH * 0.5f) < 6.5f ||
                                game->tactical_shape[1 - team] == GAME_TACTIC_ZONAL_12;
            if ((!running_at_them && game->tactical_shape[1 - team] == GAME_TACTIC_ZONAL_12) ||   /* twelve back: over the top */
                frand01(game) < delta_time * (running_at_them ? 0.10f : inside_packed ? 0.35f : 0.21f)) {
                float speed = 29.5f;
                float spread = gaa_lateral_offset(team,
                    (frand01(game) - 0.5f) * shot_spread(kick_distance, pressure) * ARC_WIDER);
                set_ai_intent(game, carrier, GAME_AI_SHOOT, "attempt two-pointer outside 40m arc");
                cpu_kick_at_posts(game, team, game->ball_player, GAME_PITCH_WIDTH * 0.5f + spread, speed, lift_for(kick_distance, speed, 1.0f, 4.9f), 0);
                return;
            }
        }
    } else {
        if (t > 0.3f && goal_distance <= 36.0f && goal_offset <= 20.0f) {
            int go_for_goal = goal_distance <= 22.0f && goal_offset < 8.0f;
            float speed = go_for_goal ? 28.0f : 26.0f;
            float lift = lift_for(goal_distance, speed, 1.0f, go_for_goal ? 1.4f : 4.0f);
            set_ai_intent(game, carrier, GAME_AI_SHOOT, go_for_goal ? "shoot for goal" : "take point shot");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, GAME_PITCH_WIDTH * 0.5f,
                                    speed, lift, GAME_EVENT_KICKED);
            return;
        }
        if (t > 0.5f && goal_distance >= GAME_SCORING_ARC + 0.5f && goal_distance < 46.0f &&
            goal_offset < 16.0f && pressure > 4.5f && frand01(game) < delta_time * 1.5f) {
            float speed = 29.0f;   /* two-point attempt from outside the arc */
            set_ai_intent(game, carrier, GAME_AI_SHOOT, "attempt two-pointer outside 40m arc");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, GAME_PITCH_WIDTH * 0.5f,
                                    speed, lift_for(goal_distance, speed, 1.0f, 4.5f),
                                    GAME_EVENT_KICKED);
            return;
        }
    }

    if (game->tactical_ai && !(working_arc(game, team) && game->arc_drive <= 0.0f && pressure > 1.4f) &&
        cpu_carrier_pass(game, team, t, pressure, dir, can_kick)) return;

    if (!game->tactical_ai) for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[team][player].off) continue;
        GamePlayer *teammate = &game->players[team][player];
        float forward = (teammate->x - carrier->x) * dir;
        float distance = sqrtf(distance_squared(carrier->x, carrier->z,
                                                teammate->x, teammate->z));
        float space;
        float score;
        int short_outlet = (distance <= 13.0f && forward >= -3.5f);
        if (player == game->ball_player || player == 0 ||
            (!short_outlet && forward < 2.0f) ||
            forward > 38.0f || distance < 4.5f || distance > 42.0f)
            continue;
        space = nearest_defender_distance(game, team, teammate->x, teammate->z);
        if (short_outlet && forward < 0.0f && space <= pressure + 1.0f) continue;
        score = forward * 0.55f + space * 0.90f - distance * 0.14f +
                (short_outlet && space > 4.0f ? 7.5f : 0.0f);
        if (score > best_receiver_score) {
            best_receiver_score = score;
            receiver = player;
        }
    }

    {
        int hold_half = game->enforce_three_v_three &&
                        !game_can_cross_half(game, team, game->ball_player, carrier->x + dir * 2.0f);
        const float pass_delay = 0.25f;
        if (receiver >= 0 && t > pass_delay && (pressure < 5.0f || t > 1.4f || hold_half)) {
            GamePlayer *target = &game->players[team][receiver];
            float lead_x = target->x;
            float lead_z = target->z;
            float distance;
            int hand;
            float speed;
            distance = sqrtf(distance_squared(carrier->x, carrier->z, lead_x, lead_z));
            hand = distance <= 13.0f;
            speed = hand ? 8.0f + distance * 0.6f : 15.0f + distance * 0.3f;
            set_ai_intent(game, carrier, hand ? GAME_AI_HANDPASS : GAME_AI_KICKPASS,
                          hand ? "handpass to open support" : "kickpass forward into space");
            cpu_release_toward_team_player(game, team, game->ball_player, lead_x, lead_z, speed,
                                           lift_for(distance, speed, 1.1f, hand ? 1.3f : 1.8f),
                                           hand ? GAME_EVENT_HANDPASSED : GAME_EVENT_KICKED, receiver);
            return;
        }
        if (hold_half && (team == 0 ? carrier->x >= 66.5f : carrier->x <= 73.5f)) {
            carrier->movement *= 0.2f;
            tactical_observe_target(&carrier->tactical_observation, game->tactical_tick,
                                    carrier->x, carrier->z, -1, -1);
            set_ai_intent(game, carrier, GAME_AI_CARRY_HOLD_HALF, "hold own half for 3v3");
            return;
        }
    }

    {
        float target_z = GAME_PITCH_WIDTH * 0.5f +
                         (carrier->z - GAME_PITCH_WIDTH * 0.5f) * 0.35f;
        float dx = target_goal_x - carrier->x;
        float dz = target_z - carrier->z;
        float length = sqrtf(dx * dx + dz * dz);
        int around = working_arc(game, team) && game->arc_drive <= 0.0f;
        float pace = around ? having_a_look(game, team) ? ARC_LOOK_PACE : ARC_JOG : CPU_CARRY_SPEED;
        if (game->tactical_ai && !around && game->arc_drive <= 0.0f && goal_distance > ARC_BROKEN &&
            pressure > 4.5f && !counter_attack(game, team, goal_distance))
            pace = BUILD_UP_SPEED;
        if (around) {       /* jog round the arc, looking in */
            float tx, tz;
            arc_point(team, arc_angle(team, carrier->x, carrier->z) + (float)game->arc_side * 0.22f, ARC_RADIUS, &tx, &tz);
            dx = tx - carrier->x;
            dz = tz - carrier->z;
            length = sqrtf(dx * dx + dz * dz);
        }
        if (length > 0.001f) {
            float now = player_speed_now(carrier);
            float step = fminf(fmaxf(pace, now - CARRY_ACCEL * delta_time), fmaxf(now, 1.5f) + CARRY_ACCEL / cpu_tune(game, team)->reaction * delta_time) *
                         (carrier->stumble_time > 0.0f ? 0.90f : 1.0f) * delta_time;
            if (step > length) step = length;
            float raw_x, raw_z;
            dx /= length;
            dz /= length;
            if (game->tactical_ai) steer_past_defenders(game, team, carrier, &dx, &dz);
            if (now > 2.0f) {
                /* a running man bends his run; he does not turn on the spot */
                float turn = CARRY_TURN / cpu_tune(game, team)->reaction * delta_time;
                dx = carrier->vel_x / now + dx * turn;
                dz = carrier->vel_z / now + dz * turn;
                length = sqrtf(dx * dx + dz * dz);
                if (length < 0.05f) { dx = target_goal_x > carrier->x ? 1.0f : -1.0f; dz = 0.0f; length = 1.0f; }
                dx /= length;
                dz /= length;
            }
            carrier->facing_x = dx;
            carrier->facing_z = dz;
            raw_x = carrier->x + carrier->facing_x * step;
            raw_z = carrier->z + carrier->facing_z * step;
            carrier->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            carrier->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            tactical_observe_boundary_clamp(&carrier->tactical_observation,
                                            raw_x, raw_z, carrier->x, carrier->z);
            carrier->movement = step > 0.0f ? 1.0f : 0.0f;
            tactical_observe_target(&carrier->tactical_observation, game->tactical_tick,
                                    target_goal_x, target_z, -1, -1);
            /* Solo or bounce on the 4th step, before the 6th-step overcarry.
             * The toe-tap itself still counts a couple of steps, so this stays early.
             * One planner branch owns the carry waypoint and immediate transition;
             * record that composite decision once rather than filtering a second
             * callback or changing the action/step order. */
            /* A man who has just got it plays it off his foot or the ground within a stride or two (owner, 28 Dec), unless
             * somebody is on top of him. After that it is every fourth step. */
            int fresh = game->tactical_ai && carrier->held_time <= 0.0f && pressure > FIRST_TOUCH_ROOM &&
                        game->touched_by != 1 + team * GAME_TEAM_SIZE + game->ball_player;
            if (hands_free(carrier) && (game->steps_carried >= 3 || (fresh && game->steps_carried >= FIRST_TOUCH_STEPS))) {
                set_ai_intent(game, carrier, GAME_AI_CARRY_SOLO_OR_BOUNCE,
                              "carry toward scoring zone; solo/bounce to reset steps");
                /* The player still advanced this tick: retain the observed carry
                 * target instead of mislabelling the composite branch as a hold. */
                /* Mostly solos, as in a real match, with the odd hop mixed in. */
                if (!game->last_was_bounce && (!game->tactical_ai || ((game->rng >> 13) & 7u) < (unsigned)(fresh ? FIRST_BOUNCES : 2u)))
                    start_bounce(game, team, carrier);
                else start_solo(game, carrier);
            } else {
                set_ai_intent(game, carrier, GAME_AI_CARRY_ADVANCE, "carry toward scoring zone");
            }
            if (count_steps(game, step)) {
                award_free(game, 1 - team, carrier->x, carrier->z, GAME_EVENT_FOUR_STEPS);
                return;
            }
        }
    }
}

/* Could this player take a ball at chest height as he runs? */
static int human_near(const GameState *game, float metres)
{
    int t;
    for (t = 0; t < 2; t++) {
        const GamePlayer *p = &game->players[t][t == 0 ? game->selected_player : game->team_selected[1]];
        if (game->human_team[t] && distance_squared(p->x, p->z, game->ball.x, game->ball.z) < metres * metres) return 1;
    }
    return 0;
}

static int can_catch_in_stride(const GameState *game, int team, int player, int pickup_input)
{
    const GamePlayer *m = &game->players[team][player];
    float vx = game->ball.velocity_x - m->vel_x, vz = game->ball.velocity_z - m->vel_z;
    float limit = team == game->last_release_team ? 24.0f : 13.0f;  /* a pass to him, or a cut-out */
    if (game->restart_type == GAME_RESTART_THROW_IN || (game->from_kickout && !(game->tactical_ai && game->ball_bounced))) return 0;
    if (player_busy(m) || m->stumble_time > 0.0f) return 0;
    if (team == game->last_release_team && player == game->last_release_player) return 0;
    if (human_controls(game, team, player) && !pickup_input) return 0;
    /* it has left him behind: nobody plucks back a pass that is going away from him */
    if (game->tactical_ai && team != game->last_release_team &&
        (game->ball.x - m->x) * vx + (game->ball.z - m->z) * vz > 0.35f * sqrtf(vx * vx + vz * vz)) return 0;
    return vx * vx + vz * vz <= limit * limit;
}

static void update_ball(GameState *game, float delta_time, float release_flight_dt,
                        int pickup_input)
{
    float previous_x = game->ball.x;
    float previous_z = game->ball.z;
    float previous_height = game->ball.height;
    float previous_velocity_y = game->ball.velocity_y;
    int was_in_flight = game->ball.in_flight;
    float flight_dt = release_flight_dt >= 0.0f ? release_flight_dt : delta_time;
    if (game->ball_team < 0) game->touched_by = 0;

    if (restart_walking(game)) return;      /* dead on its spot until he gets there */

    if (game->pickup_team >= 0 && game->pickup_player >= 0) {
        GamePlayer *picker =
            &game->players[game->pickup_team][game->pickup_player];
        float progress;
        game->pickup_time -= delta_time;
        if (game->pickup_time < 0.0f) game->pickup_time = 0.0f;
        progress = 1.0f - game->pickup_time / PICKUP_ANIMATION_TIME;
        if (game->tactical_ai) {
            float up = clampf((PICKUP_ANIMATION_TIME - game->pickup_time - PICKUP_TOE) / (PICKUP_ANIMATION_TIME - PICKUP_TOE), 0.0f, 1.0f);
            if (up > 0.0f) {
                float with = fminf((game->pickup_running ? 26.0f : 12.0f) * delta_time, 1.0f);
                game->ball.x += (picker->x + picker->facing_x * 0.32f - game->ball.x) * with;
                game->ball.z += (picker->z + picker->facing_z * 0.32f - game->ball.z) * with;
            }
            game->ball.height = GAME_BALL_REST + 0.87f * up;
        } else {
            game->ball.x = picker->x + picker->facing_x * 0.45f;
            game->ball.z = picker->z + picker->facing_z * 0.45f;
            game->ball.height = GAME_BALL_REST + 0.87f * progress;
        }
        if (game->pickup_time == 0.0f) {
            int team = game->pickup_team;
            int player = game->pickup_player;
            game->ball_team = team;
            game->ball_player = player;
            game->ball.x = game->players[team][player].x;
            game->ball.z = game->players[team][player].z;
            game->ball.height = 1.05f;
            game->ball.velocity_x = 0.0f;
            game->ball.velocity_z = 0.0f;
            game->ball.velocity_y = 0.0f;
            game->ball.curve = 0.0f;
            game->last_touch_team = team;
            game->steps_carried = 0;
            game->step_time = 0.0f;
            game->last_was_bounce = 0;
            game->last_release_team = -1;
            game->last_release_player = -1;
            game->pickup_team = -1;
            game->pickup_player = -1;
            set_event(game, GAME_EVENT_PICKUP);
            if (game->tactical_ai && player > 0 && !human_controls(game, team, player)) {     /* up with it, and they are all round him */
                int i, round = 0;
                for (i = 1; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *o = &game->players[1 - team][i];
                    round += !o->off && distance_squared(o->x, o->z, picker->x, picker->z) < HELD_RING * HELD_RING;
                }
                if (round >= 2) picker->held_time = HELD_TIME;
            }
        }
        return;
    }

    if (game->ball_team >= 0 && game->ball_player >= 0) {
        GamePlayer *carrier = &game->players[game->ball_team][game->ball_player];
        game->ball.x = carrier->x;
        game->ball.z = carrier->z;
        game->ball.height = 1.05f;
        game->ball_bounced = 0;
        return;
    }

    if (flight_dt > 1e-6f) {
        if (game->wind_enabled && was_in_flight && game->ball.height > 1.2f) {
            game->ball.velocity_x += game->wind_x * wind_hold(game->ball.height) * flight_dt;
            game->ball.velocity_z += game->wind_z * wind_hold(game->ball.height) * flight_dt;
        }
        {
            /* #781 S0: one implementation. The inline copy this replaced was the
             * same arithmetic; ball_physics_tests.c proves the shared step
             * reproduces the shipped flight frame for frame, so there is no
             * second path left to drift. The RNG is only asked for a sample when
             * a bounce could use one, so determinism with bouncing off is
             * untouched. */
            const SportsBallParams *bp = game_ball_params();
            SportsBallState bs;
            float rng01 = 0.5f;
            bs.x = game->ball.x;
            bs.y = game->ball.height;
            bs.z = game->ball.z;
            bs.vx = game->ball.velocity_x;
            bs.vy = game->ball.velocity_y;
            bs.vz = game->ball.velocity_z;
            bs.spin = game->ball.curve;
            bs.in_flight = game->ball.in_flight;
            bs.tumble = game->ball.tumble;
            if (bp->bounce_variation > 0.0f) rng01 = frand01(game);
            sports_ball_step(&bs, bp, SPORTS_BALL_SURFACE_GRASS, flight_dt, rng01);
            game->ball.x = bs.x;
            game->ball.height = bs.y;
            game->ball.z = bs.z;
            game->ball.velocity_x = bs.vx;
            game->ball.velocity_y = bs.vy;
            game->ball.velocity_z = bs.vz;
            game->ball.curve = bs.spin;
            game->ball.tumble = bs.tumble;
            game->ball.in_flight = bs.in_flight;
            if (was_in_flight && previous_velocity_y < 0.0f && bs.vy > 0.0f) game->ball_bounced = 1;
            if (game->ball_bounced && previous_height > BOUNCE_CLEAR && bs.y > GAME_BALL_REST + 0.05f) game->ball_bounced = 2;
            else if (game->ball_bounced == 2 && bs.y <= GAME_BALL_REST + 0.05f) game->ball_bounced = 1;
        }

        /* GAA Rule 4.18 (Square Ball): flag if an attacker is inside the opponent's
         * small rectangle when an open-play ball enters that rectangle. */
        {
            int def;
            for (def = 0; def < 2; def++) {
                int att = 1 - def;
                int now_in = game_in_small_rectangle(def, game->ball.x, game->ball.z);
                int prev_in = game_in_small_rectangle(def, previous_x, previous_z);
                if (!now_in) {
                    if (game->square_ball_team == att) game->square_ball_team = -1;
                } else if (!prev_in && game->last_release_team == att) {
                    /* Rule 4.9: in open play he may not be there before the final play of the ball, at a set play
                     * not before the ball. Running in after the kick is allowed. */
                    if (game->square_ball_set_play)
                        game->square_ball_men = men_in_small_rectangle(game, att, game->last_release_player);
                    if (game->square_ball_men) game->square_ball_team = att;
                }
            }
        }
    }

    if (flight_dt > 1e-6f &&
        ((previous_x < GAME_PITCH_LENGTH && game->ball.x >= GAME_PITCH_LENGTH - 0.35f) ||
         (previous_x > 0.0f && game->ball.x <= 0.35f))) {
        int def_team = game->ball.x > previous_x ? 1 : 0;
        SportsGoalTarget tgt = gaelic_goal_target_for(def_team);
        SportsPostHitKind post_hit = sports_collide_goal_target(
            &tgt, previous_x, previous_height, previous_z,
            &game->ball.x, &game->ball.height, &game->ball.z,
            &game->ball.velocity_x, &game->ball.velocity_y, &game->ball.velocity_z,
            GAME_BALL_REST, 0.55f);
        if (post_hit != SPORTS_POST_NONE) {
            game->kick_touched = 1;
            game->set_play_taker = -1;       /* off the woodwork he may play it again */
            game->penalty_active = 0;
            game->ball.in_flight = 1;
            game->event_team = def_team;
            set_event(game, GAME_EVENT_POST_HIT);
            if (game->shootout_active &&
                ((game->shootout_turn == 0 && game->ball.velocity_x < 0.0f) ||
                 (game->shootout_turn == 1 && game->ball.velocity_x > 0.0f)))
                game_shootout_advance(game, 0);
            return;
        }
    }

    if (was_in_flight && flight_dt > 1e-6f && fabsf(game->ball.velocity_x) > 0.5f) {
        int def_team = game->ball.velocity_x > 0.0f ? 1 : 0;
        GamePlayer *keeper = &game->players[def_team][0];
        if (!keeper->off && game->ball_team != def_team) {
            float kx = keeper->x;
            int crossed_keeper = def_team == 1 ?
                (previous_x < kx && game->ball.x >= kx) :
                (previous_x > kx && game->ball.x <= kx);
            if (crossed_keeper) {
                SportsGoalTarget tgt = gaelic_goal_target_for(def_team);
                SportsGoalDefenceInput kin;
                SportsGoalDefenceDecision kdec;
                fill_keeper_defence_input(game, def_team, keeper, previous_x, previous_height,
                                          previous_z, 1, &kin);
                if (game->penalty_active) {
                    /* Penalties respect deterministic keeper guess direction & rush vs stand mind-game */
                    float shot_side = game->ball.z >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
                    kin.reflex = (shot_side == (float)game->keeper_guess) ? 0.85f : 0.15f;
                    if (game->penalty_keeper_rush) {
                        kin.reflex = fminf(1.0f, kin.reflex + 0.12f);
                        if (fabsf(game->ball.z - GAME_PITCH_WIDTH * 0.5f) < 1.35f &&
                            game->ball.height < 1.75f)
                            kin.reflex = fmaxf(kin.reflex, 0.78f);
                    }
                }
                gaelic_keeper_decide(&tgt, &kin, &kdec);
                if (kdec.will_intercept && kdec.shot.valid &&
                    (kdec.shot.kind == SPORTS_CROSSING_GOAL ||
                     kdec.shot.kind == SPORTS_CROSSING_GOAL_POST) &&
                    kdec.shot.crossing_y <= GAME_CROSSBAR_HEIGHT + 0.15f) {
                    int was_pen = game->penalty_active;
                    begin_action(keeper, GAME_ACT_DIVE);
                    game->penalty_active = 0;
                    game->kick_touched = 1;
                    game->release_by_hand = 0;
                    game->set_play_taker = -1;
                    game->last_touch_team = def_team;
                    game->event_team = def_team;
                    if (!was_pen && kdec.action == GOAL_DEF_CATCH_SAVE) {
                        game->ball_team = def_team;
                        game->ball_player = 0;
                        game->ball.x = keeper->x;
                        game->ball.z = keeper->z;
                        game->ball.height = 1.05f;
                        game->ball.velocity_x = game->ball.velocity_y = game->ball.velocity_z = 0.0f;
                        game->ball.in_flight = 0;
                        game->ball.tumble = 0.0f;
                        game->steps_carried = 0;
                        game->last_was_bounce = 0;
                    } else {
                        float side = kdec.dive_dir != 0.0f ? kdec.dive_dir :
                            (def_team == 1 ? 1.0f : -1.0f);
                        game->ball.x = kx + tgt.inward_dir * 0.65f;
                        game->ball.height = clampf(kdec.shot.crossing_y, 0.5f, 2.0f);
                        game->ball.z = clampf(kdec.shot.crossing_z,
                                              tgt.center_z - tgt.goal_half_width,
                                              tgt.center_z + tgt.goal_half_width);
                        game->ball.velocity_x = tgt.inward_dir *
                            fmaxf(3.5f, fabsf(game->ball.velocity_x) * 0.30f);
                        game->ball.velocity_z = side * 4.2f;
                        game->ball.velocity_y = 2.2f;
                        game->ball.in_flight = 1;
                    }
                    set_event(game, was_pen ? GAME_EVENT_PENALTY_SAVED : GAME_EVENT_KEEPER_SAVE);
                    if (game->shootout_active)
                        game_shootout_advance(game, 0);
                    return;
                }
            }
        }
    }

    if ((previous_x < GAME_PITCH_LENGTH && game->ball.x >= GAME_PITCH_LENGTH) ||
        (previous_x > 0.0f && game->ball.x <= 0.0f)) {
        float goal_x = game->ball.x > previous_x ? GAME_PITCH_LENGTH : 0.0f;
        float fraction = (goal_x - previous_x) / (game->ball.x - previous_x);
        float crossing_z = previous_z + (game->ball.z - previous_z) * fraction;
        float crossing_time = flight_dt * fraction;
        float crossing_height = was_in_flight ?
            previous_height + previous_velocity_y * crossing_time -
            0.5f * GAME_BALL_GRAVITY * crossing_time * crossing_time :
            previous_height +
            (game->ball.height - previous_height) * fraction;
        float goal_center = GAME_PITCH_WIDTH * 0.5f;
        int scoring_team = goal_x > GAME_PITCH_LENGTH * 0.5f ? 0 : 1;

        /* GAA Rule 3.1: goalposts extend indefinitely upward for points/two-pointers. */
        if (fraction >= 0.0f && fraction <= 1.0f &&
            fabsf(crossing_z - goal_center) <= GAME_GOAL_WIDTH * 0.5f) {
            float offset = crossing_z - goal_center;
            game->event_team = scoring_team;
            if (crossing_height <= GAME_CROSSBAR_HEIGHT) {
                if (game->penalty_active &&
                    (offset < 0.0f ? -1 : 1) == game->keeper_guess &&
                    fabsf(offset) < 2.6f && crossing_height < 2.0f &&
                    frand01(game) < 0.7f) {
                    game->penalty_active = 0;      /* keeper guessed right: saved */
                    game->ball.x = goal_x - (goal_x > 1.0f ? 1.0f : -1.0f);
                    game->ball.velocity_x *= -0.25f;
                    game->ball.velocity_z = (float)game->keeper_guess * 4.0f;
                    game->ball.velocity_y = 2.0f;
                    game->kick_clean = 0;
                    game->last_touch_team = 1 - scoring_team;
                    set_event(game, GAME_EVENT_PENALTY_SAVED);
                    if (game->shootout_active)
                        game_shootout_advance(game, 0);
                    return;
                }
                if (game->release_by_hand && game->last_release_team == scoring_team && !game->shootout_active) {
                    /* Rule 4.13: no goal from the hand by a man who had the ball. A free where he played it. */
                    award_free(game, 1 - scoring_team, game->kick_origin_x, game->kick_origin_z, GAME_EVENT_HAND_GOAL);
                    return;
                }
                if (game->shootout_active) {
                    set_event(game, GAME_EVENT_GOAL);
                    game_shootout_advance(game, scoring_team == game->shootout_turn);
                    return;
                }
                {
                    int scorer = (game->last_release_team == scoring_team &&
                                  game->last_release_player >= 0 &&
                                  game->last_release_player < GAME_TEAM_SIZE)
                                     ? game->last_release_player
                                     : game->team_selected[scoring_team];
                    if (scorer >= 0 && scorer < GAME_TEAM_SIZE)
                        game->player_goals[scoring_team][scorer]++;
                }
                game->team_goals[scoring_team]++;
                set_event(game, GAME_EVENT_GOAL);
            } else if (game->shootout_active) {
                /* Over the bar on an 11m penalty shootout kick counts as a miss. */
                set_event(game, GAME_EVENT_WIDE);
                game_shootout_advance(game, 0);
                return;
            } else if (game->kick_clean && !game->kick_no_two &&
                       game_distance_to_goal(scoring_team, game->kick_origin_x,
                                             game->kick_origin_z) >= GAME_SCORING_ARC) {
                {
                    int scorer = (game->last_release_team == scoring_team &&
                                  game->last_release_player >= 0 &&
                                  game->last_release_player < GAME_TEAM_SIZE)
                                     ? game->last_release_player
                                     : game->team_selected[scoring_team];
                    if (scorer >= 0 && scorer < GAME_TEAM_SIZE) {
                        game->player_points[scoring_team][scorer] += 2;
                        game->player_two_pointers[scoring_team][scorer]++;
                    }
                }
                game->team_points[scoring_team] += 2;   /* clean kick from outside the 40m arc */
                game->team_two_pointers[scoring_team]++;
                set_event(game, GAME_EVENT_TWO_POINT);
            } else {
                {
                    int scorer = (game->last_release_team == scoring_team &&
                                  game->last_release_player >= 0 &&
                                  game->last_release_player < GAME_TEAM_SIZE)
                                     ? game->last_release_player
                                     : game->team_selected[scoring_team];
                    if (scorer >= 0 && scorer < GAME_TEAM_SIZE)
                        game->player_points[scoring_team][scorer]++;
                }
                game->team_points[scoring_team]++;
                set_event(game, GAME_EVENT_POINT);
            }
            game->goals = game->team_goals[0];
            game->points = game->team_points[0];
            {
                GameEvent scored = game->event;
                start_kickout(game, 1 - scoring_team);
                game->event = scored;
            }
            return;
        }
    }

    if (game->ball.x < 0.0f || game->ball.x > GAME_PITCH_LENGTH ||
        game->ball.z < 0.0f || game->ball.z > GAME_PITCH_WIDTH) {
        if (game->shootout_active) {
            set_event(game, GAME_EVENT_WIDE);
            game_shootout_advance(game, 0);
            return;
        }
        float x_fraction = 2.0f;
        float z_fraction = 2.0f;
        if (game->ball.x < 0.0f || game->ball.x > GAME_PITCH_LENGTH) {
            float endline = game->ball.x < 0.0f ? 0.0f : GAME_PITCH_LENGTH;
            x_fraction = (endline - previous_x) / (game->ball.x - previous_x);
        }
        if (game->ball.z < 0.0f || game->ball.z > GAME_PITCH_WIDTH) {
            float sideline = game->ball.z < 0.0f ? 0.0f : GAME_PITCH_WIDTH;
            z_fraction = (sideline - previous_z) / (game->ball.z - previous_z);
        }
        game->penalty_active = 0;
        if (z_fraction <= x_fraction) {
            /* sideline kick to the team that did not last touch it, from outside the line */
            int team = 1 - game->last_touch_team;
            float x = clampf(previous_x + (game->ball.x - previous_x) * z_fraction, 1.0f,
                             GAME_PITCH_LENGTH - 1.0f);
            float z = game->ball.z < 0.0f ? -0.6f : GAME_PITCH_WIDTH + 0.6f;
            int kicker = nearest_player_of(game, team, x, z, 1);
            game->event_team = team;
            place_restart(game, team, kicker, x, z, GAME_RESTART_SIDELINE);
            set_event(game, GAME_EVENT_SIDELINE);
        } else {
            int defending = game->ball.x < 0.0f ? 0 : 1;
            if (game->last_touch_team == defending && !game->kickout_in_progress) {
                /* defender put it wide: '45' to the attackers (worth one point) */
                int team = 1 - defending;
                float x = defending == 0 ? 45.0f : GAME_PITCH_LENGTH - 45.0f;
                float z = clampf(previous_z, 10.0f, GAME_PITCH_WIDTH - 10.0f);
                int kicker = nearest_player_of(game, team, x, z, 1);
                game->event_team = team;
                place_restart(game, team, kicker, x, z, GAME_RESTART_FORTY_FIVE);
                set_event(game, GAME_EVENT_FORTY_FIVE);
            } else {
                game->cpu_wides[1 - defending]++;
                start_kickout(game, defending);
                game->event_team = defending;
                set_event(game, GAME_EVENT_WIDE);
            }
        }
        return;
    }
    if (game->shootout_active) {
        if (!game->ball.in_flight && game->ball.height <= GAME_BALL_REST + 0.05f &&
            game->ball_team < 0 && !game->restart_pending &&      /* stopped short; one still rolling may go in */
            game->ball.velocity_x * game->ball.velocity_x + game->ball.velocity_z * game->ball.velocity_z < 1.0f) {
            set_event(game, GAME_EVENT_WIDE);
            game_shootout_advance(game, 0);
        }
        return;
    }
    {
    const float low = game->tactical_ai && game->ball_bounced ? (game->ball_bounced == 2 ? STRIDE_CATCH_BOUNCE : 9.0f) : STRIDE_CATCH_LOW;     /* only just off the grass: not yet */
    if (was_in_flight && game->pickup_delay <= 0.0f &&
        (previous_height > low || game->ball.height > low)) {
        int stride_catch = 0;
        int team;
        int player;
        int catcher_team = -1;
        int catcher_player = -1;
        int best_grade = 0;
        int catch_tie = 0;
        float best_score = -1000000.0f;
        for (team = 0; team < 2; team++) {
            for (player = 0; player < GAME_TEAM_SIZE; player++) {
                if (game->players[team][player].off) continue;
                GamePlayer *member = &game->players[team][player];
                float fraction;
                float ball_x;
                float ball_z;
                float ball_height;
                float crossing_time;
                float distance;
                if (may_not_play_again(game, team, player)) continue;
                if (member->jump_time <= 0.0f &&
                    !can_catch_in_stride(game, team, player, pickup_input)) continue;
                fraction = segment_closest_fraction(previous_x, previous_z,
                    game->ball.x, game->ball.z, member->x, member->z);
                ball_x = previous_x + (game->ball.x - previous_x) * fraction;
                ball_z = previous_z + (game->ball.z - previous_z) * fraction;
                crossing_time = flight_dt * fraction;
                ball_height = was_in_flight ?
                    previous_height + previous_velocity_y * crossing_time -
                    0.5f * GAME_BALL_GRAVITY * crossing_time *
                        crossing_time :
                    previous_height +
                    (game->ball.height - previous_height) * fraction;
                distance = distance_squared(member->x, member->z,
                                            ball_x, ball_z);
                if (member->jump_time <= 0.0f) {
                    /* into the chest or the hands without leaving the ground (#1050); a hand-pass going past an opponent
                     * is there and gone, and he has to be in the way of it */
                    float reach = STRIDE_CATCH_RADIUS * (game->tactical_ai && game->release_by_hand && team != game->last_release_team &&
                                                         !human_controls(game, team, player) ? CUT_OUT : 1.0f);
                    if (distance <= reach * reach &&
                        ball_height >= low && ball_height <= STRIDE_CATCH_HIGH &&
                        2.0f - sqrtf(distance) > best_score + 0.02f) {
                        best_score = 2.0f - sqrtf(distance);
                        best_grade = 2;
                        catcher_team = team;
                        catcher_player = player;
                        catch_tie = 0;
                        stride_catch = 1;
                    }
                    continue;
                }
                if (leaps_to_meet(game, team, player)) {
                    float up = LEAP_LASTS - member->jump_time, near = sqrtf(distance);
                    if (up < LEAP_HANDS_UP || near > LEAP_NEAR || ball_height < 1.0f || ball_height > LEAP_TOP) continue;
                    if (game_palms(game, team, player) && ball_height > 1.7f &&      /* one hand: let it come to him */
                        (near > PALM_REACH ||
                         (near > PALM_NEAR && (member->x - ball_x) * (game->ball.velocity_x - member->vel_x) +
                                              (member->z - ball_z) * (game->ball.velocity_z - member->vel_z) > 0.0f))) continue;
                    if (3.0f - near > best_score + 0.02f) {
                        best_score = 3.0f - near;
                        best_grade = 2;
                        catcher_team = team;
                        catcher_player = player;
                        catch_tie = 0;
                        stride_catch = 0;
                    } else if (catcher_team >= 0 && team != catcher_team && 3.0f - near > best_score - 0.02f) {
                        catch_tie = 1;
                    }
                    continue;
                }
                if (distance <= HIGH_FIELD_RADIUS * HIGH_FIELD_RADIUS &&
                    ball_height >= 1.0f && ball_height <= HIGH_FIELD_REACH) {
                    /* jump phase: 0 just left the ground, ~0.5 at the top, 1 landing */
                    float phase = 1.0f - member->jump_time / 0.75f;
                    int grade;
                    float score;
                    if (phase < 0.0f) phase = 0.0f;
                    if (phase > 1.0f) phase = 1.0f;
                    grade = phase < 0.18f ? 1 : phase > 0.82f ? 3 : 2;   /* early, perfect, late */
                    if (member->stamina < 0.22f && grade == 2) grade = 1;
                    score = (grade == 2 ? 4.0f : 0.0f) - sqrtf(distance);
                    if (score > best_score + 0.02f) {
                        best_score = score;
                        best_grade = grade;
                        catcher_team = team;
                        catcher_player = player;
                        catch_tie = 0;
                        stride_catch = 0;
                    } else if (catcher_team >= 0 && team != catcher_team &&
                               score > best_score - 0.02f) {
                        catch_tie = 1;
                    }
                }
            }
        }
        if (game->tactical_ai && catcher_team >= 0 && !stride_catch &&
            leaps_to_meet(game, catcher_team, catcher_player)) {
            /* a rival up beside him gets a hand to it as often as not, and now and then takes it himself */
            const GamePlayer *c = &game->players[catcher_team][catcher_player];
            int rival = -1;
            float nearest = LEAP_RIVAL * LEAP_RIVAL;
            for (player = 0; player < GAME_TEAM_SIZE; player++) {
                const GamePlayer *o = &game->players[1 - catcher_team][player];
                float d = distance_squared(o->x, o->z, c->x, c->z);
                if (!o->off && o->jump_time > 0.0f && d < nearest) { nearest = d; rival = player; }
            }
            if (rival >= 0) {
                float roll = frand01(game);
                if (roll < LEAP_BREAK) best_grade = 1;
                else if (roll < LEAP_BREAK + 0.5f * (1.0f - LEAP_BREAK) &&
                         leaps_to_meet(game, 1 - catcher_team, rival)) {
                    catcher_team = 1 - catcher_team;
                    catcher_player = rival;
                }
            }
            catch_tie = 0;
        }
        if (catch_tie) catcher_team = -1;
        if (catcher_team >= 0 && game->kickout_in_progress &&
            catcher_team == game->kickout_team &&
            game_distance_to_goal(1 - catcher_team, game->ball.x, game->ball.z) <
                GAME_SCORING_ARC) {
            /* kick-out played by the kicking team inside the 40m arc: free to opposition */
            award_free(game, 1 - catcher_team, game->ball.x, game->ball.z,
                       GAME_EVENT_KICKOUT_TOUCHED);
            return;
        }
        if (catcher_team >= 0 &&
            game->square_ball_team == catcher_team && (game->square_ball_men >> catcher_player & 1u) &&
            game_in_small_rectangle(1 - catcher_team,
                                    game->players[catcher_team][catcher_player].x,
                                    game->players[catcher_team][catcher_player].z)) {
            int def = 1 - catcher_team;
            const GamePlayer *early = &game->players[catcher_team][catcher_player];
            game->square_ball_team = -1;
            award_free(game, def, early->x, early->z, GAME_EVENT_SQUARE_BALL);       /* where the foul was */
            return;
        }
        if (catcher_team >= 0 &&
            back_pass_foul(game, catcher_team, catcher_player,
                           game->players[catcher_team][catcher_player].x,
                           game->players[catcher_team][catcher_player].z))
            return;
        if (catcher_team >= 0 && !stride_catch && game->tactical_ai && game->restart_type != GAME_RESTART_THROW_IN &&
            game->players[catcher_team][catcher_player].up_for && !game_palms(game, catcher_team, catcher_player)) {
            hand_to_it(game, catcher_team, catcher_player);
            return;
        }
        if (catcher_team >= 0 &&
            ((best_grade != 2 && (fabsf(game->ball.velocity_y) > 4.0f || leaps_to_meet(game, catcher_team, catcher_player))) ||
             (game->restart_type == GAME_RESTART_THROW_IN && game->two_v_two_throw_in &&
              game->players[0][7].jump_time > 0.0f && game->players[1][7].jump_time > 0.0f &&
              best_grade != 2))) {
            /* mistimed or 2v2 contested ball: spills sideways into a breaking-ball scramble */
            float vx = game->ball.velocity_x, vz = game->ball.velocity_z;
            float sp = sqrtf(vx * vx + vz * vz);
            float side = best_grade == 1 ? 1.0f : -1.0f;
            if (sp < 0.5f) {
                if (game->restart_type == GAME_RESTART_THROW_IN && game->two_v_two_throw_in) {
                    vx = 0.0f; vz = 1.0f;
                } else {
                    vx = 1.0f; vz = 0.0f;
                }
                sp = 1.0f;
            }
            {
                /* #781 S4: how hard the spilt ball leaves is the contest itself,
                 * measured between the player who got there and whoever ran into
                 * them, rather than a constant. */
                float spill = 6.5f, lift = 3.4f;
                int rival = nearest_player_of(game, 1 - catcher_team,
                                              game->players[catcher_team][catcher_player].x,
                                              game->players[catcher_team][catcher_player].z, 0);
                SportsContestResult contest;
                if (gaelic_contest_impulse(game, &game->players[catcher_team][catcher_player],
                                           &game->players[1 - catcher_team][rival],
                                           SPORTS_CONTEST_HIGH_BALL, &contest)) {
                    spill = 6.5f * clampf(contest.normal_impulse / 180.0f, 0.45f, 1.35f);
                    lift = 3.4f * clampf(contest.normal_impulse / 180.0f, 0.6f, 1.15f);
                }
                game->ball.velocity_x = -vz / sp * spill * side;
                game->ball.velocity_z = vx / sp * spill * side;
                game->ball.velocity_y = lift;
            }
            if (game->ball.height < 1.2f) game->ball.height = 1.2f;
            game->ball.in_flight = 1;
            /* Rule 3.1: a team-mate's touch costs the second point, a defender's does not. */
            if (catcher_team == game->last_release_team) game->kick_clean = 0;
            game->kick_touched = 1;
            game->release_by_hand = 0;
            game->set_play_taker = -1;
            one_comes_down_hard(game, catcher_team, catcher_player);
            game->players[catcher_team][catcher_player].jump_time = 0.0f;
            game->contest_grade = 4;
            game->contest_time = 1.8f;
            game->last_touch_team = catcher_team;
            set_event(game, GAME_EVENT_BREAKING_BALL);
            return;
        }
        if (catcher_team >= 0 && !stride_catch && game_palms(game, catcher_team, catcher_player) &&
            distance_squared(game->ball.x, game->ball.z, game->players[catcher_team][catcher_player].x, game->players[catcher_team][catcher_player].z) < PALM_OFF * PALM_OFF) {
            palm_it(game, catcher_team, catcher_player);
            return;
        }
        if (catcher_team >= 0) {
            GamePlayer *c = &game->players[catcher_team][catcher_player];
            GameEvent mark = GAME_EVENT_NONE;
            game->contest_grade = best_grade;
            game->contest_time = 1.5f;
            if (game->tactical_ai && game->ball_bounced) ;      /* a mark is for a ball taken in the air */
            else if (game->from_kickout && game->last_release_team >= 0 &&
                fabsf(c->x - goal_x_of(1 - game->last_release_team)) >= 45.0f)
                mark = GAME_EVENT_KICKOUT_MARK;        /* rule 2.12 (i) */
            else if (game->kick_clean && !game->kick_touched && game->last_release_team == catcher_team &&
                     game->last_release_player != catcher_player) {
                /* FRC 2025 Rule 2.12(ii) Advanced Mark: a kick from on/outside the 45m line,
                 * travelling 20m or more, caught clean inside the opponent's 20m line. */
                float gx = goal_x_of(catcher_team);
                float travelled = sqrtf(distance_squared(game->kick_origin_x, game->kick_origin_z, c->x, c->z));
                if (fabsf(game->kick_origin_x - gx) >= 45.0f &&
                    fabsf(c->x - gx) <= GAME_KICKOUT_LINE && travelled >= 20.0f)
                    mark = GAME_EVENT_ADVANCED_MARK;
            }
            /* Most men who could stop and take the mark turn and go. */
            if (mark == GAME_EVENT_KICKOUT_MARK && leaps_to_meet(game, catcher_team, catcher_player) &&
                frand01(game) < MARK_PLAYED_ON) mark = GAME_EVENT_NONE;
            if (mark != GAME_EVENT_NONE) {
                game->kickout_in_progress = 0;
                game->kickout_team = -1;
                award_mark(game, catcher_team, catcher_player, mark);
                begin_action(c, GAME_ACT_CATCH);
                return;
            }
            game->from_kickout = 0;
            begin_action(&game->players[catcher_team][catcher_player], GAME_ACT_CATCH);
            if (stride_catch) c->action_time = STRIDE_CATCH_START;
            if (game->restart_type == GAME_RESTART_THROW_IN)
                game->restart_type = GAME_RESTART_NONE;
            game->ball_team = catcher_team;
            game->ball_player = catcher_player;
            game->ball.x = game->players[catcher_team][catcher_player].x;
            game->ball.z = game->players[catcher_team][catcher_player].z;
            game->ball.height = 1.05f;
            game->ball.velocity_x = 0.0f;
            game->ball.velocity_z = 0.0f;
            game->ball.velocity_y = 0.0f;
            game->ball.in_flight = 0;
            game->ball.tumble = 0.0f;
            game->ball.curve = 0.0f;
            game->players[catcher_team][catcher_player].jump_time = 0.0f;
            game->last_touch_team = catcher_team;
            game->steps_carried = 0;
            game->last_was_bounce = 0;
            game->step_time = 0.0f;
            game->kickout_in_progress = 0;
            game->kickout_team = -1;
            if (catcher_team == 0 && game->human_team[0])
                game_select_player(game, catcher_player);
            else if (catcher_team == 1 && game->human_team[1])
                game->team_selected[1] = catcher_player;
            if (!stride_catch) set_event(game, GAME_EVENT_HIGH_FIELD);
            return;
        }
    }
    }

    if (game->kickout_in_progress) {
        /* 2025/26: the kick-out must travel beyond the kicking team's 40m arc */
        if (game_distance_to_goal(1 - game->kickout_team, game->ball.x, game->ball.z) >=
            GAME_SCORING_ARC) {
            game->kickout_in_progress = 0;
            game->kickout_team = -1;
        } else if (!game->ball.in_flight && game->ball.height <= GAME_BALL_REST + 0.01f) {
            award_free(game, 1 - game->kickout_team, game->ball.x, game->ball.z,
                       GAME_EVENT_KICKOUT_SHORT);
            return;
        }
    }
    if (game->restart_type == GAME_RESTART_THROW_IN && !game->ball.in_flight)
        game->restart_type = GAME_RESTART_NONE;

    if (game->pickup_delay > 0.0f) {
        game->pickup_delay -= delta_time;
        if (game->pickup_delay < 0.0f) game->pickup_delay = 0.0f;
    }

    if (!game->kickout_in_progress && game->pickup_delay == 0.0f &&
        !game->ball.in_flight && game->ball.height <= 0.3f) {
        int team;
        int player;
        int nearest_team = -1;
        int nearest_player = -1;
        float nearest_distance = FOOT_PICKUP_RADIUS * FOOT_PICKUP_RADIUS;

        for (team = 0; team < 2; team++) {
            for (player = 0; player < GAME_TEAM_SIZE; player++) {
                if (game->players[team][player].off) continue;
                GamePlayer *member = &game->players[team][player];
                if (game->tactical_ai && member->action == GAME_ACT_FALL && player_busy(member)) continue;
                if (member->bowled_time > 0.0f) continue;      /* he has not got his feet back */
                if (game->scramble_winner && team != game->scramble_winner - 1 && !human_controls(game, team, player)) continue;
                float fraction = was_in_flight ? 1.0f :
                    segment_closest_fraction(previous_x, previous_z,
                        game->ball.x, game->ball.z, member->x, member->z);
                float contact_x = previous_x +
                    (game->ball.x - previous_x) * fraction;
                float contact_z = previous_z +
                    (game->ball.z - previous_z) * fraction;
                float distance;
                /* #1050: only a human has to press for it. In CPU-only matches this used to
                 * leave the selected home player standing over a ball he could never lift. */
                if (team == 0 && player == game->selected_player &&
                    game->human_team[0] && !pickup_input)
                    continue;
                distance = distance_squared(member->x, member->z,
                                            contact_x, contact_z);
                if (may_not_play_again(game, team, player)) continue;
                if (team == game->last_release_team &&
                    player == game->last_release_player &&
                    distance <= KICKER_PICKUP_GUARD *
                                KICKER_PICKUP_GUARD)
                    continue;
                if (distance < nearest_distance) {
                    nearest_distance = distance;
                    nearest_team = team;
                    nearest_player = player;
                } else if (nearest_team >= 0 && team != nearest_team &&
                           distance <= nearest_distance + 1e-4f) {
                    /* Dead heat: the side attacking the half the ball is in.
                     * A team-index tie would give one end the break every time. */
                    int favored = contact_x > GAME_PITCH_LENGTH * 0.5f ? 0 :
                                  contact_x < GAME_PITCH_LENGTH * 0.5f ? 1 : -1;
                    if (favored == team) {
                        nearest_distance = distance;
                        nearest_team = team;
                        nearest_player = player;
                    }
                }
            }
        }

        if (nearest_team >= 0) {
            int ot, op;
            for (ot = 0; ot < 2 && nearest_team >= 0; ot++) {
                if (ot == nearest_team) continue;
                for (op = 0; op < GAME_TEAM_SIZE; op++) {
                    float d;
                    if (game->players[ot][op].off || game->players[ot][op].bowled_time > 0.0f) continue;
                    d = distance_squared(game->players[ot][op].x,
                                         game->players[ot][op].z,
                                         game->ball.x, game->ball.z);
                    /* Opposite player in the same handful of centimetres: no claim.
                     * Awarding it to the lower team index gave one side every break. */
                    if (game->tactical_ai && !game->scramble_winner && d < SCRAMBLE_RIVAL * SCRAMBLE_RIVAL &&
                        !game->ball.in_flight && !human_near(game, 4.0f)) {
                        if (nearest_distance >= 1.0f) { nearest_team = -1; ot = 2; break; }      /* he is not over it yet */
                        /* both there: it has to be fought for on the ground */
                        begin_scramble(game, nearest_team, game->ball.x, game->ball.z, 1.0f + 0.6f * frand01(game));
                        return;
                    }
                    if (game->scramble_winner) continue;
                    if (d <= nearest_distance + 0.04f) {
                        /* Two men on it at once would wait for ever: one comes up with it
                         * after a short scramble, either side equally often (#1050). */
                        if (game->tactical_ai && !game->players[ot][op].off &&
                            frand01(game) < 5.0f * delta_time) {
                            if (frand01(game) < 0.5f) {
                                nearest_team = ot;
                                nearest_player = op;
                                nearest_distance = d;
                            }
                        } else nearest_team = -1;
                        ot = 2;
                        break;
                    }
                }
            }
        }

        if (nearest_team >= 0 &&
            game->square_ball_team == nearest_team && (game->square_ball_men >> nearest_player & 1u) &&
            game_in_small_rectangle(1 - nearest_team,
                                    game->players[nearest_team][nearest_player].x,
                                    game->players[nearest_team][nearest_player].z)) {
            int def = 1 - nearest_team;
            const GamePlayer *early = &game->players[nearest_team][nearest_player];
            game->square_ball_team = -1;
            award_free(game, def, early->x, early->z, GAME_EVENT_SQUARE_BALL);       /* where the foul was */
            return;
        }
        if (nearest_team >= 0 &&
            back_pass_foul(game, nearest_team, nearest_player,
                           game->players[nearest_team][nearest_player].x,
                           game->players[nearest_team][nearest_player].z))
            return;
        if (nearest_team >= 0) {
            GamePlayer *picker =
                &game->players[nearest_team][nearest_player];
            game->from_kickout = 0;
            float fraction = was_in_flight ? 1.0f :
                segment_closest_fraction(previous_x, previous_z,
                    game->ball.x, game->ball.z, picker->x, picker->z);
            float contact_x = previous_x +
                (game->ball.x - previous_x) * fraction;
            float contact_z = previous_z +
                (game->ball.z - previous_z) * fraction;
            float distance = sqrtf(distance_squared(picker->x, picker->z,
                                                    contact_x, contact_z));
            game->pickup_running = 0;
            if (game->tactical_ai && nearest_player > 0) {
                float pace = player_speed_now(picker), dx = contact_x - picker->x, dz = contact_z - picker->z;
                if (pace > CHIP_PACE && picker->stumble_time <= 0.0f && picker->vel_x * dx + picker->vel_z * dz > 0.88f * pace * distance) {
                    if (distance > CHIP_STAND + pace * PICKUP_TOE + 0.04f) return;     /* a stride more */
                    game->pickup_running = distance > CHIP_STAND;
                }
            }
            if (distance > 0.001f) {
                picker->facing_x = (contact_x - picker->x) / distance;
                picker->facing_z = (contact_z - picker->z) / distance;
            }
            game->ball.x = contact_x;
            game->ball.z = contact_z;
            game->pickup_team = nearest_team;
            game->pickup_player = nearest_player;
            game->pickup_time = PICKUP_ANIMATION_TIME;
            begin_action(picker, GAME_ACT_PICKUP);
            if (!game->tactical_ai) {
                game->ball.x = picker->x + picker->facing_x * 0.45f;
                game->ball.z = picker->z + picker->facing_z * 0.45f;
            }
            game->ball.height = GAME_BALL_REST;
            game->ball.in_flight = 0;
            game->ball.tumble = 0.0f;
            game->ball.velocity_x = 0.0f;
            game->ball.velocity_z = 0.0f;
            game->ball.velocity_y = 0.0f;
            game->ball.curve = 0.0f;
            if (nearest_team == 0 && game->human_team[0])
                game_select_player(game, nearest_player);
            else if (nearest_team == 1 && game->human_team[1])
                game->team_selected[1] = nearest_player;
        }
    }
}

/* Rule 2.14: at least four in their own half, the goalkeeper among them if he is there, and three outfield players
 * in the other. A man within 4 m of halfway who has not got the ball is let off. */
#define HALF_LEEWAY 4.0f
static void check_three_v_three(GameState *game, float delta_time)
{
    int team, player, violator = -1;
    float half = GAME_PITCH_LENGTH * 0.5f;
    if (game->shootout_active) { game->three_v_three_time = 0.0f; return; }    /* everybody waits at halfway */
    for (team = 0; team < 2 && violator < 0; team++) {
        int own = 0, opp = 0, need_own = 4, need_opp = 3;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *p = &game->players[team][player];
            float in = team == 0 ? half - p->x : p->x - half;       /* metres into his own half */
            float leeway = game->ball_team == team && game->ball_player == player ? 0.0f : HALF_LEEWAY;
            if (p->off) {
                if (player <= 3) need_own--;
                if (player >= 12) need_opp--;
                continue;
            }
            own += in > -leeway;
            opp += player > 0 && in < leeway;
        }
        if (own < need_own || opp < need_opp) violator = team;
    }
    if (violator < 0) { game->three_v_three_time = 0.0f; return; }
    game->three_v_three_time += delta_time;
    if (game->three_v_three_time > 0.75f) {
        float x = violator == 0 ? GAME_KICKOUT_LINE : GAME_PITCH_LENGTH - GAME_KICKOUT_LINE, z = GAME_PITCH_WIDTH * 0.5f;
        const GamePlayer *c = game->ball_team == violator && game->ball_player >= 0 ?
                              &game->players[violator][game->ball_player] : NULL;
        if (c && (violator == 0 ? c->x > half : c->x < half)) {     /* Rule 4.35: where he crossed with it */
            x = half;
            z = game->cross_z[violator];
        }
        game->three_v_three_time = 0.0f;
        award_free(game, 1 - violator, x, z, GAME_EVENT_THREE_V_THREE);
    }
}

static int step_human_move(GameState *game, int team, int player_idx,
                           GameInput input, float delta_time)
{
    GamePlayer *controlled;
    float move_length;
    int busy;
    int team_has_ball;
    float own_goal_x = goal_x_of(1 - team);

    if (player_idx < 0 || player_idx >= GAME_TEAM_SIZE) return 0;
    controlled = &game->players[team][player_idx];
    if (controlled->off) return 0;
    busy = player_busy(controlled);
    team_has_ball = (game->ball_team == team && game->ball_player == player_idx);

    if (controlled->jump_time > 0.0f) {
        controlled->jump_time -= delta_time;
        if (controlled->jump_time < 0.0f) controlled->jump_time = 0.0f;
    }
    if (input.high_field && !team_has_ball && controlled->jump_time <= 0.0f)
        controlled->jump_time = 0.75f;
    if (game->tactical_ai && input.punch && !team_has_ball && !busy && game->ball_team < 0 && game->ball.in_flight && !game->restart_pending &&
        (controlled->jump_time > 0.0f || (input.punch == 1 && game->ball.height > 2.0f && game->ball.velocity_y < 2.0f &&
         distance_squared(controlled->x, controlled->z, game->ball.x, game->ball.z) < 5.0f * 5.0f))) {
        controlled->up_for = input.punch;
        controlled->punch_x = controlled->punch_z = 0.0f;
        if (input.move_x * input.move_x + input.move_z * input.move_z > 0.09f) { controlled->punch_x = input.move_x; controlled->punch_z = input.move_z; }
        else if (input.punch == 1) way_to_punch(game, team, controlled->x, controlled->z, &controlled->punch_x, &controlled->punch_z);
    }
    if (controlled->up_for && controlled->jump_time <= 0.0f && !team_has_ball && !busy) {       /* he goes up for it when it is time to */
        float meets = leap_meets(game, controlled);
        if (meets >= 0.0f && meets <= LEAP_LEAD) controlled->jump_time = LEAP_LASTS;
    }
    if (team_has_ball && game->tactical_ai && !game->restart_pending && !busy) {
        if (input.push_off) {
            int man = man_to_push(game, team, player_idx, 1);
            if (man >= 0) start_push(controlled, man);
        } else if (input.stop_turn && controlled->stop_time == 0.0f && hands_free(controlled) && player_speed_now(controlled) > 3.5f) {
            float side = 1.0f;
            int man = stop_side(game, team, controlled, input.move_x, input.move_z, &side);
            start_stop(game, team, controlled, man, side);
        }
    }
    controlled->shielding = (team_has_ball && input.shield && !game->restart_pending &&
                             controlled->stumble_time <= 0.0f && !busy) ? 1 : 0;

    move_length = sqrtf(input.move_x * input.move_x + input.move_z * input.move_z);
    if (move_length > 1.0f) {
        input.move_x /= move_length;
        input.move_z /= move_length;
        move_length = 1.0f;
    }
    if (game->pickup_team == team && game->pickup_player == player_idx)
        move_length = 0.0f;
    if (controlled->stop_time > 0.0f && team_has_ball) {       /* in the middle of it: the stick has him back when he comes out */
        carry_stop(game, controlled, delta_time);
        return 0;
    }
    if (controlled->tackle_due) {       /* going in: run_tackle() takes him to his man */
        tactical_observe_hold_owner(&controlled->tactical_observation, game->tactical_tick,
                                    "human_tackle", "human tackle on its way in", TACTICAL_OWNER_HUMAN);
        return 0;
    }
    if (move_length > 0.01f)
        tactical_observe_aim(&controlled->tactical_observation, game->tactical_tick,
                             input.move_x, input.move_z);

    if (input.jockey && !team_has_ball && game->ball_team == (1 - team) && game->ball_player >= 0 &&
        !game->restart_pending && !busy) {
        /* shadow the carrier about 2 m goal-side; the stick only shades him across */
        const GamePlayer *a = &game->players[1 - team][game->ball_player];
        float gx = own_goal_x - a->x, gz = GAME_PITCH_WIDTH * 0.5f - a->z;
        float gl = sqrtf(gx * gx + gz * gz);
        float tx, tz, dx, dz, d, step, speed;
        if (gl < 0.01f) gl = 0.01f;
        tx = a->x + gx / gl * 2.05f + input.move_x * 1.6f;
        tz = a->z + gz / gl * 2.05f + input.move_z * 1.6f;
        tactical_observe_target(&controlled->tactical_observation, game->tactical_tick,
                                tx, tz, 1 - team, game->ball_player);
        tactical_observe_decision(&controlled->tactical_observation, game->tactical_tick,
                                  "human_jockey", "human goal-side jockey",
                                  TACTICAL_OWNER_HUMAN);
        dx = tx - controlled->x; dz = tz - controlled->z;
        d = sqrtf(dx * dx + dz * dz);
        speed = JOCKEY_SPEED * stamina_scale(controlled) * role_speed_scale(game, team, player_idx);
        if (d > 0.35f) {
            float raw_x, raw_z;
            step = fminf(speed * delta_time, d);
            raw_x = controlled->x + dx / d * step;
            raw_z = controlled->z + dz / d * step;
            controlled->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            controlled->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            tactical_observe_boundary_clamp(&controlled->tactical_observation,
                                            raw_x, raw_z, controlled->x, controlled->z);
            controlled->movement = clampf(step / (PLAYER_SPEED * delta_time), 0.0f, 0.85f);
        } else controlled->movement *= 0.5f;
        dx = a->x - controlled->x; dz = a->z - controlled->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 0.05f) { controlled->facing_x = dx / d; controlled->facing_z = dz / d; }
        move_length = 0.0f;   /* the stick has been used as a shade, not a sprint */
    }
    if (controlled->tactical_observation.decision_count == 0) {
        if (move_length > 0.01f)
            tactical_observe_decision(&controlled->tactical_observation, game->tactical_tick,
                                      game->restart_pending && team_has_ball ? "human_aim" : "human_move",
                                      game->restart_pending && team_has_ball ?
                                      "human free-taker aim" : "authoritative human movement input",
                                      TACTICAL_OWNER_HUMAN);
        else
            tactical_observe_hold_owner(&controlled->tactical_observation, game->tactical_tick,
                                        "human_hold", "human controller holds position",
                                        TACTICAL_OWNER_HUMAN);
    }
    if (move_length > 0.01f) {
        float shield_scale = controlled->shielding ? 0.72f : 1.0f;
        float stumble_scale = controlled->stumble_time > 0.0f ? 0.45f : 1.0f;
        float speed = (input.sprint && !controlled->shielding ? SPRINT_SPEED : PLAYER_SPEED) *
                      (team_has_ball ? 0.95f : 1.0f) *
                      (!busy ? 1.0f : runs_through(controlled->action) ? 0.6f : 0.3f) *
                      stamina_scale(controlled) * role_speed_scale(game, team, player_idx) *
                      shield_scale * stumble_scale;
        controlled->facing_x = input.move_x / move_length;
        controlled->facing_z = input.move_z / move_length;
        if (game->restart_pending && team_has_ball) {
            controlled->movement = 0.0f;          /* free taker: aim only */
        } else {
            float step = speed * move_length * delta_time;
            float raw_x = controlled->x + controlled->facing_x * step;
            float raw_z = controlled->z + controlled->facing_z * step;
            int rhythm = game->solo_rhythm && team_has_ball && !game->restart_pending &&
                         hands_free(controlled) &&
                         !input.kick && !input.kick_low && !input.kick_high &&
                         !input.kick_long && !input.handpass &&
                         game_solo_rhythm_due(game);
            controlled->movement = move_length;
            controlled->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            controlled->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            tactical_observe_boundary_clamp(&controlled->tactical_observation,
                                            raw_x, raw_z, controlled->x, controlled->z);
            if (rhythm) {
                /* step 4: toe-tap, or bounce when that is the legal one */
                if (!game->last_was_bounce) {
                    if (!start_bounce(game, team, controlled)) return 1;
                } else start_solo(game, controlled);
            } else if (team_has_ball && count_steps(game, step)) {
                if (team == 0) sync_selected_player(game);
                award_free(game, 1 - team, controlled->x, controlled->z, GAME_EVENT_FOUR_STEPS);
                return 1;
            }
        }
    } else if (busy && runs_through(controlled->action)) {
        run_through(game, team, player_idx, delta_time);   /* no stick: momentum carries him */
    } else {
        controlled->movement *= 0.2f;
    }

    if (team == 0) sync_selected_player(game);
    return 0;
}

static int step_human_actions(GameState *game, int team, int player_idx,
                              GameInput input)
{
    GamePlayer *controlled;
    int busy;
    int team_has_ball;
    float opp_goal_x = goal_x_of(team);

    if (player_idx < 0 || player_idx >= GAME_TEAM_SIZE) return 0;
    controlled = &game->players[team][player_idx];
    if (controlled->off) return 0;
    busy = player_busy(controlled);
    team_has_ball = (game->ball_team == team && game->ball_player == player_idx);

    if (game->restart_pending) {
        int solo_go = game->restart_type == GAME_RESTART_FREE && input.solo &&
                      team_has_ball &&
                      (game->mark_play_on ||
                       (team == 0 ? controlled->x < opp_goal_x - GAME_KICKOUT_LINE
                                  : controlled->x > opp_goal_x + GAME_KICKOUT_LINE));
        if (solo_go) {
            game->restart_pending = 0;            /* Solo & Go: toe-tap and play on */
            game->restart_type = GAME_RESTART_NONE;
            game->protect_time = 1.0f;
            start_solo(game, controlled);
            set_event(game, GAME_EVENT_SOLO_AND_GO);
        }
        input.handpass = 0;
        input.solo = 0;
        input.bounce = 0;
        if (game->restart_type == GAME_RESTART_PENALTY) {
            input.kick_high = input.kick_long = 0;
            if (input.kick) { input.kick = 0; input.kick_low = 1; }
        }
    }

    if (team_has_ball && !busy) {
        int action = restart_kick_action(game);
        int fe = input.power > 0.0f;
        float p = clampf(input.power, 0.0f, 1.0f);
        if (input.kick) {
            release_ball_team(game, team, player_idx,
                              fe ? 20.0f + 14.0f * p : 30.0f, fe ? 3.5f + 5.0f * p : 3.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe,
                              input.kick_type, input.one_two);
        } else if (input.kick_high) {
            release_ball_team(game, team, player_idx, 20.0f, 9.0f, input.curve,
                              GAME_EVENT_KICKED, action, fe, input.kick_type, input.one_two);
        } else if (input.kick_low) {
            release_ball_team(game, team, player_idx,
                              action == GAME_ACT_GROUND_KICK ? 27.0f : fe ? 30.0f : 34.0f,
                              action == GAME_ACT_GROUND_KICK ? 0.9f : fe ? 0.8f : -1.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe,
                              input.kick_type, input.one_two);
        } else if (input.kick_long) {
            release_ball_team(game, team, player_idx, fe ? 36.0f : 38.0f, fe ? 8.0f : 7.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe,
                              input.kick_type, input.one_two);
        } else if (input.handpass) {
            release_ball_team(game, team, player_idx, 13.0f, 2.0f, 0.0f,
                              GAME_EVENT_HANDPASSED, GAME_ACT_HANDPASS, fe, 0, input.one_two);
        } else if (input.solo && hands_free(controlled)) {
            start_solo(game, controlled);
        } else if (input.bounce && hands_free(controlled)) {
            if (!start_bounce(game, team, controlled)) return 1;
        }
    } else if (input.tackle && can_hit_him_bent(game, team, player_idx, 1.5f)) {
        hit_him_bent(game, team, player_idx);       /* bent over it, and side on to him */
    } else if (input.tackle && game->ball_team < 0 && !busy && shoulder_for_the_ball(game, team, player_idx)) {
        /* going for the same ball: in with the shoulder */
    } else if (input.tackle && game->ball_team == (1 - team) && !busy &&
               controlled->tackle_cooldown <= 0.0f && game->protect_time <= 0.0f &&
               !game->restart_pending &&
               distance_squared(controlled->x, controlled->z,
                                game->ball.x, game->ball.z) <= 2.5f * 2.5f) {
        float roll;
        GamePlayer *carrier = &game->players[1 - team][game->ball_player];
        float bx = controlled->x - carrier->x, bz = controlled->z - carrier->z;
        float bl = sqrtf(bx * bx + bz * bz);
        int call = game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                                    controlled->x, controlled->z, controlled->facing_x, controlled->facing_z);
        int heavy = carrier->action == GAME_ACT_SOLO || carrier->action == GAME_ACT_BOUNCE;
        begin_action(controlled, GAME_ACT_TACKLE);
        controlled->tackle_cooldown = 0.6f;
        if (game->tactical_ai) {        /* lands when he gets there, like everyone else's: land_tackle() */
            controlled->tackle_style = tackle_style_for(game, team, controlled, carrier);
            if (controlled->tackle_style == GAME_TACKLE_CHARGE)
                go_shoulder_to_shoulder(controlled, player_idx, carrier, game->ball_player, SHOULDER_WHOLE);
            controlled->tackle_due = bl < 3.2f && call != GAME_TACKLE_OK ? 2 : 1;
            return 0;
        }
        if (bl < 3.2f && call != GAME_TACKLE_OK) {
            separate_contact_pair(carrier, controlled, 0.90f, 0.50f);
            commit_foul(game, team, player_idx, game->ball_player, GAME_FOUL_TECHNICAL,
                        carrier->x, carrier->z,
                        call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND
                                                  : GAME_EVENT_TACKLE_SHOULDER);
            return 1;
        }
        roll = frand01(game);
        if (roll < 0.20f) {
            int foul = pick_cynical_foul(game);
            if (foul != GAME_FOUL_TECHNICAL) begin_action(controlled, GAME_ACT_TRIP);
            separate_contact_pair(carrier, controlled, 0.90f, 0.50f);
            commit_foul(game, team, player_idx, game->ball_player, foul,
                        game->ball.x, game->ball.z, GAME_EVENT_FOUL_TACKLE);
            return 1;
        }
        if (carrier->shielding && !heavy && roll > 0.35f) {
            separate_contact_pair(carrier, controlled, 0.96f, 0.35f);
            return 0;   /* shielded carrier holds off frontal barge */
        }
        if (game->shoulder_barge && !carrier->shielding && !heavy &&
            controlled->movement > 0.65f && roll > 0.55f && roll < 0.78f) {
            float spill = 4.5f;
            float stumble = 0.42f;
            SportsContestResult contest;
            if (gaelic_contest_impulse(game, carrier, controlled,
                                       SPORTS_CONTEST_SHOULDER, &contest)) {
                spill = 4.5f * clampf(contest.normal_impulse / 250.0f, 0.35f, 1.3f);
                stumble = 0.42f * contest.stumble;
            }
            separate_contact_pair(carrier, controlled, 1.02f, 0.72f);
            carrier->stumble_time = stumble;
            game->ball_team = -1;
            game->ball_player = -1;
            game->ball.velocity_x = controlled->facing_x * spill;
            game->ball.velocity_z = controlled->facing_z * spill;
            game->ball.velocity_y = 2.4f;
            game->ball.in_flight = 1;
            game->pickup_delay = 0.25f;
            game->event_team = team;
            set_event(game, GAME_EVENT_SHOULDER_BARGE);
            return 1;
        }
        if (roll < (heavy ? 0.90f : 0.75f)) {
            separate_contact_pair(carrier, controlled, 0.92f, 0.55f);
            game->ball_team = team;
            game->ball_player = player_idx;
            game->steps_carried = 0;
            game->last_was_bounce = 0;
            game->ball.velocity_x = 0.0f;
            game->ball.velocity_z = 0.0f;
            game->ball.velocity_y = 0.0f;
            game->last_touch_team = team;
            set_event(game, GAME_EVENT_TACKLE);
        }
    }

    if (input.special && !team_has_ball && !busy && player_idx != 0 &&
        !game->restart_pending && controlled->action == GAME_ACT_NONE) {
        begin_action(controlled, frand01(game) < 0.5f ? GAME_ACT_HOOK : GAME_ACT_HEAD_HIT);
        controlled->action_released = 0;
    }
    return 0;
}

static void finish_tactical_observation_tick(GameState *game, int early_return,
                                               const char *early_return_reason)
{
    int team, player;
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            tactical_observation_finish_tick(&game->players[team][player].tactical_observation,
                                             early_return, early_return_reason);
}

void game_update_two(GameState *game, const GameInput *home_in,
                     const GameInput *away_in, float delta_time)
{
    GameInput home = home_in ? *home_in : (GameInput){ 0 };
    GameInput away = away_in ? *away_in : (GameInput){ 0 };
    float release_flight_dt = -1.0f;
    int any_pickup;
    int t, p;

    if (delta_time <= 0.0f) return;
    if (delta_time > 0.1f) delta_time = 0.1f;

    game->tick_seconds = delta_time;
    game->tactical_tick++;
    for (t = 0; t < 2; ++t)
        for (p = 0; p < GAME_TEAM_SIZE; ++p)
            tactical_observation_begin_tick(&game->players[t][p].tactical_observation);

    for (t = 0; t < 2; ++t)
        for (p = 0; p < GAME_TEAM_SIZE; ++p) {
            GamePlayer *m = &game->players[t][p];
            m->vel_x = (m->x - m->last_x) / delta_time;
            m->vel_z = (m->z - m->last_z) / delta_time;
            /* Faster than anyone runs: he was placed there, not running. */
            if (m->vel_x * m->vel_x + m->vel_z * m->vel_z > 11.0f * 11.0f) m->vel_x = m->vel_z = 0.0f;
            if (game->ball_team == t && game->ball_player == p &&
                (m->last_x < GAME_PITCH_LENGTH * 0.5f) != (m->x < GAME_PITCH_LENGTH * 0.5f)) game->cross_z[t] = m->z;
            m->last_x = m->x;
            m->last_z = m->z;
        }

    game->human_team[0] = (home_in != NULL);
    game->human_team[1] = (away_in != NULL);

    if (home.kickout_plan >= 1 && home.kickout_plan <= 3) game->kickout_plan = home.kickout_plan;
    if (home.press_height >= 1 && home.press_height <= 3) game->press_height = home.press_height - 1;
    if (home.tactical_shape >= 1 && home.tactical_shape <= 3)
        game_set_tactical_shape(game, 0, home.tactical_shape - 1);
    if (away_in) {
        if (away.kickout_plan >= 1 && away.kickout_plan <= 3) game->kickout_plan = away.kickout_plan;
        if (away.press_height >= 1 && away.press_height <= 3) game->press_height = away.press_height - 1;
        if (away.tactical_shape >= 1 && away.tactical_shape <= 3)
            game_set_tactical_shape(game, 1, away.tactical_shape - 1);
    }
    if (game->mark_play_on && game->restart_pending && game->card_time <= 0.0f) {
        game->mark_clock -= delta_time;
        if (game->mark_clock <= 0.0f) {     /* Rule 4.16: he had 15 seconds; now it is the other side's free */
            game->mark_clock = 0.0f;
            game->mark_play_on = 0;
            if (game->ball_team >= 0) {
                award_free(game, 1 - game->ball_team, game->ball.x, game->ball.z, GAME_EVENT_MARK_EXPIRED);
                finish_tactical_observation_tick(game, 1, "mark ran out: free the other way");
                return;
            }
        }
    }
    if (game->contest_time > 0.0f) {
        game->contest_time -= delta_time;
        if (game->contest_time <= 0.0f) game->contest_grade = 0;
    }
    update_stamina(game, home_in ? &home : NULL, away_in ? &away : NULL, delta_time);

    if (game->ball_team >= 0 && (game->ball_team != game->prev_ball_team ||
                                 game->ball_player != game->prev_ball_player)) {
        game->steps_carried = 0;
        game->step_time = 0.0f;
        game->last_was_bounce = 0;
        game->kick_clean = 0;
        game->release_by_hand = 0;
        game->set_play_taker = -1;
        game->penalty_active = 0;
        /* How long this carrier means to run with it. Read from the generator without
         * advancing it, so choosing a run does not reshuffle every later roll. */
        game->carry_budget = CARRY_LEAST + CARRY_MORE * (float)((game->rng >> 9) & 255u) / 255.0f;
    }
    game->prev_ball_team = game->ball_team;
    game->prev_ball_player = game->ball_player;
    game->assist_target = home.pass_target - 1;
    if (game->protect_time > 0.0f) game->protect_time -= delta_time;
    update_discipline(game, delta_time);
    if (game->auto_subs_enabled && game->half >= 2 && !game->shootout_active)
        game_auto_substitute_tired(game, 1, 0.45f);
    if (game->restart_pending && game->card_time <= 0.0f && !restart_walking(game) && game->restart_clear)
        game->restart_time += delta_time;
    if (game->restart_pending && game->card_time > 0.0f) {
        home.kick = home.kick_high = home.kick_low = home.kick_long = 0;
        home.solo = home.handpass = 0;
        away.kick = away.kick_high = away.kick_low = away.kick_long = 0;
        away.solo = away.handpass = 0;
    }

    update_actions(game, delta_time, &release_flight_dt);
    sync_selected_player(game);

    if (home_in && step_human_move(game, 0, game->selected_player, home, delta_time)) {
        finish_tactical_observation_tick(game, 1,
            "home step_human_move returned early; remaining planners not run");
        return;
    }
    if (away_in && step_human_move(game, 1, game->team_selected[1], away, delta_time)) {
        finish_tactical_observation_tick(game, 1,
            "away step_human_move returned early; remaining planners not run");
        return;
    }

    if (game->throw_in_active) {
        if (game->ball_team >= 0 ||
            (!game->ball.in_flight && game->ball.height <= GAME_BALL_REST + 0.08f)) {
            game->throw_in_active = 0;
        } else if (game->throw_in_enforce) {
            int t, i, fouled = -1;
            for (t = 0; t < 2 && fouled < 0; t++) {
                for (i = 0; i < GAME_TEAM_SIZE; i++) {
                    if (game->players[t][i].off || i == game->throw_in_men[t][0] || i == game->throw_in_men[t][1]) continue;
                    if (game->players[t][i].x > 45.5f && game->players[t][i].x < 94.5f) {
                        fouled = 1 - t;
                        break;
                    }
                }
            }
            if (fouled >= 0) {
                game->throw_in_active = 0;
                award_free(game, fouled, GAME_PITCH_LENGTH * 0.5f, GAME_PITCH_WIDTH * 0.5f,
                           GAME_EVENT_THROW_IN_FOUL);
                finish_tactical_observation_tick(game, 1,
                    "throw-in early-entry foul returned before the remaining planners");
                return;
            }
        }
    }

    if (game->restart_pending) {
        if (game->restart_type == GAME_RESTART_PENALTY) {
            if (game->keeper_sweeper && game->ball_team >= 0) {
                int def_team = 1 - game->ball_team;
                const GameInput *din = (def_team == 0) ? home_in : away_in;
                GamePlayer *keeper = &game->players[def_team][0];
                float gx = goal_x_of(game->ball_team);
                float dir = game->ball_team == 0 ? -1.0f : 1.0f;
                if (din) {
                    if (din->move_z < -0.25f) game->keeper_guess = -1;
                    else if (din->move_z > 0.25f) game->keeper_guess = 1;
                    game->penalty_keeper_rush = (din->jockey || din->sprint) ? 1 : 0;
                } else if (game->restart_time > 0.35f && game->restart_time < 0.40f) {
                    game->penalty_keeper_rush = ((game->rng + (unsigned)game->fouls) & 1u) != 0u;
                }
                (void)keeper; (void)gx; (void)dir;
            }
            if (!staged_restart(game)) enforce_penalty_positions(game);
        }
        if (!staged_restart(game))
            clear_radius(game, game->ball_team, game->ball_player, game->ball.x,
                         game->ball.z, GAME_KICKOUT_ARC_RADIUS);
    }

    if (game->restart_pending && game->ball_team >= 0 &&
        ((game->ball_team == 1 && !away_in) ||
         (game->tactical_ai && game->ball_team == 0 && !home_in) ||
         (game->shootout_active && game->ball_team == 0 && !home_in)) &&
        game->restart_time > game_free_wait(game) && (game->restart_clear || !staged_restart(game)) &&
        (game->restart_type != GAME_RESTART_KICKOUT || !ko_applies(game, game->ball_team) || ko_ready(game, game->ball_team)) &&
        !player_busy(&game->players[game->ball_team][game->ball_player])) {
        int rteam = game->ball_team;
        GamePlayer *k = &game->players[rteam][game->ball_player];
        if (!game->shootout_active && game->restart_type == GAME_RESTART_FREE &&
            frand01(game) < 0.4f && game_distance_to_goal(rteam, k->x, k->z) > 45.0f) {
            game->restart_pending = 0;
            game->restart_type = GAME_RESTART_NONE;
            game->protect_time = 1.0f;
            start_solo(game, k);
            set_event(game, GAME_EVENT_SOLO_AND_GO);
        } else {
            cpu_kick_in(game, rteam);
        }
    }

    if (home_in && step_human_actions(game, 0, game->selected_player, home)) {
        finish_tactical_observation_tick(game, 1,
            "home step_human_actions returned early; remaining planners not run");
        return;
    }
    if (away_in && step_human_actions(game, 1, game->team_selected[1], away)) {
        finish_tactical_observation_tick(game, 1,
            "away step_human_actions returned early; remaining planners not run");
        return;
    }

    update_arc_spell(game, delta_time);
    update_tackles(game, delta_time);
    update_cpu_players(game, delta_time);
    if (game->restart_pending) prepare_restart(game, delta_time);

    {
        GaaPossessionTick poss;
        int carrier_ok = game->ball_team >= 0 && game->ball_player >= 0;
        int cpu_side = carrier_ok && ((game->ball_team == 1 && !away_in) ||
                         (game->tactical_ai && game->ball_team == 0 && !home_in));
        gaa_possession_tick(game->cpu_possession_time, game->team_possession_time[0],
                            game->team_possession_time[1],
                            carrier_ok ? game->ball_team : 0, carrier_ok, cpu_side,
                            delta_time, &poss);
        game->cpu_possession_time = poss.cpu_time;
        game->team_possession_time[0] = poss.team_time[0];
        game->team_possession_time[1] = poss.team_time[1];
        if (poss.step_carrier)
            update_cpu_carrier_team(game, game->ball_team, delta_time);
    }

    update_scramble(game, delta_time);
    apply_running_inertia(game, delta_time);
    apply_shoves(game, delta_time);
    update_shoulders(game, delta_time);
    hold_the_ring(game);
    if (!game->restart_pending) resolve_player_collisions(game);
    if (!game->restart_pending) ease_bodies_apart(game, delta_time);
    last_three_stay(game);

    any_pickup = home.pickup || (away_in && away.pickup);
    update_ball(game, delta_time, release_flight_dt, any_pickup);
    off_the_man_standing_in(game, delta_time);
    if (game->advantage_enabled) update_advantage(game, delta_time);
    if (game->enforce_three_v_three && !game->restart_pending &&
        game->restart_type != GAME_RESTART_THROW_IN)
        check_three_v_three(game, delta_time);
    update_referee(game, delta_time);
    sync_selected_player(game);

    if (game->event_time > 0.0f) {
        game->event_time -= delta_time;
        if (game->event_time <= 0.0f) game->event = GAME_EVENT_NONE;
    }
    finish_tactical_observation_tick(game, 0, NULL);
}

static void fixed_tick(void *ctx, const void *home, const void *away, float dt)
{
    game_update_two((GameState *)ctx, (const GameInput *)home, (const GameInput *)away, dt);
}

int game_step_fixed(GameState *game, const GameInput *home_in,
                    const GameInput *away_in, float frame_dt, float *accumulator)
{
    if (!game) return 0;
    return gaa_drive_fixed_step(game, home_in, away_in, frame_dt, accumulator,
                                game->sim_paused, &game->sim_dropped_steps,
                                &game->sim_last_dropped_steps, &game->sim_dropped_seconds,
                                fixed_tick);
}

void game_update(GameState *game, GameInput input, float delta_time)
{
    game_update_two(game, &input, NULL, delta_time);
}

const char *game_team_name(int team_index)
{
    return gaa_team_name(team_index);
}

const char *game_player_role(int player_index)
{
    return gaa_player_role(player_index);
}

const char *game_event_text(GameEvent event)
{
    switch (event) {
        case GAME_EVENT_KICKED: return "Kick";
        case GAME_EVENT_HANDPASSED: return "Hand pass";
        case GAME_EVENT_SOLOED: return "Solo";
        case GAME_EVENT_BOUNCED: return "Bounce";
        case GAME_EVENT_ILLEGAL_BOUNCE: return "Foul: double bounce - free";
        case GAME_EVENT_FOUR_STEPS: return "Free - overcarrying (too many steps)";
        case GAME_EVENT_POINT: return "Point!";
        case GAME_EVENT_GOAL: return "Goal!";
        case GAME_EVENT_BALL_OUT: return "Ball out - restart";
        case GAME_EVENT_TACKLE: return "Clean tackle!";
        case GAME_EVENT_SHORT_KICKOUT: return "Short kick-out - turnover";
        case GAME_EVENT_HIGH_FIELD: return "Great high field!";
        case GAME_EVENT_PICKUP: return "Toe lift!";
        case GAME_EVENT_TWO_POINT: return "TWO-POINTER! (outside the 40m arc)";
        case GAME_EVENT_WIDE: return "Wide - kick-out";
        case GAME_EVENT_FREE: return "Free kick";
        case GAME_EVENT_FOUL_TACKLE: return "Foul tackle - free kick";
        case GAME_EVENT_SIDELINE: return "Sideline kick";
        case GAME_EVENT_FORTY_FIVE: return "45m free (one point)";
        case GAME_EVENT_KICKOUT: return "Kick-out";
        case GAME_EVENT_KICKOUT_SHORT: return "Kick-out short of the 40m arc - free";
        case GAME_EVENT_KICKOUT_TOUCHED: return "Kick-out played inside the arc - free";
        case GAME_EVENT_PENALTY: return "PENALTY! (11m, off the ground)";
        case GAME_EVENT_PENALTY_SAVED: return "Penalty saved!";
        case GAME_EVENT_THROW_IN: return "Throw-in (1 v 1)";
        case GAME_EVENT_SOLO_AND_GO: return "Solo & Go!";
        case GAME_EVENT_THREE_V_THREE: return "Free - not four back and three up";
        case GAME_EVENT_YELLOW_CARD: return "YELLOW CARD - caution";
        case GAME_EVENT_BLACK_CARD: return "BLACK CARD - 10 minutes in the sin bin";
        case GAME_EVENT_RED_CARD: return "RED CARD - sent off!";
        case GAME_EVENT_SECOND_YELLOW: return "Second card - RED, sent off!";
        case GAME_EVENT_BLACK_PENALTY: return "BLACK CARD + PENALTY (goal chance denied)";
        case GAME_EVENT_ADVANCED_MARK: return "ADVANCED MARK! (kick or play on)";
        case GAME_EVENT_KICKOUT_MARK: return "Kick-out mark (kick or play on)";
        case GAME_EVENT_DISSENT: return "Dissent! Free brought forward 50m";
        case GAME_EVENT_TOO_CLOSE: return "Too close! Free brought forward 50m";
        case GAME_EVENT_BACK_PASS: return "Back pass to the keeper - free";
        case GAME_EVENT_SIN_BIN_OVER: return "Sin bin over - back to 15";
        case GAME_EVENT_BREAKING_BALL: return "Broke! The high ball spills";
        case GAME_EVENT_TACKLE_BEHIND: return "Free - tackle from behind";
        case GAME_EVENT_TACKLE_SHOULDER: return "Free - over the shoulder";
        case GAME_EVENT_HAND_GOAL: return "No goal - from the hand";
        case GAME_EVENT_GROUND_HAND: return "Free - hand on the ball on the ground";
        case GAME_EVENT_PUSHED: return "Free - pushed as he bent for the ball";
        case GAME_EVENT_OVERHELD: return "Free - surrounded, and held it too long";
        case GAME_EVENT_MARK_EXPIRED: return "Free - too long over the mark";
        case GAME_EVENT_SQUARE_BALL: return "Free - square ball (inside small rectangle)";
        case GAME_EVENT_KEEPER_SAVE: return "Save by the goalkeeper!";
        case GAME_EVENT_KICK_BLOCKED: return "Blocked!";
        case GAME_EVENT_PUNCHED: return "Punched clear!";
        case GAME_EVENT_PALMED_DOWN: return "Palmed down to a man in space";
        case GAME_EVENT_PALMED: return "A hand to it at goal!";
        case GAME_EVENT_POST_HIT: return "Off the upright / crossbar!";
        case GAME_EVENT_SHOULDER_BARGE: return "Shoulder barge - ball spills!";
        case GAME_EVENT_ADVANTAGE: return "Advantage - play on!";
        case GAME_EVENT_ADVANTAGE_CALLBACK: return "No advantage - back for free";
        case GAME_EVENT_SUBSTITUTION: return "Substitution - fresh legs on";
        case GAME_EVENT_BLOOD_SUB: return "Blood sub - temporary replacement";
        case GAME_EVENT_EXTRA_TIME: return "Level after 70 - Extra Time!";
        case GAME_EVENT_SHOOTOUT: return "Still level - Penalty shootout!";
        case GAME_EVENT_SHOOTOUT_WIN: return "Shootout winner decided!";
        case GAME_EVENT_THROW_IN_FOUL: return "Free - early entry at throw-in";
        default: return "";
    }
}

const char *game_ai_intent_name(GameAiIntent intent)
{
    switch (intent) {
        case GAME_AI_HOLD_RESTART: return "hold_restart";
        case GAME_AI_KICKOUT_ARC_CLEAR: return "kickout_arc_clear";
        case GAME_AI_KICKOUT_RECEIVER: return "kickout_receiver";
        case GAME_AI_KICKOUT_PRESS: return "kickout_press";
        case GAME_AI_CONTEST_LOOSE: return "contest_loose";
        case GAME_AI_PRESS_CARRIER: return "press_carrier";
        case GAME_AI_MARK_GOALSIDE: return "mark_goalside";
        case GAME_AI_SUPPORT_CLOSE: return "support_close";
        case GAME_AI_SUPPORT_DEEP: return "support_deep";
        case GAME_AI_FORMATION: return "formation";
        case GAME_AI_CARRY_SOLO_OR_BOUNCE: return "carry_solo_or_bounce";
        case GAME_AI_CARRY_ADVANCE: return "carry_advance";
        case GAME_AI_CARRY_HOLD_HALF: return "carry_hold_half";
        case GAME_AI_SHOOT: return "shoot";
        case GAME_AI_HANDPASS: return "handpass";
        case GAME_AI_KICKPASS: return "kickpass";
        default: return "none";
    }
}

int game_radar_point(float x, float z, int attacking_team, int mode, float *u, float *v)
{
    float half = GAME_PITCH_LENGTH * 0.5f;
    float px = attacking_team == 1 ? (GAME_PITCH_LENGTH - x) : x;
    float pz = attacking_team == 1 ? (GAME_PITCH_WIDTH - z) : z;
    float nx, nz;
    int inside;
    if (mode == GAME_RADAR_ATTACKING) {
        nx = (px - half) / half;
        nz = pz / GAME_PITCH_WIDTH;
        inside = (px >= half - 0.01f && px <= GAME_PITCH_LENGTH + 0.01f &&
                  pz >= -0.01f && pz <= GAME_PITCH_WIDTH + 0.01f);
    } else {
        nx = px / GAME_PITCH_LENGTH;
        nz = pz / GAME_PITCH_WIDTH;
        inside = (px >= -0.01f && px <= GAME_PITCH_LENGTH + 0.01f &&
                  pz >= -0.01f && pz <= GAME_PITCH_WIDTH + 0.01f);
    }
    if (u) *u = clampf(nx, 0.0f, 1.0f);
    if (v) *v = clampf(nz, 0.0f, 1.0f);
    return inside;
}

void game_build_render_snapshot(const GameState *sim, float alpha,
                                const GaaRenderConfig *cfg,
                                GaaWeatherMode weather,
                                float match_clock, float crowd_excite,
                                GaaRenderSnapshot *out)
{
    int t, i;
    if (!sim || !out) return;
    gaa_render_snapshot_init(out, GAA_SPORT_GAELIC_FOOTBALL, alpha, weather, cfg);
    out->match_clock = match_clock;
    out->half = sim->half;
    out->home_team = sim->home_team;
    out->away_team = sim->away_team;
    for (t = 0; t < 2; t++) {
        out->team_goals[t] = sim->team_goals[t];
        out->team_points[t] = sim->team_points[t];
        out->team_two_pointers[t] = sim->team_two_pointers[t];
        out->selected_player[t] = sim->team_selected[t];
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &sim->players[t][i];
            GaaRenderPlayerSnapshot *dst = &out->players[t][i];
            dst->x = p->x;
            dst->z = p->z;
            dst->facing_x = p->facing_x;
            dst->facing_z = p->facing_z;
            dst->movement = p->movement;
            dst->jump_time = p->jump_time;
            dst->action = p->action;
            dst->action_time = p->action_time;
            dst->stamina = p->stamina;
            dst->grass_stain = 0.0f;
            dst->yellow = p->yellow;
            dst->black = p->black;
            dst->off = p->off;
            dst->selected = (t == 0 && i == sim->selected_player) ||
                            (sim->human_team[t] && i == sim->team_selected[t]);
            dst->has_ball = (sim->ball_team == t && sim->ball_player == i);
        }
    }
    out->ball_team = sim->ball_team;
    out->ball_player = sim->ball_player;
    out->steps_carried = sim->steps_carried;
    out->step_ring = game_step_ring(sim);
    out->restart_pending = sim->restart_pending;
    out->restart_type = sim->restart_type;
    out->crowd_excitement = crowd_excite < 0.0f ? 0.0f : (crowd_excite > 1.0f ? 1.0f : crowd_excite);
    out->ball.x = sim->ball.x;
    out->ball.z = sim->ball.z;
    out->ball.height = sim->ball.height;
    out->ball.vx = sim->ball.velocity_x;
    out->ball.vz = sim->ball.velocity_z;
    out->ball.vy = sim->ball.velocity_y;
    out->ball.in_flight = sim->ball.in_flight;
    out->ball.on_hurley = 0;
    out->referee.x = sim->referee.x;
    out->referee.z = sim->referee.z;
    out->referee.facing_x = sim->referee.facing_x;
    out->referee.facing_z = sim->referee.facing_z;
    out->referee.movement = sim->referee.movement;
    out->referee.signal = sim->referee.signal;
    out->referee.signal_time = sim->referee.signal_time;
    out->referee.signal_dir = sim->referee.signal_dir;
}

void game_set_wind(GameState *game, float wind_x, float wind_z)
{
    if (!game) return;
    game->wind_x = wind_x;
    game->wind_z = wind_z;
    game->wind_enabled = (fabsf(wind_x) > 0.01f || fabsf(wind_z) > 0.01f) ? 1 : 0;
}

void game_measure_spacing(const GameState *game, GameSpacingTelemetry *out)
{
    int t, i, t2, j, count = 0;
    float nn_sum = 0.0f;
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!game) return;
    for (t = 0; t < 2; t++) {
        float min_x = 1e9f, max_x = -1e9f, min_z = 1e9f, max_z = -1e9f;
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &game->players[t][i];
            float dx, dz, db, best = 1e9f;
            if (p->off) continue;
            dx = p->x - game->ball.x;
            dz = p->z - game->ball.z;
            db = sqrtf(dx * dx + dz * dz);
            if (db <= 5.0f) out->players_within_5m_of_ball++;
            if (db <= 10.0f) out->players_within_10m_of_ball++;
            if (p->x < min_x) min_x = p->x;
            if (p->x > max_x) max_x = p->x;
            if (p->z < min_z) min_z = p->z;
            if (p->z > max_z) max_z = p->z;
            for (t2 = 0; t2 < 2; t2++) {
                for (j = 0; j < GAME_TEAM_SIZE; j++) {
                    const GamePlayer *q = &game->players[t2][j];
                    float d;
                    if ((t2 == t && j == i) || q->off) continue;
                    d = sqrtf((p->x - q->x) * (p->x - q->x) + (p->z - q->z) * (p->z - q->z));
                    if (d < best) best = d;
                }
            }
            if (best < 1e8f) {
                nn_sum += best;
                count++;
            }
        }
        out->team_longitudinal_spread_m[t] = max_x > min_x ? max_x - min_x : 0.0f;
        out->team_lateral_spread_m[t] = max_z > min_z ? max_z - min_z : 0.0f;
    }
    out->mean_nearest_neighbour_m = count > 0 ? nn_sum / (float)count : 0.0f;
}

uint32_t game_state_hash(const GameState *game)
{
    uint32_t h = 2166136261u;
    int t, i;
    if (!game) return h;
    h = gaa_fnv_i32(h, game->selected_player);
    h = gaa_fnv_i32(h, game->team_selected[0]);
    h = gaa_fnv_i32(h, game->team_selected[1]);
    h = gaa_fnv_i32(h, game->home_team);
    h = gaa_fnv_i32(h, game->away_team);
    h = gaa_fnv_i32(h, game->ball_team);
    h = gaa_fnv_i32(h, game->ball_player);
    h = gaa_fnv_i32(h, game->team_goals[0]);
    h = gaa_fnv_i32(h, game->team_goals[1]);
    h = gaa_fnv_i32(h, game->team_points[0]);
    h = gaa_fnv_i32(h, game->team_points[1]);
    h = gaa_fnv_i32(h, game->team_two_pointers[0]);
    h = gaa_fnv_i32(h, game->team_two_pointers[1]);
    h = gaa_fnv_i32(h, game->fouls);
    h = gaa_fnv_i32(h, game->half);
    h = gaa_fnv_i32(h, (int)game->event);
    h = gaa_fnv_i32(h, game->event_team);
    h = gaa_fnv_i32(h, game->restart_pending);
    h = gaa_fnv_i32(h, game->restart_type);
    h = gaa_fnv_i32(h, game->steps_carried);
    h = gaa_fnv_i32(h, game->last_was_bounce);
    h = gaa_fnv_u32(h, game->rng);
    h = gaa_fnv_f32(h, game->wind_x);
    h = gaa_fnv_f32(h, game->wind_z);
    h = gaa_fnv_f32(h, game->ball.x);
    h = gaa_fnv_f32(h, game->ball.z);
    h = gaa_fnv_f32(h, game->ball.height);
    h = gaa_fnv_f32(h, game->ball.velocity_x);
    h = gaa_fnv_f32(h, game->ball.velocity_z);
    h = gaa_fnv_f32(h, game->ball.velocity_y);
    h = gaa_fnv_i32(h, game->ball.in_flight);
    for (t = 0; t < 2; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &game->players[t][i];
            h = gaa_fnv_f32(h, p->x);
            h = gaa_fnv_f32(h, p->z);
            h = gaa_fnv_f32(h, p->facing_x);
            h = gaa_fnv_f32(h, p->facing_z);
            h = gaa_fnv_f32(h, p->stamina);
            h = gaa_fnv_i32(h, p->action);
            h = gaa_fnv_f32(h, p->action_time);
            h = gaa_fnv_i32(h, p->off);
        }
    }
    return h;
}
