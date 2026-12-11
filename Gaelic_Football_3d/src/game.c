#include "game.h"
#include "gaa_common.h"
#include "gaa_netplay.h"
#include "gaelic_keeper.h"
#include "sports_sim_adapter.h"
#include "ball_physics.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

/* #781: the ball model is shared (shared/sports_core/ball_physics.c). Gaelic
 * ships with the parameter set that reproduces its previous flight exactly; the
 * data file can override it without a rebuild, and a rejected file leaves the
 * defaults in place rather than half-applying. */
static SportsBallParams gameBallParams;
static int gameBallParamsReady;
static unsigned game_ball_params_generation;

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
#define CPU_CARRY_SPEED 7.6f
#define AI_CHASE_FAR 7.25f          /* closing on a human carrier, still not a sprint past him */
#define AI_CHASE_NEAR 6.35f         /* inside 8 m: hold, do not outrun the man on the ball */
#define HIGH_FIELD_RADIUS 2.1f
#define HIGH_FIELD_REACH 4.2f
#define KICKER_PICKUP_GUARD 3.5f
#define CPU_TACKLE_RANGE 2.05f
#define CPU_TACKLE_COMMIT_TIME 0.70f
#define JOCKEY_SPEED 5.4f
#define STAMINA_DRAIN 0.048f        /* full bar lasts about 20 s of sprinting */
#define PICKUP_ANIMATION_TIME 0.45f
#define FOOT_PICKUP_RADIUS 1.6f

static float clampf(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static float distance_squared(float x1, float z1, float x2, float z2)
{
    float dx = x2 - x1;
    float dz = z2 - z1;
    return dx * dx + dz * dz;
}

static float segment_closest_fraction(float x1, float z1, float x2, float z2,
                                      float px, float pz)
{
    float dx = x2 - x1;
    float dz = z2 - z1;
    float length_squared = dx * dx + dz * dz;
    if (length_squared < 0.0001f) return 0.0f;
    return clampf(((px - x1) * dx + (pz - z1) * dz) / length_squared,
                  0.0f, 1.0f);
}

static void ball_landing_position(const GameState *game,
                                 float *landing_x, float *landing_z)
{
    float discriminant = game->ball.velocity_y * game->ball.velocity_y +
        2.0f * GAME_BALL_GRAVITY * fmaxf(game->ball.height - GAME_BALL_REST, 0.0f);
    float time = (game->ball.velocity_y + sqrtf(discriminant)) /
                 GAME_BALL_GRAVITY;
    if (time < 0.0f) time = 0.0f;
    if (time > 3.0f) time = 3.0f;
    *landing_x = clampf(game->ball.x + game->ball.velocity_x * time,
                        1.0f, GAME_PITCH_LENGTH - 1.0f);
    *landing_z = clampf(game->ball.z + game->ball.velocity_z * time,
                        1.0f, GAME_PITCH_WIDTH - 1.0f);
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
    case GAME_EVENT_BACK_PASS: case GAME_EVENT_DISSENT:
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
            member->stamina = 1.0f;
            member->stumble_time = 0.0f;
            member->shielding = 0;
            member->give_and_go_time = 0.0f;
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
    game->prev_ball_team = team;
    game->prev_ball_player = player;
    game->penalty_active = 0;
    game->kick_clean = 0;
    game->kick_no_two = 0;
    game->protect_time = 0.0f;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
}

void game_init(GameState *game)
{
    memset(game, 0, sizeof *game);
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
    reset_positions(game);
    reset_ball(game, 0, game->selected_player);
    sync_selected_player(game);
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

int game_carrier_steps(const GameState *game) { return game->steps_carried; }

/* Ring colour from the steps taken since the last solo, bounce or catch. */
int game_step_ring(const GameState *game)
{
    return gaa_step_ring(game->steps_carried, game->step_time);
}

/* The T helper fires on step 4: three steps done and most of the fourth,
 * or four steps already taken. It does not run unless solo_rhythm is on. */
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
    return sqrtf(distance_squared(x, z, goal_x_of(team), GAME_PITCH_WIDTH * 0.5f));
}

static float frand01(GameState *game)
{
    if (game->use_shared_contracts) return sports_rng_f01(&game->rng);
    game->rng = game->rng * 1664525u + 1013904223u;
    return (float)((game->rng >> 8) & 0xFFFFu) / 65535.0f;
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
    game->kick_no_two = is_restart &&
                        (restart_type == GAME_RESTART_FORTY_FIVE || game->mark_play_on);
    game->mark_play_on = 0;
    game->square_ball_team = -1;
    game->square_ball_set_play = is_restart;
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
    a->x = clampf(a->x - (nx + tx) * push * bias_a, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    a->z = clampf(a->z - (nz + tz) * push * bias_a, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    b->x = clampf(b->x + (nx + tx) * push * (1.0f - bias_a), 1.0f, GAME_PITCH_LENGTH - 1.0f);
    b->z = clampf(b->z + (nz + tz) * push * (1.0f - bias_a), 1.0f, GAME_PITCH_WIDTH - 1.0f);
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
                float dx, dz, bias;
                int a_carrier, b_carrier;
                if (b->off) continue;
                b_active = (game->ball_team == tj && game->ball_player == pj) ||
                           b->action == GAME_ACT_TACKLE || b->action == GAME_ACT_TRIP ||
                           b->shielding || b->stumble_time > 0.0f;
                if (!a_active && !b_active) continue;
                dx = b->x - a->x;
                dz = b->z - a->z;
                if (dx * dx + dz * dz >= GAME_PLAYER_MIN_SEP * GAME_PLAYER_MIN_SEP) continue;
                a_carrier = (game->ball_team == ti && game->ball_player == pi);
                b_carrier = (game->ball_team == tj && game->ball_player == pj);
                bias = 0.5f;
                if (a->stumble_time > 0.0f && b->stumble_time <= 0.0f) bias = 0.75f;
                else if (b->stumble_time > 0.0f && a->stumble_time <= 0.0f) bias = 0.25f;
                else if (a_carrier && !b_carrier) bias = 0.30f;
                else if (b_carrier && !a_carrier) bias = 0.70f;
                separate_contact_pair(a, b, GAME_PLAYER_MIN_SEP, bias);
            }
        }
    }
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
    float dir = team == 0 ? 1.0f : -1.0f;
    float ox = team == 0 ? GAME_KICKOUT_LINE : GAME_PITCH_LENGTH - GAME_KICKOUT_LINE;
    if (plan == 1) { *x = ox + dir * 27.0f; *z = team == 0 ? 18.0f : GAME_PITCH_WIDTH - 18.0f; }
    else if (plan == 3) { *x = ox + dir * 36.0f; *z = team == 0 ? 74.0f : GAME_PITCH_WIDTH - 74.0f; }
    else { *x = ox + dir * 52.0f; *z = GAME_PITCH_WIDTH * 0.5f; }
    *x = clampf(*x, 2.0f, GAME_PITCH_LENGTH - 2.0f);
    *z = clampf(*z, 2.0f, GAME_PITCH_WIDTH - 2.0f);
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

static int player_busy(const GamePlayer *player)
{
    return player->action != GAME_ACT_NONE && player->action != GAME_ACT_SOLO &&
           player->action != GAME_ACT_BOUNCE;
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

/* ------------------------------------------------------------------------
 * Restarts: kick-outs, frees, sidelines, 45s, penalties, throw-in
 * ---------------------------------------------------------------------- */
static void clear_radius(GameState *game, int kicker_team, int kicker,
                         float cx, float cz, float radius)
{
    int team, player;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            float dx, dz, distance;
            if (team == kicker_team && player == kicker) continue;
            if (game->restart_type == GAME_RESTART_PENALTY && player == 0 &&
                team != kicker_team) continue;        /* keeper stays on the line */
            dx = member->x - cx;
            dz = member->z - cz;
            distance = sqrtf(dx * dx + dz * dz);
            if (distance < radius) {
                float angle = distance > 0.01f ? atan2f(dz, dx) : 0.0f;
                member->x = clampf(cx + cosf(angle) * (radius + 1.0f), 1.0f,
                                   GAME_PITCH_LENGTH - 1.0f);
                member->z = clampf(cz + sinf(angle) * (radius + 1.0f), 1.0f,
                                   GAME_PITCH_WIDTH - 1.0f);
            }
        }
    }
}

static void enforce_penalty_positions(GameState *game)
{
    int kicker_team = game->ball_team;
    float gx = goal_x_of(kicker_team);
    int team, player;
    if (kicker_team < 0) return;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            if (team == kicker_team && player == game->ball_player) continue;
            if (team != kicker_team && player == 0) {
                float rush_max = game->penalty_keeper_rush ? 3.2f : 0.0f;
                float dir = kicker_team == 0 ? -1.0f : 1.0f;
                if (rush_max > 0.0f) {
                    float cur = fabsf(member->x - gx);
                    if (cur > rush_max) cur = rush_max;
                    member->x = gx + dir * cur;
                } else {
                    member->x = gx;          /* goalkeeper on the goal line */
                }
                member->z = GAME_PITCH_WIDTH * 0.5f + (float)game->keeper_guess * 0.45f;
                member->facing_x = dir;
                member->facing_z = 0.0f;
                continue;
            }
            if (fabsf(member->x - gx) < 21.0f)  /* outside the 20m line */
                member->x = gx + (kicker_team == 0 ? -21.0f : 21.0f);
        }
    }
}

static void place_restart(GameState *game, int team, int kicker, float x,
                          float z, int restart_type)
{
    GamePlayer *member = &game->players[team][kicker];
    int t, p;
    for (t = 0; t < 2; t++)
        for (p = 0; p < GAME_TEAM_SIZE; p++) {
            if (game->players[t][p].off) continue;
            game->players[t][p].action = GAME_ACT_NONE;
            game->players[t][p].jump_time = 0.0f;
        }
    member->x = x;
    member->z = z;
    member->facing_x = team == 0 ? 1.0f : -1.0f;
    member->facing_z = 0.0f;
    member->movement = 0.0f;
    game->ball_team = team;
    game->ball_player = kicker;
    game->ball.x = x;
    game->ball.z = z;
    game->ball.height = restart_type == GAME_RESTART_PENALTY ? GAME_BALL_REST : 1.05f;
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
    if (restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
    clear_radius(game, team, kicker, x, z, GAME_KICKOUT_ARC_RADIUS);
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
    float x = team == 0 ? GAME_KICKOUT_LINE : GAME_PITCH_LENGTH - GAME_KICKOUT_LINE;
    game->event_team = team;
    place_restart(game, team, 0, x, GAME_PITCH_WIDTH * 0.5f, GAME_RESTART_KICKOUT);
}

static void award_penalty(GameState *game, int team)
{
    float gx = goal_x_of(team);
    float x = gx + (team == 0 ? -GAME_PENALTY_SPOT : GAME_PENALTY_SPOT);
    int kicker = nearest_player_of(game, team, x, GAME_PITCH_WIDTH * 0.5f, 1);
    game->event_team = team;
    game->restart_type = GAME_RESTART_PENALTY;
    place_restart(game, team, kicker, x, GAME_PITCH_WIDTH * 0.5f, GAME_RESTART_PENALTY);
    set_event(game, GAME_EVENT_PENALTY);
}

/* Free kick to `team` where the foul happened. */
static void award_free(GameState *game, int team, float x, float z, GameEvent event)
{
    int kicker;
    x = clampf(x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    z = clampf(z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    kicker = nearest_player_of(game, team, x, z, 1);
    game->fouls++;
    game->event_team = team;
    place_restart(game, team, kicker, x, z, GAME_RESTART_FREE);
    set_event(game, event);
}

static void foul_on_carrier(GameState *game, int fouled_team, float x, float z,
                            GameEvent event)
{
    if (in_large_rectangle(1 - fouled_team, x, z)) award_penalty(game, fouled_team);
    else award_free(game, fouled_team, x, z, event);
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

static void bench_spot(int team, int idx, int off, float *x, float *z)
{
    gaa_bench_spot(team, idx, off, x, z);
}

static void issue_card(GameState *game, int team, int idx, int card, int with_penalty)
{
    GamePlayer *p = &game->players[team][idx];
    int second = 0;
    GameEvent ev;
    gaa_apply_card_state(&p->yellow, &p->black, &p->off, &p->sin_bin,
                         game->sin_bin_seconds, card, &card, &second);
    p->action = GAME_ACT_NONE;
    game->card_type = card;
    game->card_team = team;
    game->card_player = idx;
    game->card_second_yellow = second;
    game->card_time = 3.0f;
    game->cards_given[team][card]++;
    {   /* referee comes in from wherever he was */
        GameOfficial *ref = &game->referee;
        float dx = ref->x - p->x, dz = ref->z - p->z, d = sqrtf(dx * dx + dz * dz);
        if (d > 9.0f) { ref->x = p->x + dx / d * 9.0f; ref->z = p->z + dz / d * 9.0f; }
    }
    ev = second ? GAME_EVENT_SECOND_YELLOW :
         card == GAME_CARD_YELLOW ? GAME_EVENT_YELLOW_CARD :
         card == GAME_CARD_BLACK ? (with_penalty ? GAME_EVENT_BLACK_PENALTY : GAME_EVENT_BLACK_CARD) :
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
static void commit_foul(GameState *game, int off_team, int off_idx, int victim,
                        int foul, float x, float z, GameEvent call)
{
    GamePlayer *o = &game->players[off_team][off_idx];
    int fouled = 1 - off_team, card = GAME_CARD_NONE, pen = 0;
    int keep_action = o->action;
    float keep_time = o->action_time;
    o->fouls_committed++;
    if (off_idx == 0 && foul != GAME_FOUL_STRIKE) foul = GAME_FOUL_TECHNICAL;  /* keepers: free only */
    game->last_foul_type = foul;
    switch (foul) {
    case GAME_FOUL_STRIKE: card = GAME_CARD_RED; break;
    case GAME_FOUL_PULL_DOWN: case GAME_FOUL_TRIP:
        card = GAME_CARD_BLACK;
        if (game_goal_chance_zone(fouled, x, z)) pen = 1;      /* black card + penalty */
        break;
    default:
        if (o->fouls_committed % 3 == 0) card = GAME_CARD_YELLOW;  /* persistent fouling */
        break;
    }
    if (in_large_rectangle(off_team, x, z)) pen = 1;
    if (game->advantage_enabled && !pen && foul == GAME_FOUL_TECHNICAL &&
        game->ball_team == fouled && game->advantage_team < 0 &&
        !game->restart_pending) {
        game->advantage_team = fouled;
        game->advantage_time = 2.5f;
        game->advantage_x = clampf(x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        game->advantage_z = clampf(z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        game->advantage_foul = foul;
        game->protect_time = 0.85f;
        game->event_team = fouled;
        set_event(game, GAME_EVENT_ADVANTAGE);
        o->action = keep_action;
        o->action_time = keep_time;
        o->action_released = 1;
        return;
    }
    if (pen) award_penalty(game, fouled);
    else award_free(game, fouled, x, z, call);
    o->action = keep_action;            /* keep the offender's swing / trip playing */
    o->action_time = keep_time;
    o->action_released = 1;
    if (foul != GAME_FOUL_TECHNICAL && victim >= 0 && victim < GAME_TEAM_SIZE &&
        !game->players[fouled][victim].off)
        begin_action(&game->players[fouled][victim], GAME_ACT_FALL);
    if (card != GAME_CARD_NONE) issue_card(game, off_team, off_idx, card, pen);
    if (!pen && game->dissent_chance > 0.0f && frand01(game) < game->dissent_chance)
        apply_dissent(game, fouled);
}

static void update_advantage(GameState *game, float delta_time)
{
    int team;
    float prog;
    if (game->advantage_team < 0 || game->advantage_time <= 0.0f) return;
    if (game->restart_pending) {
        game->advantage_team = -1;
        game->advantage_time = 0.0f;
        return;
    }
    team = game->advantage_team;
    /* Clear advantage if the team gained clean attacking headway (>= 8 m toward goal). */
    if (game->ball_team == team && game->ball_player >= 0) {
        const GamePlayer *c = &game->players[team][game->ball_player];
        prog = (team == 0) ? (c->x - game->advantage_x) : (game->advantage_x - c->x);
        if (prog >= 8.0f) {
            game->advantage_team = -1;
            game->advantage_time = 0.0f;
            return;
        }
    }
    /* Call back if opposition won possession or window expired without clean progress. */
    game->advantage_time -= delta_time;
    if (game->ball_team == (1 - team) || game->advantage_time <= 0.0f) {
        float fx = game->advantage_x;
        float fz = game->advantage_z;
        game->advantage_team = -1;
        game->advantage_time = 0.0f;
        award_free(game, team, fx, fz, GAME_EVENT_ADVANTAGE_CALLBACK);
    }
}

static int pick_cynical_foul(GameState *game)
{
    float r = frand01(game);
    return r < 0.80f ? GAME_FOUL_TECHNICAL : r < 0.91f ? GAME_FOUL_PULL_DOWN : GAME_FOUL_TRIP;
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
    if (game->card_time > 0.0f) {
        game->card_time -= delta_time;
        if (game->card_time < 0.0f) game->card_time = 0.0f;
    }
    for (t = 0; t < 2; t++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &game->players[t][i];
            float bx, bz, dx, dz, d;
            if (!p->off) continue;
            if (p->off == 1) {
                p->sin_bin -= delta_time;     /* runs regardless of stoppages */
                if (p->sin_bin <= 0.0f) {
                    p->off = 0;
                    p->sin_bin = 0.0f;
                    p->x = GAME_PITCH_LENGTH * 0.5f + (t == 0 ? -3.0f : 3.0f);
                    p->z = t == 0 ? 1.0f : GAME_PITCH_WIDTH - 1.0f;
                    p->facing_x = 0.0f;
                    p->facing_z = t == 0 ? 1.0f : -1.0f;
                    p->action = GAME_ACT_NONE;
                    if (game->event_time <= 0.0f) { game->event_team = t; set_event(game, GAME_EVENT_SIN_BIN_OVER); }
                    continue;
                }
            }
            if (game->card_time > 0.0f && t == game->card_team && i == game->card_player) {
                p->movement = 0.0f;           /* stands while the card is shown */
                continue;
            }
            p->action = GAME_ACT_NONE;
            p->jump_time = 0.0f;
            bench_spot(t, i, p->off, &bx, &bz);
            dx = bx - p->x; dz = bz - p->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 0.2f) { p->movement = 0.0f; p->facing_x = 0.0f; p->facing_z = 1.0f; continue; }
            p->facing_x = dx / d; p->facing_z = dz / d;
            {
                float step = fminf(4.0f * delta_time, d);
                p->x += p->facing_x * step; p->z += p->facing_z * step;
                p->movement = step / (AI_SPEED * delta_time);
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
        } else {
            /* 1v1 throw-in: one midfielder each; the other midfielders on opposite sidelines */
            game->players[team][7].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.2f : 1.2f);
            game->players[team][7].z = GAME_PITCH_WIDTH * 0.5f;
            game->players[team][8].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -2.0f : 2.0f);
            game->players[team][8].z = (team == 0) == (side > 0) ? 1.0f : GAME_PITCH_WIDTH - 1.0f;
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
    game->selected_player = 7;
    sync_selected_player(game);
    game->event_team = 0;
    set_event(game, GAME_EVENT_THROW_IN);
}

int game_total_score(const GameState *game, int team)
{
    if (!game || team < 0 || team > 1) return 0;
    return game->team_goals[team] * 3 + game->team_points[team];
}

int game_is_level(const GameState *game)
{
    if (!game) return 0;
    return game_total_score(game, 0) == game_total_score(game, 1);
}

int game_substitute(GameState *game, int team, int player_idx, int sub_type)
{
    GamePlayer *p;
    if (!game || team < 0 || team > 1 ||
        player_idx < 0 || player_idx >= GAME_TEAM_SIZE)
        return 0;
    p = &game->players[team][player_idx];
    if (p->off == 2) return 0;
    if (sub_type == GAME_SUB_NORMAL) {
        if (p->off != 0 || game->subs_used[team] >= GAME_MAX_SUBS) return 0;
        game->subs_used[team]++;
        p->stamina = 1.0f;
        p->fouls_committed = 0;
        p->stumble_time = 0.0f;
        p->action = GAME_ACT_NONE;
        p->action_time = 0.0f;
        game->blood_sub_active[team][player_idx] = 0;
        game->sub_generation[team][player_idx]++;
        game->event_team = team;
        set_event(game, GAME_EVENT_SUBSTITUTION);
        return 1;
    }
    if (sub_type == GAME_SUB_BLOOD) {
        if (p->off != 0) return 0;
        if (!game->blood_sub_active[team][player_idx]) {
            game->blood_sub_active[team][player_idx] = 1;
            game->blood_subs_used[team]++;
            p->stamina = 1.0f;
            p->stumble_time = 0.0f;
        } else {
            game->blood_sub_active[team][player_idx] = 0;
        }
        game->sub_generation[team][player_idx]++;
        game->event_team = team;
        set_event(game, GAME_EVENT_BLOOD_SUB);
        return 1;
    }
    if (sub_type == GAME_SUB_BLACK_CARD) {
        if (p->off != 1 || game->subs_used[team] >= GAME_MAX_SUBS) return 0;
        game->subs_used[team]++;
        p->off = 0;
        p->sin_bin = 0.0f;
        p->stamina = 1.0f;
        p->fouls_committed = 0;
        p->stumble_time = 0.0f;
        p->action = GAME_ACT_NONE;
        p->action_time = 0.0f;
        p->x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -3.0f : 3.0f);
        p->z = team == 0 ? 1.0f : GAME_PITCH_WIDTH - 1.0f;
        p->facing_x = team == 0 ? 1.0f : -1.0f;
        p->facing_z = 0.0f;
        game->sub_generation[team][player_idx]++;
        game->event_team = team;
        set_event(game, GAME_EVENT_SUBSTITUTION);
        return 1;
    }
    return 0;
}

int game_auto_substitute_tired(GameState *game, int team, float stamina_threshold)
{
    int i, best = -1;
    float lowest;
    if (!game || team < 0 || team > 1) return -1;
    if (game->subs_used[team] >= GAME_MAX_SUBS) return -1;
    lowest = stamina_threshold;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *p = &game->players[team][i];
        if (p->off != 0) continue;
        if (game->ball_team == team && game->ball_player == i) continue;
        if (p->stamina < lowest) {
            lowest = p->stamina;
            best = i;
        }
    }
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
    min_stam = period == 1 ? 0.72f : 0.65f;
    game_start_half(game, 2 + period);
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
    float spot_x = gx + (turn == 0 ? -GAME_PENALTY_SPOT : GAME_PENALTY_SPOT);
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
    int turn, other, winner = -1;
    if (!game || !game->shootout_active) return 0;
    turn = game->shootout_turn;
    other = 1 - turn;
    if (scored) game->shootout_score[turn]++;
    game->shootout_kicks[turn]++;

    if (game->shootout_kicks[0] <= GAME_SHOOTOUT_KICKS &&
        game->shootout_kicks[1] <= GAME_SHOOTOUT_KICKS) {
        int rem_turn = GAME_SHOOTOUT_KICKS - game->shootout_kicks[turn];
        int rem_other = GAME_SHOOTOUT_KICKS - game->shootout_kicks[other];
        if (game->shootout_score[turn] > game->shootout_score[other] + rem_other)
            winner = turn;
        else if (game->shootout_score[other] > game->shootout_score[turn] + rem_turn)
            winner = other;
        else if (game->shootout_kicks[0] == GAME_SHOOTOUT_KICKS &&
                 game->shootout_kicks[1] == GAME_SHOOTOUT_KICKS &&
                 game->shootout_score[0] != game->shootout_score[1])
            winner = game->shootout_score[0] > game->shootout_score[1] ? 0 : 1;
    } else if (game->shootout_kicks[0] == game->shootout_kicks[1] &&
               game->shootout_score[0] != game->shootout_score[1]) {
        winner = game->shootout_score[0] > game->shootout_score[1] ? 0 : 1;
    }

    if (winner >= 0) {
        game->shootout_winner = winner;
        game->shootout_active = 0;
        game->penalty_active = 0;
        game->restart_pending = 0;
        game->restart_type = GAME_RESTART_NONE;
        game->event_team = winner;
        set_event(game, GAME_EVENT_SHOOTOUT_WIN);
        return 1;
    }

    game->shootout_turn = other;
    if (other == 0) game->shootout_round++;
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
    } else if (is_kick_action(action) && action != GAME_ACT_GROUND_KICK &&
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
        float max_d = (action == GAME_ACT_FREE_KICK && (game->use_role_profiles || game->pass_assist_mode > 0)) ? 65.0f : 60.0f;
        float cone = game->pass_assist_mode == 1 ? 0.90f : 0.75f;
        if (d < max_d && (dx * aim_x + dz * aim_z) / d > cone) {
            float w = game->pass_assist_mode == 1 ? 0.35f : 0.6f;
            float keep = game->pass_assist_mode == 1 ? 0.65f : 0.4f;
            if (action == GAME_ACT_FREE_KICK && (game->use_role_profiles || game->pass_assist_mode > 0)) {
                w = game->pass_assist_mode == 1 ? 0.45f : 0.72f;
                keep = 1.0f - w;
            }
            aim_x = aim_x * keep + dx / d * w;
            aim_z = aim_z * keep + dz / d * w;
            if (action != GAME_ACT_GROUND_KICK)
                lift = fmaxf(lift, lift_for(d, speed, 1.0f, 4.0f + d * 0.05f));
        }
    }
    if (action == GAME_ACT_FREE_KICK && (game->use_role_profiles || game->pass_assist_mode > 0))
        curve *= 1.25f;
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
    if (game->restart_type == GAME_RESTART_PENALTY) return GAME_ACT_GROUND_KICK;
    return GAME_ACT_FREE_KICK;
}

static void cpu_release_toward_team(GameState *game, int team, int player_index,
                                    float target_x, float target_z, float speed,
                                    float lift, GameEvent event)
{
    GamePlayer *player = &game->players[team][player_index];
    int action = event == GAME_EVENT_HANDPASSED ? GAME_ACT_HANDPASS :
                 restart_kick_action(game);
    queue_release(game, team, player_index, target_x - player->x,
                  target_z - player->z, speed, lift, 0.0f, event, action);
    if (team == 1) game->cpu_possession_time = 0.0f;
    if (team >= 0 && team <= 1) game->team_possession_time[team] = 0.0f;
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
    if (game->restart_type == GAME_RESTART_PENALTY) {
        float sgn = frand01(game) < 0.5f ? -1.0f : 1.0f;
        float z = GAME_PITCH_WIDTH * 0.5f +
                  gaa_lateral_offset(team, sgn * (1.2f + frand01(game) * 1.8f));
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
        cpu_release_toward_team(game, team, kicker, tx, tz, speed,
                                lift_for(d, speed, 1.0f, plan == 1 ? 2.4f : 6.2f), GAME_EVENT_KICKED);
        return;
    }
    if (game->restart_type == GAME_RESTART_FREE ||
        game->restart_type == GAME_RESTART_FORTY_FIVE) {
        float d = game_distance_to_goal(team, k->x, k->z);
        float off = fabsf(k->z - GAME_PITCH_WIDTH * 0.5f);
        if (d < 48.0f && off < 24.0f) {
            float speed = 27.0f;
            cpu_release_toward_team(game, team, kicker, gx, GAME_PITCH_WIDTH * 0.5f, speed,
                                    lift_for(d, speed, 1.0f, 4.5f), GAME_EVENT_KICKED);
            return;
        }
    }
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
        cpu_release_toward_team(game, team, kicker, r->x, r->z, speed,
                                lift_for(d, speed, 1.0f, 1.8f), GAME_EVENT_KICKED);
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
    float half_x = GAME_PITCH_LENGTH * 0.5f;
    float half_z = GAME_PITCH_WIDTH * 0.5f;
    float dx_ball = game->ball.x - half_x;
    float dz_ball = game->ball.z - half_z;
    /* A ball on the centre line has no side. Off to one side, stand 6 m / 11 m
     * back toward the other side — the same rule reflected. */
    float tx = fabsf(dx_ball) <= 0.05f ? half_x :
               game->ball.x - (dx_ball > 0.0f ? 6.0f : -6.0f);
    float tz = fabsf(dz_ball) <= 0.05f ? half_z :
               game->ball.z + (dz_ball < 0.0f ? 11.0f : -11.0f);
    float dx, dz, d;
    if (game->card_time > 0.0f && game->card_team >= 0 && game->card_player >= 0) {
        /* walk up to the offender and hold the card aloft */
        GamePlayer *o = &game->players[game->card_team][game->card_player];
        dx = o->x - ref->x; dz = o->z - ref->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 1.7f) {
            float step = fminf(7.5f * delta_time, d - 1.7f);
            ref->x += dx / d * step; ref->z += dz / d * step;
            ref->movement = step / delta_time / 7.0f;
        } else ref->movement = 0.0f;
        if (d > 0.01f) { ref->facing_x = dx / d; ref->facing_z = dz / d; }
        ref->signal = GAME_SIGNAL_CARD;
        ref->signal_time = game->card_time;
        return;
    }
    if (game->restart_type == GAME_RESTART_THROW_IN && game->ball_team < 0 &&
        game->ball.in_flight) {
        tx = ref->x;
        if (ref->z > GAME_PITCH_WIDTH * 0.5f + 0.05f) tz = ref->z + 1.0f;
        else if (ref->z < GAME_PITCH_WIDTH * 0.5f - 0.05f) tz = ref->z - 1.0f;
        else tz = ref->z;
    }
    dx = tx - ref->x; dz = tz - ref->z;
    d = sqrtf(dx * dx + dz * dz);
    if (ref->signal_time > 0.0f) {
        ref->signal_time -= delta_time;
        if (ref->signal_time <= 0.0f) ref->signal = GAME_SIGNAL_NONE;
        ref->movement = 0.0f;
    } else if (d > 1.5f) {
        float step = fminf((d > 8.0f ? 7.0f : 4.0f) * delta_time, d);
        ref->x += dx / d * step;
        ref->z += dz / d * step;
        ref->facing_x = dx / d;
        ref->facing_z = dz / d;
        ref->movement = step / delta_time / 7.0f;
    } else {
        float bx = game->ball.x - ref->x, bz = game->ball.z - ref->z;
        float bl = sqrtf(bx * bx + bz * bz);
        if (bl > 0.1f) { ref->facing_x = bx / bl; ref->facing_z = bz / bl; }
        ref->movement = 0.0f;
    }
}

static void enforce_three_v_three_cover(GameState *game, float delta_time);
static void update_formation(GameState *game, float delta_time, const int *chasers);

/* v3.2 (frontend flag ai_support): cheap support runs for the home carrier and
 * goal-side marking by the backs of the defending team.  Positioning only -
 * no rule is touched; players moved here skip the formation drift. */
static int ai_handled[2][GAME_TEAM_SIZE];

static int ai_free(const GameState *game, int team, int player, const int *chasers)
{
    const GamePlayer *m = &game->players[team][player];
    if (m->off || player == 0 || ai_handled[team][player]) return 0;
    if (team == 0 && player == game->selected_player) return 0;
    if (player == chasers[team]) return 0;
    if (game->ball_team == team && game->ball_player == player) return 0;
    if (game->pickup_team == team && game->pickup_player == player) return 0;
    if (player_busy(m)) return 0;
    return 1;
}

static void ai_move_to(GamePlayer *m, int team, int player, float tx, float tz, float delta_time)
{
    float dx, dz, d, step;
    if (player >= 1 && player <= 3) tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
    if (player >= 12) tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
    tx = clampf(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    tz = clampf(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    dx = tx - m->x; dz = tz - m->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.8f) { m->movement *= 0.5f; return; }
    step = fminf((d > 5.0f ? AI_SPEED : AI_JOG_SPEED) * delta_time, d);
    m->facing_x = dx / d; m->facing_z = dz / d;
    m->x += m->facing_x * step;
    m->z += m->facing_z * step;
    m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
}

static void set_ai_intent(GamePlayer *m, GameAiIntent intent, const char *reason)
{
    m->ai_intent = (int)intent;
    m->ai_reason = reason;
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

/* During a kick-out, teammates show short / long / wing outside the 40m arc and the other side holds a press line. */
static void shape_kickout(GameState *game, float delta_time)
{
    int kicking, i, plan;
    float tx, tz, depth, dir, line, own_goal_x;
    if (!game->restart_pending || game->restart_type != GAME_RESTART_KICKOUT || game->ball_team < 0)
        return;
    kicking = game->ball_team;
    if (game->tactical_ai) {
        smart_kickout_target(game, kicking, &plan, &tx, &tz);
    } else {
        plan = game->kickout_plan > 0 ? game->kickout_plan : 2;
        kickout_spot(kicking, plan, &tx, &tz);
    }
    own_goal_x = goal_x_of(1 - kicking);
    dir = kicking == 0 ? 1.0f : -1.0f;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *m = &game->players[kicking][i];
        float gd;
        if (i == game->ball_player || m->off) continue;
        if (kicking == 0 && game->human_team[0] && i == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && i == game->team_selected[1]) continue;
        gd = game_distance_to_goal(1 - kicking, m->x, m->z);
        if (gd < GAME_SCORING_ARC + 3.0f) {
            float dx = m->x - own_goal_x;
            float dz = m->z - GAME_PITCH_WIDTH * 0.5f;
            float gl = sqrtf(dx * dx + dz * dz);
            float out_x, out_z;
            if (gl < 1.0f) {
                dx = dir;
                dz = gaa_lateral_offset(kicking, (i & 1) ? 0.35f : -0.35f);
                gl = sqrtf(dx * dx + dz * dz);
            }
            out_x = own_goal_x + (dx / gl) * (GAME_SCORING_ARC + 5.0f);
            out_z = GAME_PITCH_WIDTH * 0.5f + (dz / gl) * (GAME_SCORING_ARC + 5.0f);
            ai_move_to(m, kicking, i, out_x, out_z, delta_time);
            set_ai_intent(m, GAME_AI_KICKOUT_ARC_CLEAR, "clear 40m arc on kickout");
            ai_handled[kicking][i] = 1;
        }
    }
    for (i = 0; i < 2; i++) {
        int idx;
        float ox, oz;
        if (game->tactical_ai) {
            int on_low = tz < GAME_PITCH_WIDTH * 0.5f;
            if (kicking != 0) on_low = !on_low;
            if (plan == 1) idx = on_low ? (i ? 4 : 1) : (i ? 6 : 3);
            else if (plan == 3) idx = on_low ? (i ? 9 : 4) : (i ? 11 : 6);
            else idx = i ? 8 : 7;
            ox = tx + dir * (i ? 4.0f : -2.0f);
            oz = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (i ? 6.0f : -6.0f);
        } else {
            idx = (plan == 2) ? (i ? 8 : 7) : (i ? 5 : 4);
            ox = tx + dir * (i ? 5.0f : -3.0f);
            oz = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (i ? 8.0f : -8.0f);
        }
        if (idx == game->ball_player || game->players[kicking][idx].off) continue;
        if (kicking == 0 && game->human_team[0] && idx == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && idx == game->team_selected[1]) continue;
        if (game_distance_to_goal(1 - kicking, ox, oz) < GAME_SCORING_ARC + 4.0f)
            ox = own_goal_x + dir * (GAME_SCORING_ARC + 5.0f);
        ai_move_to(&game->players[kicking][idx], kicking, idx, ox, oz, delta_time);
        set_ai_intent(&game->players[kicking][idx], GAME_AI_KICKOUT_RECEIVER, "show for kickout plan");
        ai_handled[kicking][idx] = 1;
    }
    depth = game->press_height == 2 ? 43.0f : game->press_height == 0 ? 70.0f : 54.0f;
    if (game->tactical_ai && game->tactical_shape[1 - kicking] == GAME_TACTIC_HIGH_PRESS)
        depth = fminf(depth, 42.0f);
    else if (game->tactical_ai && game->tactical_shape[1 - kicking] == GAME_TACTIC_ZONAL_12)
        depth = fmaxf(depth, 65.0f);
    line = (kicking == 0 ? 0.0f : GAME_PITCH_LENGTH) + dir * depth;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *m = &game->players[1 - kicking][i];
        if (m->off) continue;
        if ((1 - kicking) == 0 && game->human_team[0] && i == game->selected_player) continue;
        if ((1 - kicking) == 1 && game->human_team[1] && i == game->team_selected[1]) continue;
        if (fabsf(m->x - line) > 3.5f) {
            float fx, fz;
            gaa_formation_position(i, &fx, &fz);
            ai_move_to(m, 1 - kicking, i, line,
                       (1 - kicking) == 0 ? fz : GAME_PITCH_WIDTH - fz,
                       delta_time);
        }
        else
            m->movement *= 0.4f;
        set_ai_intent(m, GAME_AI_KICKOUT_PRESS, "hold kickout press line");
        ai_handled[1 - kicking][i] = 1;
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
            if (ai_handled[team][player] || player_busy(m)) continue;
            ai_handled[team][player] = 1;
            ai_move_to(m, team, player, m->x + dir * 16.0f, m->z, delta_time);
            set_ai_intent(m, GAME_AI_SUPPORT_DEEP, "1-2 overlap run");
        }
    }
    /* Symmetric support: loop off the shoulder + sprint into 40m arc / diagonal space */
    if (game->ball_team >= 0 && game->ball_player >= 0) {
        int att = game->ball_team;
        const GamePlayer *c = &game->players[att][game->ball_player];
        float side = c->z < GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
        float dir = att == 0 ? 1.0f : -1.0f;
        for (k = 0; k < 2; k++) {
            int best = -1; float bd = 34.0f * 34.0f;
            float rx = k == 0 ? (c->x + dir * (game->tactical_ai ? 2.2f : 3.0f))
                              : (c->x + dir * (game->tactical_ai ? 14.0f : 13.0f));
            float rz = k == 0 ? (c->z - side * (game->tactical_ai ? 5.2f : 7.5f))
                              : (c->z + side * (game->tactical_ai ? 12.0f : 11.0f));
            for (player = 1; player < GAME_TEAM_SIZE; player++) {
                float d;
                if (!ai_free(game, att, player, chasers)) continue;
                if (game->tactical_ai && game->enforce_three_v_three &&
                    !game_can_cross_half(game, att, player, rx))
                    continue;
                d = distance_squared(game->players[att][player].x, game->players[att][player].z, c->x, c->z);
                if (d < bd) { bd = d; best = player; }
            }
            if (best < 0) break;
            ai_handled[att][best] = 1;
            if (k == 0) {
                ai_move_to(&game->players[att][best], att, best, rx, rz, delta_time);
                set_ai_intent(&game->players[att][best], GAME_AI_SUPPORT_CLOSE, "loop off shoulder for handpass");
            } else {
                ai_move_to(&game->players[att][best], att, best, rx, rz, delta_time);
                set_ai_intent(&game->players[att][best], GAME_AI_SUPPORT_DEEP, "burst into arc / overlap pocket");
            }
        }
    }
    /* marking: backs (1-6, or 1-9 in high press; 1-3 only in zonal-12) pick up attackers goal-side */
    for (team = 0; team < 2; team++) {
        int att = 1 - team;
        float goal = goal_x_of(att);          /* the goal this team defends */
        int taken[GAME_TEAM_SIZE] = { 0 };
        int shape = game->tactical_ai ? game->tactical_shape[team] : GAME_TACTIC_TRADITIONAL;
        int max_marker = shape == GAME_TACTIC_HIGH_PRESS ? 9 :
                         shape == GAME_TACTIC_ZONAL_12 ? 3 : 6;
        if (game->ball_team != att) continue;
        for (player = 1; player <= max_marker; player++) {
            int best = -1; float bd = 26.0f * 26.0f;
            if (!ai_free(game, team, player, chasers)) continue;
            for (k = 1; k < GAME_TEAM_SIZE; k++) {
                const GamePlayer *a = &game->players[att][k];
                float d;
                if (a->off || taken[k] || k == game->ball_player) continue;
                if (fabsf(a->x - goal) > (shape == GAME_TACTIC_HIGH_PRESS ? 74.0f : 50.0f)) continue;
                d = distance_squared(a->x, a->z, game->players[team][player].x, game->players[team][player].z);
                if (d < bd) { bd = d; best = k; }
            }
            if (best < 0) continue;
            taken[best] = 1;
            ai_handled[team][player] = 1;
            {
                const GamePlayer *a = &game->players[att][best];
                float gx = goal - a->x, gz = GAME_PITCH_WIDTH * 0.5f - a->z;
                float gl = sqrtf(gx * gx + gz * gz);
                if (gl < 0.01f) gl = 0.01f;
                ai_move_to(&game->players[team][player], team, player,
                           a->x + gx / gl * 1.8f, a->z + gz / gl * 1.8f, delta_time);
                set_ai_intent(&game->players[team][player], GAME_AI_MARK_GOALSIDE, "mark attacker goal-side");
            }
        }
    }
}

static float stamina_scale(const GamePlayer *p)
{
    if (p->stamina > 0.35f) return 1.0f;
    return 0.70f + 0.30f * (p->stamina / 0.35f);
}

static void update_stamina(GameState *game, const GameInput *home_in,
                           const GameInput *away_in, float delta_time)
{
    int team, player;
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
            if (p->give_and_go_time > 0.0f) {
                p->give_and_go_time -= delta_time;
                if (p->give_and_go_time < 0.0f) p->give_and_go_time = 0.0f;
            }
            if (p->off) {
                p->stamina = fminf(1.0f, p->stamina + delta_time * 0.04f);
                p->shielding = 0;
                continue;
            }
            if (tin && player == sel)
                sprint = tin->sprint && !tin->jockey && !tin->shield && p->movement > 0.45f;
            else
                sprint = p->movement > 0.92f;
            if (sprint) p->stamina -= delta_time * STAMINA_DRAIN * county_drain;
            else if (p->movement < 0.35f) p->stamina += delta_time * 0.055f;
            else p->stamina += delta_time * 0.018f;
            if (p->stamina < 0.05f) p->stamina = 0.05f;
            if (p->stamina > 1.0f) p->stamina = 1.0f;
        }
    }
}

static void update_cpu_players(GameState *game, float delta_time)
{
    int team;
    int player;
    int chasers[2] = { -1, -1 };
    if (game->shootout_active) return;
    if (game->restart_type == GAME_RESTART_THROW_IN && game->ball_team < 0) {
        /* 1v1 or 2v2 throw-in: contesting midfielders jump; everyone else holds */
        int count = game->two_v_two_throw_in ? 2 : 1;
        int k;
        for (k = 0; k < count; k++) {
            /* One roll per shirt, shared by both sides, so the break mirrors. */
            float roll = frand01(game);
            for (team = 0; team < 2; team++) {
                GamePlayer *m = &game->players[team][7 + k];
                if (m->jump_time > 0.0f) m->jump_time -= delta_time;
                if (game->ball.velocity_y < 0.0f && game->ball.height < 3.6f &&
                    m->jump_time <= 0.0f && roll < 0.25f)
                    m->jump_time = 0.7f;
            }
        }
        return;
    }
    float target_x = game->ball.x;
    float target_z = game->ball.z;
    if (game->ball_team < 0 && game->ball.in_flight)
        ball_landing_position(game, &target_x, &target_z);

    for (team = 0; team < 2; team++) {
        int closest = -1;
        float closest_distance = 1000000.0f;
        float chase_x = target_x;
        float chase_z = target_z;

        if (game->ball_team >= 0 && game->ball_player >= 0 &&
            game->ball_team != team) {
            const GamePlayer *carrier =
                &game->players[game->ball_team][game->ball_player];
            chase_x = carrier->x;
            chase_z = carrier->z;
        }

        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *member = &game->players[team][player];
            if (member->jump_time > 0.0f) {
                member->jump_time -= delta_time;
                if (member->jump_time < 0.0f) member->jump_time = 0.0f;
            }
            if (team == 0 && player == game->selected_player) continue;
            if (game->human_team[team] && player == game->team_selected[team]) continue;
            member->ai_intent = GAME_AI_NONE;
            member->ai_reason = NULL;
            member->movement *= 0.2f;
            if (player_busy(member) || game->restart_pending) continue;
            if (game->pickup_team == team &&
                game->pickup_player == player) {
                member->movement = 0.0f;
                continue;
            }
            if (member->jump_time <= 0.0f && game->ball_team < 0 && game->ball.in_flight &&
                player != 0 &&
                game->ball.height >= 1.2f && game->ball.height <= 4.8f &&
                !(game->kickout_in_progress && team == game->kickout_team &&
                  game_distance_to_goal(1 - team, game->ball.x, game->ball.z) < GAME_SCORING_ARC) &&
                distance_squared(member->x, member->z, game->ball.x,
                                 game->ball.z) <= 4.0f * 4.0f) {
                member->jump_time = 0.7f;   /* start the leap once; do not freeze it at the takeoff */
            }
            if (game->ball_team != team) {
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
                if (distance < closest_distance) {
                    closest_distance = distance;
                    closest = player;
                }
            }
        }

        if (closest >= 0) {
            chasers[team] = closest;
            set_ai_intent(&game->players[team][closest],
                          game->ball_team >= 0 ? GAME_AI_PRESS_CARRIER : GAME_AI_CONTEST_LOOSE,
                          game->ball_team >= 0 ? "press ball carrier" : "contest loose ball");
        }
        if (closest >= 0 && closest_distance > 1.2f * 1.2f) {
            GamePlayer *chaser = &game->players[team][closest];
            float dx = chase_x - chaser->x;
            float dz = chase_z - chaser->z;
            float length = sqrtf(dx * dx + dz * dz);
            if (length > 0.001f) {
                float cap = AI_SPEED * stamina_scale(chaser);
                float step;
                float gap = length;
                /* a CPU defender closing on a human carrier holds his line
                 * instead of sprinting through him. Both-CPU matches do not. */
                if (game->ball_team >= 0 && game->ball_team <= 1 &&
                    game->human_team[game->ball_team] && game->ball_player >= 0 &&
                    team != game->ball_team)
                    cap = (gap > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) * stamina_scale(chaser);
                /* Most defenders get in front before they tackle. About one
                 * approach in six dives in from behind and takes the free. */
                if (game->ball_team >= 0 && game->ball_player >= 0 && game->ball_team != team) {
                    const GamePlayer *car = &game->players[game->ball_team][game->ball_player];
                    float ax = chaser->x - car->x, az = chaser->z - car->z;
                    float al = sqrtf(ax * ax + az * az);
                    float ap = al > 0.05f ? (ax * car->facing_x + az * car->facing_z) / al : 1.0f;
                    if (game->human_team[game->ball_team] && team != game->ball_team)
                        cap = (al > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) * stamina_scale(chaser);
                    if (ap < -0.26f && al > 1.8f && al < 8.0f) {
                        int *plan = game->tactical_ai ? &game->team_tackle_plan[team]
                                                     : &game->cpu_tackle_plan;
                        if (*plan == 0)
                            *plan = frand01(game) < 0.16f ? 1 : 2;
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
                if (length <= 0.001f) continue;
                step = cap * delta_time;
                if (game->ball_team >= 0 && step > length - 1.0f) step = length - 1.0f;
                if (step < 0.0f) step = 0.0f;
                chaser->facing_x = dx / length;
                chaser->facing_z = dz / length;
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
        if (nearest_distance <= CPU_TACKLE_RANGE * CPU_TACKLE_RANGE) {
            *t_time += delta_time;
            if (*t_time >= CPU_TACKLE_COMMIT_TIME &&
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
                    if (call != GAME_TACKLE_OK && *t_plan == 2) {
                        /* still getting in front: no swing this time */
                    } else if (who->tackle_cooldown > 0.0f) {
                        return;
                    } else {
                        begin_action(who, GAME_ACT_TACKLE);
                        who->tackle_cooldown = 1.15f;
                        if (bl < 3.2f && call != GAME_TACKLE_OK) {
                            separate_contact_pair(carrier_mut, who, 0.90f, 0.50f);
                            commit_foul(game, def, tackler, game->ball_player, GAME_FOUL_TECHNICAL,
                                        carrier->x, carrier->z,
                                        call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND
                                                                  : GAME_EVENT_TACKLE_SHOULDER);
                            return;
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
                            return;
                        }
                        if (roll > miss_at) {
                            separate_contact_pair(carrier_mut, who, GAME_PLAYER_MIN_SEP, 0.45f);
                            return;    /* tackle missed */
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
                            return;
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
            ai_move_to(member, 1, index, target_x, target_z, delta_time);
            set_ai_intent(member, support < 2 ? GAME_AI_SUPPORT_CLOSE : GAME_AI_SUPPORT_DEEP,
                          "support cpu carrier");
        }
    }
    memset(ai_handled, 0, sizeof ai_handled);
    enforce_three_v_three_cover(game, delta_time);
    if (game->ai_support && !game->restart_pending) update_support_and_marking(game, delta_time, chasers);
    update_formation(game, delta_time, chasers);
    shape_kickout(game, delta_time);
}

static void enforce_three_v_three_cover(GameState *game, float delta_time)
{
    int team, player;
    float half = GAME_PITCH_LENGTH * 0.5f;
    if (!game->enforce_three_v_three || game->restart_pending) return;
    for (team = 0; team < 2; team++) {
        int own = 0, opp = 0, need_own = 3, need_opp = 3;
        int cover_own = -1, cover_opp = -1;
        float best_own = 1e9f, best_opp = 1e9f;
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            const GamePlayer *cp = &game->players[team][player];
            int elig;
            if (cp->off) {
                if (player <= 3) need_own--;
                if (player >= 12) need_opp--;
                continue;
            }
            elig = !(team == 0 && player == game->selected_player) &&
                   !(game->ball_team == team && game->ball_player == player) &&
                   !(game->pickup_team == team && game->pickup_player == player) &&
                   !player_busy(cp);
            if (team == 0 ? cp->x < half - 2.0f : cp->x > half + 2.0f) {
                own++;
            } else if (elig) {
                float dx = fabsf(cp->x - half);
                if (dx < best_own) { best_own = dx; cover_own = player; }
            }
            if (team == 0 ? cp->x > half + 2.0f : cp->x < half - 2.0f) {
                opp++;
            } else if (elig) {
                float dx = fabsf(cp->x - half);
                if (dx < best_opp) { best_opp = dx; cover_opp = player; }
            }
        }
        if (own < need_own && cover_own >= 0) {
            GamePlayer *m = &game->players[team][cover_own];
            float tx = team == 0 ? 64.0f : 76.0f;
            float dx = tx - m->x, d = fabsf(dx);
            if (d > 0.2f) {
                float step = fminf(AI_SPEED * delta_time, d);
                m->facing_x = dx > 0.0f ? 1.0f : -1.0f;
                m->facing_z = 0.0f;
                m->x = clampf(m->x + m->facing_x * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
            }
            set_ai_intent(m, GAME_AI_CARRY_HOLD_HALF, "cover own half for 3v3 shape");
            ai_handled[team][cover_own] = 1;
        }
        if (opp < need_opp && cover_opp >= 0 && cover_opp != cover_own) {
            GamePlayer *m = &game->players[team][cover_opp];
            float tx = team == 0 ? 76.0f : 64.0f;
            float dx = tx - m->x, d = fabsf(dx);
            if (d > 0.2f) {
                float step = fminf(AI_SPEED * delta_time, d);
                m->facing_x = dx > 0.0f ? 1.0f : -1.0f;
                m->facing_z = 0.0f;
                m->x = clampf(m->x + m->facing_x * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
                m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
            }
            set_ai_intent(m, GAME_AI_CARRY_HOLD_HALF, "cover attacking half for 3v3 shape");
            ai_handled[team][cover_opp] = 1;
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
            if (team == 0 && game->human_team[0] && player == game->selected_player) continue;
            if (team == 1 && game->human_team[1] && player == game->team_selected[1]) continue;
            if (ai_handled[team][player]) continue;
            if (player == chasers[team]) continue;
            if (game->ball_team == team && game->ball_player == player) continue;
            if (game->pickup_team == team && game->pickup_player == player) continue;
            if (!game->ai_support && !game->tactical_ai && team == 1 && game->ball_team == 1 &&
                (player == 7 || player == 8 || player == 12)) continue;
            if (player_busy(m)) continue;
            tx = hx + (game->ball.x - GAME_PITCH_LENGTH * 0.5f) * 0.45f +
                 (possession == team ? 9.0f : -5.0f) * dir;
            tz = hz + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.3f;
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
                tx += dir * 9.0f;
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
                        float rstep = fminf(AI_SPEED * delta_time, rd);
                        m->facing_x = rdx / rd;
                        m->facing_z = rdz / rd;
                        m->x += m->facing_x * rstep;
                        m->z += m->facing_z * rstep;
                        m->movement = clampf(rstep / (AI_SPEED * delta_time), 0.0f, 1.0f);
                    } else {
                        m->movement = 0.0f;
                    }
                    set_ai_intent(m, GAME_AI_KICKOUT_RECEIVER, "open short kickout pocket");
                    continue;
                }
                m->movement = 0.0f;
                set_ai_intent(m, GAME_AI_HOLD_RESTART, "hold shape for restart");
                continue;
            }
            set_ai_intent(m, GAME_AI_FORMATION, "hold team formation");
            dx = tx - m->x; dz = tz - m->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 1.0f) { m->movement = 0.0f; continue; }
            {
                int recovering = game->tactical_ai && possession != team &&
                                 player >= 4 && player <= 11 &&
                                 (team == 0 ? (m->x > game->ball.x + 2.0f && tx < m->x - 1.5f)
                                            : (m->x < game->ball.x - 2.0f && tx > m->x + 1.5f));
                step = fminf(((d > 10.0f || recovering) ? AI_SPEED : AI_JOG_SPEED) * delta_time, d);
            }
            m->facing_x = dx / d; m->facing_z = dz / d;
            m->x += m->facing_x * step;
            m->z += m->facing_z * step;
            m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
        }
    }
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
    game->last_was_bounce = 0;
    set_event(game, GAME_EVENT_SOLOED);
}

static int start_bounce(GameState *game, int team, GamePlayer *carrier)
{
    if (game->last_was_bounce) {     /* only one bounce in a row: free to opposition */
        foul_on_carrier(game, 1 - team, carrier->x, carrier->z, GAME_EVENT_ILLEGAL_BOUNCE);
        return 0;
    }
    begin_action(carrier, GAME_ACT_BOUNCE);
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->last_was_bounce = 1;
    set_event(game, GAME_EVENT_BOUNCED);
    return 1;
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

    if (player_busy(carrier) || game->restart_pending) return;

    if (game->tactical_ai) {
        /* 1. Fisted 1-pointer inside 15m when angled or tight */
        if (t > 0.22f && goal_distance <= 15.0f && goal_offset >= 5.2f && goal_offset <= 12.5f) {
            float speed = 13.0f + goal_distance * 0.35f;
            float target_z = GAME_PITCH_WIDTH * 0.5f +
                             gaa_lateral_offset(team, (frand01(game) - 0.5f) * 2.2f);
            set_ai_intent(carrier, GAME_AI_SHOOT, "fist point inside 13m line");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, target_z,
                                    speed, lift_for(goal_distance, speed, 1.1f, 3.8f),
                                    GAME_EVENT_HANDPASSED);
            return;
        }
        /* 2. Goal or close-range point inside 35m */
        if (t > 0.24f && goal_distance <= 35.0f && goal_offset <= 20.0f) {
            int go_for_goal = goal_distance <= 20.5f && goal_offset < 7.5f && pressure > 1.7f;
            float speed = go_for_goal ? 28.5f : 26.0f;
            float raw_z = go_for_goal ? (frand01(game) < 0.5f ? -1.8f : 1.8f)
                                       : (frand01(game) - 0.5f) * 4.0f;
            float target_z = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(team, raw_z);
            float lift = lift_for(goal_distance, speed, 1.0f, go_for_goal ? 1.3f : 4.2f);
            set_ai_intent(carrier, GAME_AI_SHOOT, go_for_goal ? "shoot for goal" : "take point shot");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, target_z,
                                    speed, lift, GAME_EVENT_KICKED);
            return;
        }
        /* 3. Deliberate 40m 2-point arc shot when blocked inside or open outside arc */
        if (t > 0.26f && goal_distance >= GAME_SCORING_ARC + 0.6f && goal_distance <= 48.0f &&
            goal_offset <= 17.5f && (pressure > 2.8f || t > 0.65f)) {
            int inside_packed = nearest_defender_distance(game, team,
                                    target_goal_x - dir * 24.0f, GAME_PITCH_WIDTH * 0.5f) < 6.5f ||
                                game->tactical_shape[1 - team] == GAME_TACTIC_ZONAL_12;
            if (inside_packed || frand01(game) < delta_time * 2.2f) {
                float speed = 29.5f;
                float spread = gaa_lateral_offset(team,
                    (frand01(game) - 0.5f) * (pressure < 4.0f ? 6.2f : 4.2f));
                set_ai_intent(carrier, GAME_AI_SHOOT, "attempt two-pointer outside 40m arc");
                cpu_release_toward_team(game, team, game->ball_player, target_goal_x,
                                        GAME_PITCH_WIDTH * 0.5f + spread,
                                        speed, lift_for(goal_distance, speed, 1.0f, 4.9f),
                                        GAME_EVENT_KICKED);
                return;
            }
        }
    } else {
        if (t > 0.3f && goal_distance <= 36.0f && goal_offset <= 20.0f) {
            int go_for_goal = goal_distance <= 22.0f && goal_offset < 8.0f;
            float speed = go_for_goal ? 28.0f : 26.0f;
            float lift = lift_for(goal_distance, speed, 1.0f, go_for_goal ? 1.4f : 4.0f);
            set_ai_intent(carrier, GAME_AI_SHOOT, go_for_goal ? "shoot for goal" : "take point shot");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, GAME_PITCH_WIDTH * 0.5f,
                                    speed, lift, GAME_EVENT_KICKED);
            return;
        }
        if (t > 0.5f && goal_distance >= GAME_SCORING_ARC + 0.5f && goal_distance < 46.0f &&
            goal_offset < 16.0f && pressure > 4.5f && frand01(game) < delta_time * 1.5f) {
            float speed = 29.0f;   /* two-point attempt from outside the arc */
            set_ai_intent(carrier, GAME_AI_SHOOT, "attempt two-pointer outside 40m arc");
            cpu_release_toward_team(game, team, game->ball_player, target_goal_x, GAME_PITCH_WIDTH * 0.5f,
                                    speed, lift_for(goal_distance, speed, 1.0f, 4.5f),
                                    GAME_EVENT_KICKED);
            return;
        }
    }

    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[team][player].off) continue;
        GamePlayer *teammate = &game->players[team][player];
        float forward = (teammate->x - carrier->x) * dir;
        float distance = sqrtf(distance_squared(carrier->x, carrier->z,
                                                teammate->x, teammate->z));
        float space;
        float score;
        int short_outlet = (distance <= 13.0f && forward >= -3.5f);
        float t_goal_dist = game_distance_to_goal(team, teammate->x, teammate->z);
        if (player == game->ball_player || player == 0 ||
            (!short_outlet && forward < 2.0f) ||
            forward > 38.0f || distance < 4.5f || distance > 42.0f)
            continue;
        space = nearest_defender_distance(game, team, teammate->x, teammate->z);
        if (short_outlet && forward < 0.0f && space <= pressure + 1.0f) continue;
        score = forward * 0.55f + space * 0.90f - distance * 0.14f +
                (short_outlet && space > 4.0f ? 7.5f : 0.0f);
        if (game->tactical_ai && goal_distance <= 49.0f &&
            t_goal_dist >= GAME_SCORING_ARC + 0.5f && t_goal_dist <= 47.0f &&
            space > 4.0f)
            score += 5.5f; /* probe open 2-point shooting pocket outside 40m arc */
        if (score > best_receiver_score) {
            best_receiver_score = score;
            receiver = player;
        }
    }

    {
        int hold_half = game->enforce_three_v_three &&
                        !game_can_cross_half(game, team, game->ball_player, carrier->x + dir * 2.0f);
        float pass_delay = game->tactical_ai ? 0.32f : 0.25f;
        if (receiver >= 0 && t > pass_delay && (pressure < 5.0f || t > 1.4f || hold_half)) {
            GamePlayer *target = &game->players[team][receiver];
            float lead_x = target->x;
            float lead_z = target->z;
            float distance;
            int hand;
            float speed;
            if (game->tactical_ai && (target->x - carrier->x) * dir > 8.0f) {
                lead_x = clampf(target->x + dir * 3.5f, 4.0f, GAME_PITCH_LENGTH - 4.0f);
            }
            distance = sqrtf(distance_squared(carrier->x, carrier->z, lead_x, lead_z));
            hand = distance <= 13.0f;
            speed = hand ? 8.0f + distance * 0.6f : 15.0f + distance * 0.3f;
            set_ai_intent(carrier, hand ? GAME_AI_HANDPASS : GAME_AI_KICKPASS,
                          hand ? "handpass to open support" : "kickpass forward into space");
            cpu_release_toward_team(game, team, game->ball_player, lead_x, lead_z, speed,
                                    lift_for(distance, speed, 1.1f, hand ? 1.3f : 1.8f),
                                    hand ? GAME_EVENT_HANDPASSED : GAME_EVENT_KICKED);
            return;
        }
        if (hold_half && (team == 0 ? carrier->x >= 66.5f : carrier->x <= 73.5f)) {
            carrier->movement *= 0.2f;
            set_ai_intent(carrier, GAME_AI_CARRY_HOLD_HALF, "hold own half for 3v3");
            return;
        }
    }

    {
        float target_z = GAME_PITCH_WIDTH * 0.5f +
                         (carrier->z - GAME_PITCH_WIDTH * 0.5f) * 0.35f;
        float dx = target_goal_x - carrier->x;
        float dz = target_z - carrier->z;
        float length = sqrtf(dx * dx + dz * dz);
        if (length > 0.001f) {
            float step = CPU_CARRY_SPEED * delta_time;
            if (step > length) step = length;
            carrier->facing_x = dx / length;
            carrier->facing_z = dz / length;
            carrier->x = clampf(carrier->x + carrier->facing_x * step,
                                1.0f, GAME_PITCH_LENGTH - 1.0f);
            carrier->z = clampf(carrier->z + carrier->facing_z * step,
                                1.0f, GAME_PITCH_WIDTH - 1.0f);
            carrier->movement = step > 0.0f ? 1.0f : 0.0f;
            set_ai_intent(carrier, GAME_AI_CARRY_ADVANCE, "carry toward scoring zone");
            /* Solo or bounce on the 4th step, before the 6th-step overcarry.
             * The toe-tap itself still counts a couple of steps, so this stays early. */
            if (carrier->action == GAME_ACT_NONE && game->steps_carried >= 3) {
                set_ai_intent(carrier, GAME_AI_CARRY_SOLO_OR_BOUNCE, "solo/bounce to reset steps");
                if (!game->last_was_bounce) start_bounce(game, team, carrier);
                else start_solo(game, carrier);
            }
            if (count_steps(game, step)) {
                award_free(game, 1 - team, carrier->x, carrier->z, GAME_EVENT_FOUR_STEPS);
                return;
            }
        }
    }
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

    if (game->pickup_team >= 0 && game->pickup_player >= 0) {
        GamePlayer *picker =
            &game->players[game->pickup_team][game->pickup_player];
        float progress;
        game->pickup_time -= delta_time;
        if (game->pickup_time < 0.0f) game->pickup_time = 0.0f;
        progress = 1.0f - game->pickup_time / PICKUP_ANIMATION_TIME;
        game->ball.x = picker->x + picker->facing_x * 0.45f;
        game->ball.z = picker->z + picker->facing_z * 0.45f;
        game->ball.height = GAME_BALL_REST + 0.87f * progress;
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
        }
        return;
    }

    if (game->ball_team >= 0 && game->ball_player >= 0) {
        GamePlayer *carrier = &game->players[game->ball_team][game->ball_player];
        game->ball.x = carrier->x;
        game->ball.z = carrier->z;
        game->ball.height = 1.05f;
        return;
    }

    if (flight_dt > 1e-6f) {
        if (game->wind_enabled && was_in_flight && game->ball.height > 1.2f) {
            float alt = clampf((game->ball.height - 1.2f) / 6.0f, 0.25f, 1.4f);
            game->ball.velocity_x += game->wind_x * 0.22f * alt * flight_dt;
            game->ball.velocity_z += game->wind_z * 0.22f * alt * flight_dt;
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
                } else if (!prev_in && !game->square_ball_set_play) {
                    int p;
                    for (p = 0; p < GAME_TEAM_SIZE; p++) {
                        if (game->players[att][p].off) continue;
                        if (game->last_release_team == att && game->last_release_player == p) continue;
                        if (game_in_small_rectangle(def, game->players[att][p].x,
                                                    game->players[att][p].z)) {
                            game->square_ball_team = att;
                            break;
                        }
                    }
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
            game->kick_clean = 0;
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
                    game->kick_clean = 0;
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
            game->ball_team < 0 && !game->restart_pending) {
            set_event(game, GAME_EVENT_WIDE);
            game_shootout_advance(game, 0);
        }
        return;
    }
    if (was_in_flight && game->pickup_delay <= 0.0f &&
        (previous_height > 1.0f || game->ball.height > 1.0f)) {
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
                if (member->jump_time <= 0.0f) continue;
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
                    } else if (catcher_team >= 0 && team != catcher_team &&
                               score > best_score - 0.02f) {
                        catch_tie = 1;
                    }
                }
            }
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
            game->square_ball_team == catcher_team &&
            game_in_small_rectangle(1 - catcher_team,
                                    game->players[catcher_team][catcher_player].x,
                                    game->players[catcher_team][catcher_player].z)) {
            int def = 1 - catcher_team;
            float fx = goal_x_of(catcher_team) + (def == 0 ? 13.0f : -13.0f);
            game->square_ball_team = -1;
            award_free(game, def, fx, GAME_PITCH_WIDTH * 0.5f, GAME_EVENT_SQUARE_BALL);
            return;
        }
        if (catcher_team >= 0 &&
            back_pass_foul(game, catcher_team, catcher_player,
                           game->players[catcher_team][catcher_player].x,
                           game->players[catcher_team][catcher_player].z))
            return;
        if (catcher_team >= 0 &&
            ((best_grade != 2 && fabsf(game->ball.velocity_y) > 4.0f) ||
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
            game->kick_clean = 0;   /* FRC Rule 3.1: touched in flight -> no 2-pointer */
            game->players[catcher_team][catcher_player].jump_time = 0.0f;
            game->contest_grade = 4;
            game->contest_time = 1.8f;
            game->last_touch_team = catcher_team;
            set_event(game, GAME_EVENT_BREAKING_BALL);
            return;
        }
        if (catcher_team >= 0) {
            GamePlayer *c = &game->players[catcher_team][catcher_player];
            GameEvent mark = GAME_EVENT_NONE;
            game->contest_grade = best_grade;
            game->contest_time = 1.5f;
            if (game->from_kickout && game->last_release_team >= 0 &&
                fabsf(c->x - goal_x_of(1 - game->last_release_team)) >= 45.0f)
                mark = GAME_EVENT_KICKOUT_MARK;        /* rule 2.12 (i) */
            else if (game->kick_clean && game->last_release_team == catcher_team &&
                     game->last_release_player != catcher_player) {
                /* FRC 2025 Rule 2.12(ii) Advanced Mark: a kick from on/outside the 45m line,
                 * travelling 20m or more, caught clean inside the opponent's 20m line. */
                float gx = goal_x_of(catcher_team);
                float travelled = sqrtf(distance_squared(game->kick_origin_x, game->kick_origin_z, c->x, c->z));
                if (fabsf(game->kick_origin_x - gx) >= 45.0f &&
                    fabsf(c->x - gx) <= GAME_KICKOUT_LINE && travelled >= 20.0f)
                    mark = GAME_EVENT_ADVANCED_MARK;
            }
            if (mark != GAME_EVENT_NONE) {
                game->kickout_in_progress = 0;
                game->kickout_team = -1;
                award_mark(game, catcher_team, catcher_player, mark);
                begin_action(c, GAME_ACT_CATCH);
                return;
            }
            game->from_kickout = 0;
            begin_action(&game->players[catcher_team][catcher_player], GAME_ACT_CATCH);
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
            set_event(game, GAME_EVENT_HIGH_FIELD);
            return;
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
                float fraction = was_in_flight ? 1.0f :
                    segment_closest_fraction(previous_x, previous_z,
                        game->ball.x, game->ball.z, member->x, member->z);
                float contact_x = previous_x +
                    (game->ball.x - previous_x) * fraction;
                float contact_z = previous_z +
                    (game->ball.z - previous_z) * fraction;
                float distance;
                if (team == 0 && player == game->selected_player &&
                    !pickup_input)
                    continue;
                distance = distance_squared(member->x, member->z,
                                            contact_x, contact_z);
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
                    if (game->players[ot][op].off) continue;
                    d = distance_squared(game->players[ot][op].x,
                                         game->players[ot][op].z,
                                         game->ball.x, game->ball.z);
                    /* Opposite player in the same handful of centimetres: no claim.
                     * Awarding it to the lower team index gave one side every break. */
                    if (d <= nearest_distance + 0.04f) nearest_team = -1;
                }
            }
        }

        if (nearest_team >= 0 &&
            game->square_ball_team == nearest_team &&
            game_in_small_rectangle(1 - nearest_team,
                                    game->players[nearest_team][nearest_player].x,
                                    game->players[nearest_team][nearest_player].z)) {
            int def = 1 - nearest_team;
            float fx = goal_x_of(nearest_team) + (def == 0 ? 13.0f : -13.0f);
            game->square_ball_team = -1;
            award_free(game, def, fx, GAME_PITCH_WIDTH * 0.5f, GAME_EVENT_SQUARE_BALL);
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
            game->ball.x = picker->x + picker->facing_x * 0.45f;
            game->ball.z = picker->z + picker->facing_z * 0.45f;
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

static void check_three_v_three(GameState *game, float delta_time)
{
    int team, player, violator = -1;
    float half = GAME_PITCH_LENGTH * 0.5f;
    for (team = 0; team < 2 && violator < 0; team++) {
        int own = 0, opp = 0, need_own = 3, need_opp = 3;
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off && player <= 3) need_own--;
            if (game->players[team][player].off && player >= 12) need_opp--;
        }
        for (player = 1; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            int in_own = team == 0 ? game->players[team][player].x < half
                                   : game->players[team][player].x > half;
            if (in_own) own++; else opp++;
        }
        if (own < need_own || opp < need_opp) violator = team;
    }
    if (violator < 0) { game->three_v_three_time = 0.0f; return; }
    game->three_v_three_time += delta_time;
    if (game->three_v_three_time > 0.75f) {
        float x = violator == 0 ? GAME_KICKOUT_LINE : GAME_PITCH_LENGTH - GAME_KICKOUT_LINE;
        game->three_v_three_time = 0.0f;
        award_free(game, 1 - violator, x, GAME_PITCH_WIDTH * 0.5f, GAME_EVENT_THREE_V_THREE);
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
        dx = tx - controlled->x; dz = tz - controlled->z;
        d = sqrtf(dx * dx + dz * dz);
        speed = JOCKEY_SPEED * stamina_scale(controlled) * role_speed_scale(game, team, player_idx);
        if (d > 0.35f) {
            step = fminf(speed * delta_time, d);
            controlled->x = clampf(controlled->x + dx / d * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            controlled->z = clampf(controlled->z + dz / d * step, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            controlled->movement = clampf(step / (PLAYER_SPEED * delta_time), 0.0f, 0.85f);
        } else controlled->movement *= 0.5f;
        dx = a->x - controlled->x; dz = a->z - controlled->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 0.05f) { controlled->facing_x = dx / d; controlled->facing_z = dz / d; }
        move_length = 0.0f;   /* the stick has been used as a shade, not a sprint */
    }
    if (move_length > 0.01f) {
        float shield_scale = controlled->shielding ? 0.72f : 1.0f;
        float stumble_scale = controlled->stumble_time > 0.0f ? 0.45f : 1.0f;
        float speed = (input.sprint && !controlled->shielding ? SPRINT_SPEED : PLAYER_SPEED) *
                      (team_has_ball ? 0.95f : 1.0f) * (busy ? 0.3f : 1.0f) *
                      stamina_scale(controlled) * role_speed_scale(game, team, player_idx) *
                      shield_scale * stumble_scale;
        controlled->facing_x = input.move_x / move_length;
        controlled->facing_z = input.move_z / move_length;
        if (game->restart_pending && team_has_ball) {
            controlled->movement = 0.0f;          /* free taker: aim only */
        } else {
            float step = speed * move_length * delta_time;
            int rhythm = game->solo_rhythm && team_has_ball && !game->restart_pending &&
                         controlled->action == GAME_ACT_NONE &&
                         !input.kick && !input.kick_low && !input.kick_high &&
                         !input.kick_long && !input.handpass &&
                         game_solo_rhythm_due(game);
            controlled->movement = move_length;
            controlled->x = clampf(controlled->x + controlled->facing_x * step,
                                   1.0f, GAME_PITCH_LENGTH - 1.0f);
            controlled->z = clampf(controlled->z + controlled->facing_z * step,
                                   1.0f, GAME_PITCH_WIDTH - 1.0f);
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
        } else if (input.solo && controlled->action == GAME_ACT_NONE) {
            start_solo(game, controlled);
        } else if (input.bounce && controlled->action == GAME_ACT_NONE) {
            if (!start_bounce(game, team, controlled)) return 1;
        }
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

void game_update_two(GameState *game, const GameInput *home_in,
                     const GameInput *away_in, float delta_time)
{
    GameInput home = home_in ? *home_in : (GameInput){ 0 };
    GameInput away = away_in ? *away_in : (GameInput){ 0 };
    float release_flight_dt = -1.0f;
    int any_pickup;

    if (delta_time <= 0.0f) return;
    if (delta_time > 0.1f) delta_time = 0.1f;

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
        if (game->mark_clock <= 0.0f) { game->mark_clock = 0.0f; game->mark_play_on = 0; }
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
        game->penalty_active = 0;
    }
    game->prev_ball_team = game->ball_team;
    game->prev_ball_player = game->ball_player;
    game->assist_target = home.pass_target - 1;
    if (game->protect_time > 0.0f) game->protect_time -= delta_time;
    update_discipline(game, delta_time);
    if (game->auto_subs_enabled && game->half >= 2 && !game->shootout_active)
        game_auto_substitute_tired(game, 1, 0.45f);
    if (game->restart_pending && game->card_time <= 0.0f) game->restart_time += delta_time;
    if (game->restart_pending && game->card_time > 0.0f) {
        home.kick = home.kick_high = home.kick_low = home.kick_long = 0;
        home.solo = home.handpass = 0;
        away.kick = away.kick_high = away.kick_low = away.kick_long = 0;
        away.solo = away.handpass = 0;
    }

    update_actions(game, delta_time, &release_flight_dt);
    sync_selected_player(game);

    if (home_in && step_human_move(game, 0, game->selected_player, home, delta_time)) return;
    if (away_in && step_human_move(game, 1, game->team_selected[1], away, delta_time)) return;

    if (game->throw_in_active) {
        if (game->ball_team >= 0 ||
            (!game->ball.in_flight && game->ball.height <= GAME_BALL_REST + 0.08f)) {
            game->throw_in_active = 0;
        } else if (game->throw_in_enforce) {
            int t, i, fouled = -1;
            for (t = 0; t < 2 && fouled < 0; t++) {
                for (i = 0; i < GAME_TEAM_SIZE; i++) {
                    if (game->players[t][i].off || i == 7 || i == 8) continue;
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
                if (game->penalty_keeper_rush && !keeper->off) {
                    float cur = fabsf(keeper->x - gx);
                    float next = fminf(3.2f, cur + 1.6f * delta_time);
                    keeper->x = gx + dir * next;
                }
            }
            enforce_penalty_positions(game);
        }
        clear_radius(game, game->ball_team, game->ball_player, game->ball.x,
                     game->ball.z, GAME_KICKOUT_ARC_RADIUS);
    }

    if (game->restart_pending && game->ball_team >= 0 &&
        ((game->ball_team == 1 && !away_in) ||
         (game->tactical_ai && game->ball_team == 0 && !home_in) ||
         (game->shootout_active && game->ball_team == 0 && !home_in)) &&
        game->restart_time > 0.7f &&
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

    if (home_in && step_human_actions(game, 0, game->selected_player, home)) return;
    if (away_in && step_human_actions(game, 1, game->team_selected[1], away)) return;

    update_cpu_players(game, delta_time);

    if (game->ball_team >= 0 && game->ball_player >= 0 &&
        ((game->ball_team == 1 && !away_in) ||
         (game->tactical_ai && game->ball_team == 0 && !home_in))) {
        int cteam = game->ball_team;
        if (cteam == 1) game->cpu_possession_time += delta_time;
        else game->cpu_possession_time = 0.0f;
        game->team_possession_time[cteam] += delta_time;
        game->team_possession_time[1 - cteam] = 0.0f;
        update_cpu_carrier_team(game, cteam, delta_time);
    } else {
        game->cpu_possession_time = 0.0f;
        game->team_possession_time[0] = 0.0f;
        game->team_possession_time[1] = 0.0f;
    }

    if (!game->restart_pending) resolve_player_collisions(game);

    any_pickup = home.pickup || (away_in && away.pickup);
    update_ball(game, delta_time, release_flight_dt, any_pickup);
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
}

int game_step_fixed(GameState *game, const GameInput *home_in,
                    const GameInput *away_in, float frame_dt, float *accumulator)
{
    float local_acc = accumulator ? *accumulator : 0.0f;
    SportsStepReport report;
    int steps, i;
    if (!game) return 0;
    steps = sports_sim_frame(&local_acc, frame_dt, game->sim_paused, &report);
    game->sim_last_dropped_steps = report.dropped_steps;
    if (report.dropped_steps > 0) {
        char line[160];
        game->sim_dropped_steps += report.dropped_steps;
        game->sim_dropped_seconds += report.dropped_seconds;
        if (sports_sim_overload_line(&report, line, sizeof line) > 0)
            fprintf(stderr, "%s\n", line);
    }
    for (i = 0; i < steps; i++)
        game_update_two(game, home_in, away_in, SPORTS_FIXED_DT);
    if (accumulator) *accumulator = local_acc;
    return steps;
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
        case GAME_EVENT_THREE_V_THREE: return "3 v 3 infraction - free";
        case GAME_EVENT_YELLOW_CARD: return "YELLOW CARD - caution";
        case GAME_EVENT_BLACK_CARD: return "BLACK CARD - 10 minutes in the sin bin";
        case GAME_EVENT_RED_CARD: return "RED CARD - sent off!";
        case GAME_EVENT_SECOND_YELLOW: return "Second card - RED, sent off!";
        case GAME_EVENT_BLACK_PENALTY: return "BLACK CARD + PENALTY (goal chance denied)";
        case GAME_EVENT_ADVANCED_MARK: return "ADVANCED MARK! (kick or play on)";
        case GAME_EVENT_KICKOUT_MARK: return "Kick-out mark (kick or play on)";
        case GAME_EVENT_DISSENT: return "Dissent! Free brought forward 50m";
        case GAME_EVENT_BACK_PASS: return "Back pass to the keeper - free";
        case GAME_EVENT_SIN_BIN_OVER: return "Sin bin over - back to 15";
        case GAME_EVENT_BREAKING_BALL: return "Broke! The high ball spills";
        case GAME_EVENT_TACKLE_BEHIND: return "Free - tackle from behind";
        case GAME_EVENT_TACKLE_SHOULDER: return "Free - over the shoulder";
        case GAME_EVENT_SQUARE_BALL: return "Free - square ball (inside small rectangle)";
        case GAME_EVENT_KEEPER_SAVE: return "Save by the goalkeeper!";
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
