#include "game.h"
#include "../../shared/sports_core/portable_math.h"
#include "ai_bridge.h"
#include "pass_choice.h"
#include "pass_choice_weights.h"
#include "gaa_common.h"
#include "gaa_kernel.h"
#include "gaa_netplay.h"
#include "gaelic_keeper.h"
#include "goal_defence.h"
#include "sports_sim_adapter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#define PLAYER_SPEED 7.0f      /* run with/without ball (m/s) */
#define SPRINT_SPEED 9.0f      /* v3: inter-county sprint ~9 m/s */
#define AI_SPEED 8.2f
#define AI_JOG_SPEED 5.8f
#define RUN_ACCEL 7.0f          /* m/s^2: standing to a sprint in a little over a second */
#define RUN_BRAKE 10.0f         /* m/s^2: braking, and bending a run */
#define RESTART_RUN_SPEED 8.0f  /* m/s: getting to a free without hanging about */
#define RUN_ARRIVE_BRAKE 5.0f   /* m/s^2: easing into a position */
#define ALL_OUT_WITHIN 12.0f    /* m from the ball: everyone here runs as hard as he can */
#define LOOSE_BALL_WIDER 8.0f   /* m added to both when nobody has it: more of them can get there */
#define LOOSE_BALL_GO 2         /* of each side run flat out for a loose ball: the two nearest where it comes down */
#define LOOSE_BALL_REST 2.2f    /* m/s: the others ease back into their places */
#define LOOSE_BALL_EASE 4.0f    /* m further off than they are before he is one of the others */
#define EASY_BEYOND 35.0f       /* m from the ball: from here out he only jogs */
#define EASY_PACE 2.8f          /* m/s: a man whose side has the ball keeps on the move */
#define EASY_PACE_WITHOUT 1.7f  /* m/s: walking and jogging, when it is the other side's or nobody's */
#define DEAD_BALL_PACE 5.0f     /* m/s: finding a place for a free or a sideline cut. Nobody sprints to one */
/* How they defend. These eight were set by what worked (#831): over 4,380 of our own matches each side was given its own at
 * random, and the score said which were worth having. */
#define BEHIND_BALL 14.0f       /* m the side without the ball drops off */
#define MARK_WITHIN 90.0f       /* m from his own goal that an opponent is picked up */
#define MARK_BALL_SIDE 0.8f     /* 0: the marker stands between his man and goal; 1: between his man and the ball */
#define MARK_ROOM 1.8f          /* m from him */
#define COVER_AHEAD 10.0f       /* m goal-side of the carrier: where the second man waits for him */
#define COVER_FROM 30.0f        /* m he will come to do it */
#define COVER_UNTIL 10.0f       /* m from goal: nearer than this the backs have it */
#define HEAD_OFF 3.0f           /* m in front of the carrier: where the first man makes for, when he is behind him */
#define COVER_FROM_SWEEPING 12.0f   /* their spare man does most of it, further back. With nobody at all they lost 57 in 100 to a press */
#define COVER_FROM_PRESSING 16.0f   /* they have gone high: fewer men near enough */
#define WATCH_WITHIN 5.0f       /* m from where the ball will land */
#define WATCH_PACE 4.5f         /* m/s: faster than this he looks where he is going */
#define MARK_LEAD 0.8f          /* s: how early a marker drops off a man running at goal */
#define RUN_MOST (AI_SPEED * 1.1f)  /* quick counties and roles run a little over AI_SPEED */
#define CPU_CARRY_SPEED 7.6f
#define SHOT_WITHIN 72.0f       /* m from goal: further out than this it is a delivery */
#define SHOT_NEAR_POSTS 12.0f   /* m from the middle of the goal, where his strike is going */
#define LOW_SHOT_LIFT 1.5f      /* m/s: under this he is drilling it at goal, and it goes where he puts it */
#define HANDPASS_HEIGHT 1.1f    /* m: he slaps it in front of his chest */
#define HANDPASS_SPEED 9.0f     /* m/s off the fist, plus a little with distance */
#define CUT_OFF_TIME 0.5f
#define CARRY_HAND_STEPS 2      /* running, he has it on the hurley well before the four-step limit */
#define CARRY_MIN_TIME 1.05f    /* get the ball in, look up, then choose */
#define TACTICAL_TACKLE_COMMIT 0.20f
#define SHOULDER_SHARE 0.25f            /* and this many who cannot get at the ball put a shoulder in instead */
#define SHOVE_SPEED 1.5f                /* m/s sideways a full shoulder sends a man, dying away as he finds his feet */
#define TACKLE_STRIP_SHARE 0.5f         /* half the clean tackles win the ball, half are ridden */
#define KICK_EARLY_SCORE 14.0f
#define AI_CHASE_FAR 7.25f          /* closing on a human carrier, still not a sprint past him */
#define AI_CHASE_NEAR 6.35f         /* inside 8 m: hold, do not outrun the man on the ball */
#define STRIDE_CATCH_RADIUS 0.95f
#define STRIDE_CATCH_LOW 0.55f
#define STRIDE_CATCH_HIGH 2.05f
#define CATCH_FASTEST 32.0f         /* m/s: a team-mate's ball, as fast as he and it are closing. At 24 nobody running to meet a
                                     * pass of 20 m or more could hold it, and it flew on past him */
#define HIGH_FIELD_RADIUS 2.1f
#define HIGH_FIELD_REACH 4.2f
#define KICKER_PICKUP_GUARD 3.5f
#define CPU_TACKLE_RANGE 2.05f
#define CPU_TACKLE_COMMIT_TIME 0.70f
#define JOCKEY_SPEED 5.4f
#define STAMINA_DRAIN 0.048f        /* full bar lasts about 20 s of sprinting */
#define PICKUP_ANIMATION_TIME 0.45f
#define FOOT_PICKUP_RADIUS 1.6f

static const GaaSportProfile *sport_profile(void)
{
    return gaa_profile_hurling();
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
    case GAME_EVENT_PENALTY: case GAME_EVENT_TACKLE_BEHIND:
    case GAME_EVENT_TACKLE_SHOULDER: case GAME_EVENT_SQUARE_BALL:
    case GAME_EVENT_ADVANTAGE_CALLBACK: case GAME_EVENT_THROW_IN_FOUL: case GAME_EVENT_HAND_SCORE:
        ref->signal = GAME_SIGNAL_FREE; break;
    case GAME_EVENT_POINT: ref->signal = GAME_SIGNAL_POINT; break;
    case GAME_EVENT_GOAL: ref->signal = GAME_SIGNAL_GOAL; break;
    case GAME_EVENT_WIDE: ref->signal = GAME_SIGNAL_WIDE; break;
    case GAME_EVENT_KICKOUT_TOUCHED:
    case GAME_EVENT_THROW_IN: case GAME_EVENT_EXTRA_TIME: case GAME_EVENT_SHOOTOUT:
        ref->signal = GAME_SIGNAL_THROW; break;
    case GAME_EVENT_DISSENT:
        ref->signal = GAME_SIGNAL_FREE; break;
    case GAME_EVENT_YELLOW_CARD: case GAME_EVENT_BLACK_CARD: case GAME_EVENT_RED_CARD:
    case GAME_EVENT_SECOND_YELLOW: case GAME_EVENT_BLACK_PENALTY:
        game->event_time = 3.0f;
        ref->signal = GAME_SIGNAL_CARD;
        ref->signal_time = game->card_time > 0.0f ? game->card_time : 2.5f;
        ref->signal_dir = game->event_team == 0 ? 1.0f : -1.0f;
        return;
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

HurlingRoleProfile game_role_profile(int player_index)
{
    if (player_index == 0) return (HurlingRoleProfile){ 0.94f, 1.12f, 0.15f, 0.92f };
    if (player_index <= 3) return (HurlingRoleProfile){ 0.97f, 1.02f, 0.06f, 1.12f };
    if (player_index <= 6) return (HurlingRoleProfile){ 1.02f, 1.03f, 0.06f, 1.06f };
    if (player_index <= 8) return (HurlingRoleProfile){ 1.04f, 1.06f, 0.14f, 1.04f };
    if (player_index <= 11) return (HurlingRoleProfile){ 1.03f, 1.04f, 0.08f, 0.96f };
    return (HurlingRoleProfile){ 1.01f, 1.07f, 0.10f, 0.94f };
}

HurlingCountyProfile game_county_profile(int county_index)
{
    static const HurlingCountyProfile kCounties[GAME_TEAM_COUNT] = {
        { 1.01f, 1.00f, 0.96f },  /* North Coast: balanced pace & deep engine */
        { 0.99f, 1.04f, 0.98f },  /* River County: heavy long-range strikers */
        { 1.03f, 0.98f, 1.03f },  /* Red Valley: fast running counter-attackers */
        { 0.98f, 1.01f, 0.94f },  /* Highland: durable high-stamina grinders */
    };
    if (county_index < 0 || county_index >= GAME_TEAM_COUNT)
        return (HurlingCountyProfile){ 1.0f, 1.0f, 1.0f };
    return kCounties[county_index];
}

static float role_speed_scale(const GameState *game, int team, int player_index)
{
    int county = team == 0 ? game->home_team : game->away_team;
    if (!game->use_role_profiles) return 1.0f;
    return game_role_profile(player_index).speed_scale *
           game_county_profile(county).speed_scale;
}

static float role_strike_scale(const GameState *game, int team, int player_index)
{
    int county = team == 0 ? game->home_team : game->away_team;
    if (!game->use_role_profiles) return 1.0f;
    return game_role_profile(player_index).strike_power_scale *
           game_county_profile(county).strike_power_scale;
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
    game->ball_on_hurley = 0;
    game->ball.x = GAME_PITCH_LENGTH * 0.5f;
    game->ball.z = GAME_PITCH_WIDTH * 0.5f;
    game->ball.height = 0.25f;
    game->ball.velocity_x = 0.0f;
    game->ball.velocity_z = 0.0f;
    game->ball.velocity_y = 0.0f;
    game->ball.curve = 0.0f;
    game->ball.spin_angle = 0.0f;
    game->ball.spin_rate = 0.0f;
    game->ball.in_flight = 0;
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
    game->last_release_action = GAME_ACT_NONE;
    game->ball_on_hurley = 0;
    game->duel_kind = GAME_DUEL_NONE;
    game->restart_type = GAME_RESTART_NONE;
    game->restart_time = 0.0f;
    game->restart_walk_team = game->restart_walk_player = -1;
    game->restart_wait = 0.0f;
    game->restart_clear = 1;
    game->prev_ball_team = team;
    game->prev_ball_player = player;
    game->penalty_active = 0;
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
    game->team_selected[0] = 9;
    game->team_selected[1] = 9;
    game->human_team[0] = 1;
    game->human_team[1] = 0;
    game->home_team = 0;
    game->away_team = 1;
    game->step_time = 0.0f;
    game->event_time = 0.0f;
    game->pickup_delay = 0.0f;
    game->cpu_possession_time = 0.0f;
    game->steps_carried = 0;
    game->cpu_tackle_plan = 0;
    for (int t = 0; t < 2; t++)
        game->cpu_tuning[t] = *gaa_difficulty_tuning(GAA_DIFFICULTY_AFL);   /* #825: identity = today */
    game->assist_profile = GAA_ASSISTS_STANDARD;    /* #825: today's defaults */
    game->hook_block_assist = 0;                    /* Hurling-only aid: off today */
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
    game->keeper_guess = 1;
    game->half = 1;
    game->event_team = 0;
    game->rng = 12345u;
    game->ai_support = 0;
    game->learned_passing = 3;
    game->assist_target = -1;
    game->kickout_plan = 2;         /* long middle until the taker picks */
    game->press_height = 1;         /* zonal */
    game->contest_grade = 0;
    game->use_shared_contracts = 1;
    game->use_role_profiles = 0;
    game->pass_assist_mode = 0;
    game->advantage_enabled = 0;
    game->advantage_team = -1;
    game->advantage_time = 0.0f;
    game->advantage_x = 0.0f;
    game->advantage_z = 0.0f;
    game->advantage_foul = GAME_FOUL_NONE;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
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
    memset(game->player_goals, 0, sizeof game->player_goals);
    memset(game->player_points, 0, sizeof game->player_points);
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
    if (shape < GAME_TACTIC_TRADITIONAL || shape > GAME_TACTIC_PRESS)
        shape = GAME_TACTIC_TRADITIONAL;
    game->tactical_shape[team] = shape;
}

const char *game_tactical_shape_name(int shape)
{
    switch (shape) {
    case GAME_TACTIC_SWEEPER: return "SWEEPER";
    case GAME_TACTIC_PRESS: return "PRESS";
    default: return "TRAD";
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
    [GAME_ACT_NONE] = 0.0f,
    [GAME_ACT_KICK] = 0.75f,
    [GAME_ACT_FREE_KICK] = 1.0f,
    [GAME_ACT_KICKOUT] = 1.2f,
    [GAME_ACT_GROUND_KICK] = 0.8f,
    [GAME_ACT_HANDPASS] = 0.35f,
    [GAME_ACT_SOLO] = 0.4f,
    [GAME_ACT_PICKUP] = 0.45f,
    [GAME_ACT_TACKLE] = 0.4f,
    [GAME_ACT_DIVE] = 1.2f,
    [GAME_ACT_CATCH] = 0.7f,
    [GAME_ACT_HOOK] = 0.8f,
    [GAME_ACT_BLOCK] = 0.8f,
    [GAME_ACT_HEAD_HIT] = 0.8f,
    [GAME_ACT_TRIP] = 0.9f,
    [GAME_ACT_FALL] = 1.3f
};

void game_set_action_timing(int action, float contact, float duration)
{
    if (action <= GAME_ACT_NONE || action >= GAME_ACT_COUNT) return;
    action_contact[action] = contact;
    action_duration[action] = duration;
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

/* Ring colour from the steps taken since the last solo or catch. */
int game_step_ring(const GameState *game)
{
    return gaa_step_ring(game->steps_carried, game->step_time);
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

/* #825 assist profiles. STANDARD reproduces today's frontend defaults exactly
 * (pass assist Assisted, support runs on - the frontend enables them today,
 * no auto hook/block); Arcade adds the hurling-only auto hook/block duel;
 * Simulation strips the pass help and the support runs. Player aids only -
 * rules and physics untouched. */
void game_apply_assist_profile(GameState *game, GaaAssistProfile profile)
{
    if (profile < GAA_ASSISTS_ARCADE || profile >= GAA_ASSISTS_COUNT)
        profile = GAA_ASSISTS_STANDARD;
    game->assist_profile = profile;
    game->pass_assist_mode = profile == GAA_ASSISTS_SIMULATION ? 2 : 0;
    game->ai_support = profile != GAA_ASSISTS_SIMULATION;
    game->hook_block_assist = profile == GAA_ASSISTS_ARCADE;
}

/* #825: both games read the same GaaMatchSettings struct. */
void game_apply_match_settings(GameState *game, const GaaMatchSettings *settings)
{
    if (!settings) return;
    game->cpu_tuning[0] = *gaa_difficulty_tuning(settings->difficulty);
    game->cpu_tuning[1] = *gaa_difficulty_tuning(settings->difficulty);
    game_apply_assist_profile(game, settings->assists);
    if (settings->hook_block_assist) game->hook_block_assist = 1;  /* additive option */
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

int game_in_small_rectangle(int defending_team, float x, float z)
{
    return gaa_in_small_rectangle(defending_team, x, z);
}

static SportsGoalTarget hurling_goal_target_for(int defending_team)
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
    in->reach = 1.45f; /* hurley reach extends keeper horizontal block */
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
    return player->action != GAME_ACT_NONE && player->action != GAME_ACT_SOLO;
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
    player->shouldering = 0;
}

static void perform_release(GameState *game, int team, int index)
{
    GamePlayer *player = &game->players[team][index];
    int is_restart = game->restart_pending;
    int restart_type = game->restart_type;
    int action = player->action;

    game->ball_team = -1;
    game->ball_player = -1;
    game->ball_on_hurley = 0;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->ball.x = player->x + player->release_dx * 0.6f;
    game->ball.z = player->z + player->release_dz * 0.6f;
    game->ball.height = action == GAME_ACT_GROUND_KICK ? GAME_BALL_REST + 0.05f :
                        action == GAME_ACT_HANDPASS ? HANDPASS_HEIGHT : 0.6f;
    /* sideline kicks are struck from outside the line: start the flight on the line */
    game->ball.z = clampf(game->ball.z, 0.05f, GAME_PITCH_WIDTH - 0.05f);
    game->ball.x = clampf(game->ball.x, 0.05f, GAME_PITCH_LENGTH - 0.05f);
    game->ball.velocity_x = player->release_dx * player->release_speed;
    game->ball.velocity_z = player->release_dz * player->release_speed;
    game->ball.velocity_y = player->release_lift;
    game->ball.curve = clampf(player->release_curve, -1.0f, 1.0f);
    /* Rotation is deterministic simulation state, tied to strike speed and swerve. */
    game->ball.spin_rate = clampf(player->release_speed * 2.8f +
                                  game->ball.curve * 5.0f, -120.0f, 120.0f);
    game->ball.in_flight = 1;
    game->pickup_delay = 0.2f;
    game->last_release_team = team;
    game->last_release_player = index;
    game->last_release_action = action;
    game->last_touch_team = team;
    game->square_ball_team = -1;
    game->square_ball_set_play = is_restart;
    game->restart_pending = 0;
    game->restart_type = GAME_RESTART_NONE;
    game->kickout_in_progress = is_restart && (restart_type == GAME_RESTART_KICKOUT ||
                                               restart_type == GAME_RESTART_NONE);
    game->kickout_team = game->kickout_in_progress ? team : -1;
    game->from_kickout = action == GAME_ACT_KICKOUT;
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

static int count_steps(GameState *game, float distance);

/* Keep two bodies from sharing the same ground after a challenge. */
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

/* Players are solid.  Everyone closer than a shoulder's width eases apart, half each, at walking pace at most so nobody
 * pops sideways.  All pushes are worked out before any is applied, so neither side nor shirt number gains. */
#define BODY_WIDTH 0.70f
#define BODY_EASE_SPEED 5.0f
static int body_is_solid(const GamePlayer *p)
{
    return p->off == 0 && p->action != GAME_ACT_FALL && p->action != GAME_ACT_DIVE;
}

/* A man who has taken a shoulder is carried sideways by it until he finds his feet. */
static void carry_shoves(GameState *game, float delta_time)
{
    int i;
    if (!game->tactical_ai || game->restart_pending || game->shootout_active) return;
    for (i = 0; i < GAME_MATCH_SIDE_COUNT * GAME_TEAM_SIZE; i++) {
        GamePlayer *p = &game->players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
        float pace;
        if (p->stumble_time <= 0.0f) { p->bump_x = p->bump_z = 0.0f; continue; }
        if (p->off || p->bump_x * p->bump_x + p->bump_z * p->bump_z < 0.75f * 0.75f) continue;       /* a flick only knocks him off his stride */
        pace = SHOVE_SPEED * fminf(p->stumble_time / 0.30f, 1.0f) * delta_time;
        p->x = clampf(p->x + p->bump_x * pace, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        p->z = clampf(p->z + p->bump_z * pace, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        tactical_observe_physics(&p->tactical_observation, TACTICAL_PHYSICS_CONTACT);
    }
}

static void keep_bodies_apart(GameState *game, float delta_time)
{
    float push_x[GAME_MATCH_SIDE_COUNT * GAME_TEAM_SIZE] = { 0 }, push_z[GAME_MATCH_SIDE_COUNT * GAME_TEAM_SIZE] = { 0 };
    int i, j, n = GAME_MATCH_SIDE_COUNT * GAME_TEAM_SIZE;
    if (game->restart_pending || game->shootout_active) return;
    for (i = 0; i < n; i++) {
        const GamePlayer *a = &game->players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
        if (!body_is_solid(a)) continue;
        for (j = i + 1; j < n; j++) {
            const GamePlayer *b = &game->players[j / GAME_TEAM_SIZE][j % GAME_TEAM_SIZE];
            float dx = b->x - a->x, dz = b->z - a->z, d2 = dx * dx + dz * dz, d, half;
            if (d2 >= BODY_WIDTH * BODY_WIDTH || !body_is_solid(b)) continue;
            if (game->duel_kind == GAME_DUEL_SHOULDER && game->ball_team == 1 - game->duel_team && d2 > 0.5f * 0.5f &&
                ((a == &game->players[game->duel_team][game->duel_player] && b == &game->players[game->ball_team][game->ball_player]) ||
                 (b == &game->players[game->duel_team][game->duel_player] && a == &game->players[game->ball_team][game->ball_player]))) continue;     /* they are meant to be touching */
            d = sqrtf(d2);
            if (d < 0.02f) { dx = 0.0f; dz = 1.0f; d = 1.0f; half = BODY_WIDTH * 0.5f; }   /* on the same spot: across the pitch */
            else half = (BODY_WIDTH - d) * 0.5f;
            push_x[i] -= dx / d * half; push_z[i] -= dz / d * half;
            push_x[j] += dx / d * half; push_z[j] += dz / d * half;
        }
    }
    for (i = 0; i < n; i++) {
        GamePlayer *p = &game->players[i / GAME_TEAM_SIZE][i % GAME_TEAM_SIZE];
        float length = sqrtf(push_x[i] * push_x[i] + push_z[i] * push_z[i]), most = BODY_EASE_SPEED * delta_time, k;
        if (length <= 0.0f) continue;
        k = length > most ? most / length : 1.0f;
        p->x = clampf(p->x + push_x[i] * k, 1.0f, GAME_PITCH_LENGTH - 1.0f);
        p->z = clampf(p->z + push_z[i] * k, 1.0f, GAME_PITCH_WIDTH - 1.0f);
        tactical_observe_physics(&p->tactical_observation, TACTICAL_PHYSICS_CONTACT);
    }
}

/* #1050: actions a player performs on the move. Dives, falls and every placed or dead-ball
 * strike keep their stop. A tackler used to stop dead as he swung. */
static int runs_through(int action)
{
    if (action == GAME_ACT_TACKLE || action == GAME_ACT_HOOK || action == GAME_ACT_BLOCK) return 1;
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
    case GAME_ACT_TACKLE: case GAME_ACT_HOOK: case GAME_ACT_BLOCK: *settle = 2.0f; *brake = 8.0f; break;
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
    if (player->action == GAME_ACT_TACKLE || player->action == GAME_ACT_HOOK || player->action == GAME_ACT_BLOCK) {
        if (!game->tactical_ai) return;
        if (game->duel_kind != GAME_DUEL_NONE && game->duel_team == team && game->duel_player == index) return;      /* update_duel() has him */
    }
    speed = player_speed_now(player);
    if (speed < 0.05f) return;
    run_through_speed(player, player->action_time, &settle, &brake);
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
    player->pass_to = 0;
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

static float lift_for(float distance, float speed, float from_h, float cross_height);
/* A struck pass is aimed as the swing begins and leaves over half a second later, when the man it is for has moved. The
 * striker looks up again as he meets the ball, and can still turn it a little. */
static void look_up(GameState *game, int team, int index)
{
    GamePlayer *p = &game->players[team][index];
    const GamePlayer *m;
    float bx, bz, dx, dz, d, speed, time, along;
    int to = p->pass_to - 1;
    p->pass_to = 0;
    if (to < 0 || to == index || p->action != GAME_ACT_KICK || game->players[team][to].off) return;
    m = &game->players[team][to];
    bx = p->x + p->release_dx * 0.6f;
    bz = p->z + p->release_dz * 0.6f;
    d = sqrtf(distance_squared(m->x, m->z, bx, bz));
    time = d / (15.0f + d * 0.3f);
    dx = clampf(m->x + m->vel_x * time * 0.9f, 3.0f, GAME_PITCH_LENGTH - 3.0f) - bx;
    dz = clampf(m->z + m->vel_z * time * 0.9f, 3.0f, GAME_PITCH_WIDTH - 3.0f) - bz;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 8.0f || d > 46.0f) return;
    along = (dx * p->release_dx + dz * p->release_dz) / d;
    if (along < 0.86f) return;                          /* more than 30 degrees off: too late, it goes where he meant it */
    speed = 15.0f + d * 0.3f;
    p->release_dx = p->facing_x = dx / d;
    p->release_dz = p->facing_z = dz / d;
    p->release_speed = speed;
    p->release_lift = lift_for(d, speed, 0.6f, 1.3f);
}

/* Where a short, long, or wing puck-out is aimed. */
static void kickout_spot(int team, int plan, float *x, float *z)
{
    gaa_kickout_spot(sport_profile(), team, plan, x, z);
}

/* Hooked or blocked: the hurley was met before it reached the ball. */
#define SWING_STOP_RECOVER 0.30f
int game_swing_stopped(const GamePlayer *player)
{
    return player->action_released && player->release_speed == 0.0f &&
           (player->action == GAME_ACT_KICK || player->action == GAME_ACT_FREE_KICK || player->action == GAME_ACT_GROUND_KICK);
}

static void update_actions(GameState *game, float delta_time)
{
    int team, index;
    for (team = 0; team < 2; team++) {
        for (index = 0; index < GAME_TEAM_SIZE; index++) {
            if (game->players[team][index].off) continue;
            GamePlayer *player = &game->players[team][index];
            if (player->tackle_cooldown > 0.0f) player->tackle_cooldown -= delta_time;
            if (player->action == GAME_ACT_NONE) continue;
            player->action_time += delta_time;
            if (player_busy(player) && !human_controls(game, team, index))
                run_through(game, team, index, delta_time);
            if (player->action == GAME_ACT_HEAD_HIT && !player->action_released) {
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
                    if (team == 0 && game->assist_target >= 0 &&
                        (player->action == GAME_ACT_HANDPASS || player->action == GAME_ACT_KICK))
                        refresh_late_lock(game, index);
                    if (player->pass_to) look_up(game, team, index);
                    perform_release(game, team, index);
                } else
                    player->action_released = 1;   /* lost the ball first */
            }
            if (player->action_time >= game_action_duration(player->action) ||
                (game_swing_stopped(player) && player->action_time >= game_action_contact(player->action) + SWING_STOP_RECOVER))
                player->action = GAME_ACT_NONE;
        }
    }
}

/* Lofted trajectory that crosses the goal line at `cross_height`. */
static float lift_for(float distance, float speed, float from_h, float cross_height)
{
    float t = fmaxf(distance, 1.0f) / fmaxf(speed, 1.0f);
    return (cross_height - from_h + 0.5f * GAME_BALL_GRAVITY * t * t) / t;
}

/* ------------------------------------------------------------------------
 * Restarts: kick-outs, frees, sidelines, 45s, penalties, throw-in
 * ---------------------------------------------------------------------- */
static float player_speed_now(const GamePlayer *player);
static int nearest_player_of(const GameState *game, int team, float x, float z, int skip_keeper);

/* Rule 2.4 / 4.17: 20 m from a free or a 65, 13 m from a sideline cut. */
float game_restart_ring(const GameState *game)
{
    return game->restart_type == GAME_RESTART_FREE || game->restart_type == GAME_RESTART_65M
               ? GAME_FREE_RADIUS : GAME_KICKOUT_ARC_RADIUS;
}

static void clear_radius(GameState *game, int kicker_team, int kicker,
                         float cx, float cz, float radius)
{
    int team, player;
    const GaaSportProfile *profile = sport_profile();
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            float nx, nz;
            GamePlayer *member;
            if (game->players[team][player].off) continue;
            member = &game->players[team][player];
            if (team == kicker_team && player == kicker) continue;
            if (game->restart_type == GAME_RESTART_PENALTY && player == 0 &&
                team != kicker_team) continue;        /* keeper stays on the line */
            if (gaa_clearance_push(profile, cx, cz, member->x, member->z, radius, &nx, &nz)) {
                member->x = nx;
                member->z = nz;
                tactical_observe_physics(&member->tactical_observation,
                                         TACTICAL_PHYSICS_RESTART_PLACEMENT);
            }
        }
    }
}

/* Rule 2.6: everybody but the man taking it is outside the 20 m line until a puck-out is struck. Rule 2.4 (c): the
 * same for a free from the middle of that line for a technical foul in the large rectangle, except that five
 * defenders may stand on the goal line. Returns the longest way anybody still has to go. */
#define LINE_MEN 5
static float clear_the_twenty(GameState *game, int taker_team, int taker, float most)
{
    int line = game->restart_type == GAME_RESTART_FREE && game->line_free, t, p, men = 0;
    float gx, left = 0.0f, in;
    if (game->restart_type != GAME_RESTART_KICKOUT && !line) return 0.0f;
    gx = line ? goal_x_of(taker_team) : goal_x_of(1 - taker_team);
    in = gx > GAME_PITCH_LENGTH * 0.5f ? -1.0f : 1.0f;
    for (t = 0; t < 2; t++)
        for (p = 0; p < GAME_TEAM_SIZE; p++) {
            static const float ALONG[LINE_MEN] = { 0.0f, -1.25f, 1.25f, -2.5f, 2.5f };
            GamePlayer *m = &game->players[t][p];
            float wx = m->x, wz = m->z, dx, dz, d;
            if (m->off || (t == taker_team && p == taker)) continue;
            if (line && t != taker_team && men < LINE_MEN) {      /* the goalkeeper and the full-back line */
                wx = gx + in * 0.3f;
                wz = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(t, ALONG[men++]);
            } else if ((m->x - gx) * in < GAME_KICKOUT_LINE + 0.3f) wx = gx + in * (GAME_KICKOUT_LINE + 0.3f);
            else continue;
            dx = wx - m->x;
            dz = wz - m->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 0.01f) continue;
            if (d > most) { dx *= most / d; dz *= most / d; left = fmaxf(left, d - most); }
            m->x += dx;
            m->z += dz;
            tactical_observe_physics(&m->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
        }
    return left;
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
                gaa_penalty_keeper_pose(profile, kicker_team, gx, 0, member->x, 0,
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
            {       /* rule 2.4 (b): and outside the arc */
                float in = gx > GAME_PITCH_LENGTH * 0.5f ? -1.0f : 1.0f, across = fabsf(member->z - GAME_PITCH_WIDTH * 0.5f), arc = 13.3f;
                if (across < arc) {
                    float edge = GAME_KICKOUT_LINE + sqrtf(arc * arc - across * across);
                    if ((member->x - gx) * in < edge) member->x = gx + in * edge;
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

/* Everyone the rules move for this restart, `most` metres this tick. Returns the longest way still to go. */
static float make_room(GameState *game, int team, int kicker, float x, float z, float most)
{
    int holder_team = game->ball_team, holder = game->ball_player, t, p;
    float left = 0.0f, ring = game->restart_type == GAME_RESTART_KICKOUT ? GAME_KICKOUT_LINE - GAME_PUCKOUT_SPOT + 1.0f : game_restart_ring(game);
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
                if (m->off || (t == team && p == kicker)) continue;
                if (game->line_free && game->restart_type == GAME_RESTART_FREE && t != team && fabsf(m->x - goal_x_of(team)) < GAME_KICKOUT_LINE) continue;     /* on their way to the goal line */
                left = fmaxf(left, keep_out_of_ring(game, t, m, x, z, ring, most));
            }
        left = fmaxf(left, clear_the_twenty(game, team, kicker, most));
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
    late = game->restart_wait >= RESTART_WAIT_MAX;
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
    {   /* a puck-out swing takes over a second, so it may begin as the last of them leave */
        int puckout = game->restart_type == GAME_RESTART_KICKOUT;
        game->restart_clear = make_room(game, team, kicker, game->ball.x, game->ball.z,
                                        (puckout || game_restart_ring(game) > GAME_KICKOUT_ARC_RADIUS ? RESTART_RUN_SPEED : AI_JOG_SPEED) * delta_time) < (puckout ? 8.0f : 0.2f);
    }
    if (late && !game->restart_clear) {
        if (game->restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
        clear_radius(game, team, kicker, game->ball.x, game->ball.z, game_restart_ring(game));
        clear_the_twenty(game, team, kicker, 1000.0f);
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
    game->ball.spin_angle = 0.0f;
    game->ball.spin_rate = 0.0f;
    game->ball.in_flight = 0;
    game->pickup_delay = 0.0f;
    game->pickup_team = game->pickup_player = -1;
    game->last_touch_team = team;
    game->square_ball_team = -1;
    game->square_ball_set_play = 0;
    game->restart_pending = 1;
    game->restart_type = restart_type;
    game->from_kickout = 0;
    game->restart_time = 0.0f;
    game->advantage_team = -1;
    game->advantage_time = 0.0f;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->penalty_active = 0;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->prev_ball_team = team;
    game->prev_ball_player = kicker;
    if (!walk) {
        if (restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
        clear_radius(game, team, kicker, x, z, game_restart_ring(game));
        clear_the_twenty(game, team, kicker, 1000.0f);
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

/* How far a puck-out has gone from where it was struck. */
static float puckout_travel(const GameState *game)
{
    float x = game->kickout_team == 0 ? GAME_PUCKOUT_SPOT : GAME_PITCH_LENGTH - GAME_PUCKOUT_SPOT;
    return sqrtf(distance_squared(game->ball.x, game->ball.z, x, GAME_PITCH_WIDTH * 0.5f));
}

static void start_kickout(GameState *game, int team)
{
    /* Taken from inside the small rectangle, everyone else outside the 20 m line until it is struck
     * (hurling's own rule; the 20 m line itself is where football's old kick-out came from). */
    float x, z;
    gaa_kickout_origin(sport_profile(), team, &x, &z);
    x = team == 0 ? GAME_PUCKOUT_SPOT : GAME_PITCH_LENGTH - GAME_PUCKOUT_SPOT;
    game->event_team = team;
    /* read from the generator without advancing it, like carry_budget */
    game->puckout_plan = 0;
    game->puckout_mix = (float)((game->rng >> 11) & 255u) / 256.0f;
    place_restart(game, team, 0, x, z, GAME_RESTART_KICKOUT);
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

/* Free puck to `team` where the foul happened. Rule 2.2 (a) and (b): a defender's foul inside his own
 * 20 m line is brought out to that line, in front of goal if it was in the large rectangle. */
static void award_free(GameState *game, int team, float x, float z, GameEvent event)
{
    int kicker;
    game->line_free = gaa_in_large_rectangle(1 - team, x, z);
    if (game->line_free) z = GAME_PITCH_WIDTH * 0.5f;
    if (fabsf(goal_x_of(team) - x) < GAME_KICKOUT_LINE)
        x = goal_x_of(team) - (team == 0 ? GAME_KICKOUT_LINE : -GAME_KICKOUT_LINE);
    x = clampf(x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    z = clampf(z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    kicker = nearest_player_of(game, team, x, z, 1);
    game->fouls++;
    game->event_team = team;
    place_restart(game, team, kicker, x, z, GAME_RESTART_FREE);
    set_event(game, event);
}

/* ------------------------------------------------------------------------
 * Match discipline, sin bins, marks, and dissent.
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

/* Dissent at a free (rule 6.4): taken 13 m more advantageous, up to the opponents' 20 m line. The 50 m is football's. */
/* Rule 6.4: moved up once. More of it on the same occasion is a caution under rule 6.1. */
static void apply_dissent(GameState *game, int team)
{
    GamePlayer *k;
    if (!game->restart_pending || game->ball_team != team || game->ball_player < 0) return;
    k = &game->players[team][game->ball_player];
    k->x = game->ball.x = team == 0 ? fmaxf(game->ball.x, fminf(game->ball.x + GAME_DISSENT_ADVANCE, GAME_PITCH_LENGTH - GAME_KICKOUT_LINE))
                                    : fminf(game->ball.x, fmaxf(game->ball.x - GAME_DISSENT_ADVANCE, GAME_KICKOUT_LINE));
    clear_radius(game, team, game->ball_player, game->ball.x, game->ball.z, game_restart_ring(game));
    game->event_team = team;
    set_event(game, GAME_EVENT_DISSENT);
    sync_selected_player(game);
    if (game->card_time <= 0.0f && frand01(game) < game->dissent_chance) {
        int who = nearest_player_of(game, 1 - team, game->referee.x, game->referee.z, 1);
        issue_card(game, 1 - team, who, GAA_CARD_YELLOW, 0);
    }
}

/* Is there an advantage to play?  The referee used to wave play on for every foul on a man who still had the ball, so a match
 * of a dozen fouls had one free.  He lets it go when the man is away: on the move towards goal with nobody else near him. */
#define ADVANTAGE_ROOM 12.0f             /* m */
static int advantage_is_on(const GameState *game, int team, int player, int offender)
{
    const GamePlayer *p = &game->players[team][player];
    float dir = team == 0 ? 1.0f : -1.0f;
    int i;
    if (p->vel_x * dir < 3.0f) return 0;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        if (d->off || i == offender || i == 0) continue;
        if ((d->x - p->x) * dir > -2.0f && distance_squared(d->x, d->z, p->x, p->z) < ADVANTAGE_ROOM * ADVANTAGE_ROOM) return 0;
    }
    return 1;
}

/* A foul by (off_team, off_idx) on the opposition at (x, z). */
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
                    fouled, x, z, game->advantage_enabled, game->ball_team,
                    game->advantage_team, game->restart_pending, &decision);
    /* Rule 5.45: hurling's black card is only for denying a goal-scoring chance. A pull-down or a trip
     * anywhere else is a caution (Category I). The sin-bin for any cynical foul is football's. */
    if (decision.card == GAA_CARD_BLACK && !gaa_goal_chance_zone(fouled, x, z)) decision.card = GAA_CARD_YELLOW;
    if (call == GAME_EVENT_TACKLE_BEHIND || call == GAME_EVENT_TACKLE_SHOULDER) {      /* rule 5.11: a caution the second time */
        o->charges++;
        if (o->charges >= 2 && decision.card == GAA_CARD_NONE) decision.card = GAA_CARD_YELLOW;
    }
    game->last_foul_type = decision.foul;
    if (decision.play_advantage && (!game->tactical_ai || advantage_is_on(game, fouled, game->ball_player, off_idx))) {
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

/* Rules of control 1.3 (iii) and definition 24: in hurling the referee throws the ball in along the ground between the
 * players. (Up over their heads is football's.) It leaves his hand at the knee, skips and rolls, and they pull for it. */
#define THROW_IN_HEIGHT 0.40f
static void roll_it_in(GameState *game, float vx, float vz, int home_man, int away_man)
{
    game->ball.velocity_x = vx;
    game->ball.velocity_z = -vz;            /* on past them, away from him */
    game->ball.velocity_y = 0.0f;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.4f;
    game->throw_in_man[0] = home_man;
    game->throw_in_man[1] = away_man;
}

/* A throw-in away from the middle: one man from each side, everybody else 13 m away (2.4 (a), 2.8). It restarts play
 * after a puck-out is cancelled (4.15, 4.26 to 4.29): on the 20 m line in front of the goal it was struck from. */
static void throw_in_between(GameState *game, float x, float z, GameEvent event)
{
    int man[2], t, p;
    float toss = ((game->rng >> 9) ^ (game->rng >> 14)) & 1u ? 1.0f : -1.0f;
    for (t = 0; t < 2; t++) man[t] = nearest_player_of(game, t, x, z, 1);
    reset_ball(game, -1, -1);
    for (t = 0; t < 2; t++)
        for (p = 0; p < GAME_TEAM_SIZE; p++) {
            GamePlayer *m = &game->players[t][p];
            float nx, nz;
            if (m->off) continue;
            m->action = GAME_ACT_NONE;
            m->jump_time = 0.0f;
            if (p == man[t]) {
                m->x = x + (t == 0 ? -1.2f : 1.2f);
                m->z = z;
                m->facing_x = t == 0 ? 1.0f : -1.0f;
                m->facing_z = 0.0f;
            } else if (p != 0 && gaa_clearance_push(sport_profile(), x, z, m->x, m->z, GAME_KICKOUT_ARC_RADIUS, &nx, &nz)) {
                m->x = nx;
                m->z = nz;
            } else continue;
            tactical_observe_physics(&m->tactical_observation, TACTICAL_PHYSICS_RESTART_PLACEMENT);
        }
    game->ball.x = x;
    game->ball.z = z;
    game->ball.height = THROW_IN_HEIGHT;
    roll_it_in(game, 0.35f * toss, 0.8f, man[0], man[1]);
    game->restart_pending = 0;
    game->restart_type = GAME_RESTART_THROW_IN;
    game->throw_in_active = 0;          /* the 45 m lines are only for the start of a half */
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->from_kickout = 0;
    game->pickup_team = game->pickup_player = -1;
    game->prev_ball_team = game->prev_ball_player = -1;
    game->referee.x = x;
    game->referee.z = z + 2.2f;
    game->referee.facing_x = 0.0f;
    game->referee.facing_z = -1.0f;
    if (game->human_team[0]) game_select_player(game, man[0]);
    if (game->human_team[1]) game->team_selected[1] = man[1];
    sync_selected_player(game);
    game->event_team = -1;
    set_event(game, event);
}

void game_start_half(GameState *game, int half)
{
    int team, player;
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
        /* Rule 2.1: two men from each side, one behind the other in their own half; everyone else behind
         * the 45 m lines. (One each, with the other two on the sidelines, is football's throw-in.) */
        game->players[team][7].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -1.2f : 1.2f);
        game->players[team][7].z = GAME_PITCH_WIDTH * 0.5f;
        game->players[team][8].x = GAME_PITCH_LENGTH * 0.5f + (team == 0 ? -3.4f : 3.4f);
        game->players[team][8].z = GAME_PITCH_WIDTH * 0.5f;
    }
    game->ball_team = -1;
    game->ball_player = -1;
    game->ball.x = GAME_PITCH_LENGTH * 0.5f;
    game->ball.z = GAME_PITCH_WIDTH * 0.5f;
    game->ball.height = THROW_IN_HEIGHT;
    /* A touch off centre, or it is a dead heat. It always leaned towards the away side, who won seven
     * throw-ins in eight: now a coin decides the first half and the other side gets the second. */
    if (half == 1 || game->toss_side == 0) game->toss_side = ((game->rng >> 9) ^ (game->rng >> 14)) & 1u ? 1 : -1;
    roll_it_in(game, 0.35f * (half == 1 ? 1.0f : -1.0f) * (float)game->toss_side, 0.8f, 7, 7);
    game->restart_type = GAME_RESTART_THROW_IN;
    game->restart_pending = 0;
    game->throw_in_active = 1;
    game->shootout_active = 0;
    game->prev_ball_team = game->prev_ball_player = -1;
    game->referee.x = GAME_PITCH_LENGTH * 0.5f;
    game->referee.z = GAME_PITCH_WIDTH * 0.5f + 2.2f;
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
    if (patch.set_stamina) p->stamina = patch.stamina;
    if (patch.set_fouls) { p->fouls_committed = patch.fouls_committed; p->charges = 0; }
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
    if (period == 1)        /* three more men may come on in extra time, whatever was used before it */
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
    float spot_x = (turn == 0) ? (GAME_PITCH_LENGTH - GAME_65M_LINE) : GAME_65M_LINE;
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
    place_restart(game, turn, kicker, spot_x, hz, GAME_RESTART_65M);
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

static float shot_spread(float distance, float pressure);

/* Metres either side of the middle that a struck free can be pulled. */
static float free_pull(float distance)
{
    return 3.1f + clampf((distance - 25.0f) / 40.0f, 0.0f, 1.0f) * 2.2f;
}

/* A player's own point attempt can drift as far as a computer player's (asked for by the owner, 28 Dec 2026): more from
 * further out, and more with a man on him. Turns the aim, for a strike that is on its way to the posts. */
static void drift_own_shot(GameState *game, int team, const GamePlayer *player, int action, float *aim_x, float *aim_z)
{
    float mid = GAME_PITCH_WIDTH * 0.5f, dx = goal_x_of(team) - player->x, dz, at, wide;
    float d = game_distance_to_goal(team, player->x, player->z);
    if (!game->tactical_ai || game->shootout_active || d > SHOT_WITHIN || *aim_x * dx <= 0.01f) return;
    if (action == GAME_ACT_FREE_KICK ? game->restart_type == GAME_RESTART_PENALTY : action != GAME_ACT_KICK) return;
    at = player->z + *aim_z / *aim_x * dx;
    if (fabsf(at - mid) > SHOT_NEAR_POSTS) return;      /* a ball up the wing, not a shot */
    wide = action == GAME_ACT_FREE_KICK ? (frand01(game) * 2.0f - 1.0f) * free_pull(d) :
           (frand01(game) - 0.5f) * shot_spread(d, nearest_defender_distance(game, team, player->x, player->z));
    dz = at + gaa_lateral_offset(team, wide) - player->z;
    d = sqrtf(dx * dx + dz * dz);
    *aim_x = dx / d;
    *aim_z = dz / d;
}

/* Human strike / hand pass from (team, player_idx). */
static void release_ball_team(GameState *game, int team, int player_idx,
                              float speed, float lift, float curve,
                              GameEvent event, int action, int assist)
{
    GamePlayer *player = &game->players[team][player_idx];
    float aim_x = player->facing_x;
    float aim_z = player->facing_z;
    float length = sqrtf(aim_x * aim_x + aim_z * aim_z);
    int to_a_man = 0;
    if (length < 0.001f) { aim_x = team == 0 ? 1.0f : -1.0f; aim_z = 0.0f; }
    else { aim_x /= length; aim_z /= length; }

    speed *= role_strike_scale(game, team, player_idx);
    if (player->stamina < 0.40f)
        speed *= 0.82f + 0.18f * (player->stamina / 0.40f);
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
    if (action == GAME_ACT_HANDPASS && game->pass_assist_mode < 2) {
        int mate, best = -1;
        float best_score = -1000000.0f;
        for (mate = 0; mate < GAME_TEAM_SIZE; mate++) {
            if (game->players[team][mate].off) continue;
            GamePlayer *other = &game->players[team][mate];
            float dx = other->x - player->x, dz = other->z - player->z;
            float d = sqrtf(dx * dx + dz * dz), score;
            if (mate == player_idx || mate == 0 || d < 3.0f || d > 22.0f) continue;
            if ((dx * aim_x + dz * aim_z) / d < 0.3f) continue;
            score = (dx * aim_x + dz * aim_z) / d * 10.0f - d * 0.3f +
                    nearest_defender_distance(game, team, other->x, other->z);
            if (score > best_score) { best_score = score; best = mate; }
        }
        if (team == 0 && assist_valid(game, player, 2.0f, 26.0f)) best = game->assist_target;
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
            if (game->pass_assist_mode == 1) {
                float tx = dx / d, tz = dz / d;
                aim_x = aim_x * 0.5f + tx * 0.5f;
                aim_z = aim_z * 0.5f + tz * 0.5f;
                float al = sqrtf(aim_x * aim_x + aim_z * aim_z);
                if (al > 0.001f) { aim_x /= al; aim_z /= al; }
            } else {
                aim_x = dx / d; aim_z = dz / d;
            }
            speed = 9.0f + d * 0.55f;
            lift = lift_for(d, speed, 1.1f, 1.3f);
        }
    } else if (team == 0 && game->pass_assist_mode < 2 &&
               is_kick_action(action) && game->restart_type != GAME_RESTART_PENALTY &&
               assist_valid(game, player, 6.0f, 70.0f)) {
        /* v3.2 kick-pass assist: aim at the receiver's run (power stays the player's) */
        to_a_man = 1;
        GamePlayer *other = &game->players[0][game->assist_target];
        float t = 2.0f * fmaxf(lift, 1.0f) / GAME_BALL_GRAVITY;
        float lead = fminf(other->movement * PLAYER_SPEED * t * 0.5f, 5.0f);   /* into his path, capped */
        float dx = other->x + other->facing_x * lead - player->x;
        float dz = other->z + other->facing_z * lead - player->z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d > 0.5f) {
            if (game->pass_assist_mode == 1) {
                aim_x = aim_x * 0.5f + (dx / d) * 0.5f;
                aim_z = aim_z * 0.5f + (dz / d) * 0.5f;
                float al = sqrtf(aim_x * aim_x + aim_z * aim_z);
                if (al > 0.001f) { aim_x /= al; aim_z /= al; }
            } else {
                aim_x = dx / d; aim_z = dz / d;
            }
        }
    } else if (assist && game->pass_assist_mode < 2 &&
               is_kick_action(action) && action != GAME_ACT_KICKOUT &&
               lift >= 0.0f) {
        /* aim assist toward the posts when roughly facing them */
        float gx = goal_x_of(team), gz = GAME_PITCH_WIDTH * 0.5f;
        float dx = gx - player->x, dz = gz - player->z;
        float d = sqrtf(dx * dx + dz * dz);
        float max_d = (game->restart_type == GAME_RESTART_65M || game->shootout_active) ? 70.0f : 60.0f;
        if (d < max_d && (dx * aim_x + dz * aim_z) / d > 0.75f) {
            float w = game->pass_assist_mode == 1 ? 0.35f : 0.6f;
            float keep = game->pass_assist_mode == 1 ? 0.65f : 0.4f;
            aim_x = aim_x * keep + dx / d * w;
            aim_z = aim_z * keep + dz / d * w;
            if (game->restart_type != GAME_RESTART_PENALTY)
                lift = fmaxf(lift, lift_for(d, speed, 1.0f, 4.0f + d * 0.05f));
        }
    }
    if (assist && !to_a_man && lift > LOW_SHOT_LIFT) drift_own_shot(game, team, player, action, &aim_x, &aim_z);
    queue_release(game, team, player_idx, aim_x, aim_z, speed, lift,
                  curve, event, action);
}

static int restart_kick_action(const GameState *game)
{
    if (!game->restart_pending) return GAME_ACT_KICK;
    if (game->restart_type == GAME_RESTART_KICKOUT ||
        game->restart_type == GAME_RESTART_NONE) return GAME_ACT_KICKOUT;
    /* Rule 2.8 and 4.22: a sideline cut is struck off the ground. A free, a 65 and a penalty are lifted and struck (2.5). */
    return game->restart_type == GAME_RESTART_SIDELINE ? GAME_ACT_GROUND_KICK : GAME_ACT_FREE_KICK;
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
    run_through(game, team, player_index, game->tick_seconds);   /* this tick's stride */
    if (team == 1) game->cpu_possession_time = 0.0f;
    if (team >= 0 && team <= 1) game->team_possession_time[team] = 0.0f;
}

static void cpu_release_toward_team(GameState *game, int team, int player_index,
                                    float target_x, float target_z, float speed,
                                    float lift, GameEvent event)
{
    cpu_release_toward_team_player(game, team, player_index, target_x, target_z,
                                   speed, lift, event, -1);
}

/* Smart puck-out zone selector: evaluates short corner-back space, left/right
 * wing-back/half-forward pockets, and deep midfield break zones. */
#define PUCKOUT_MIX_SHORT 0.38f
#define PUCKOUT_MIX_WING 0.47f   /* short up to the first, wing up to this, long above it */
#define PUCKOUT_SHORT 10.0f      /* m past the 20 m line: a corner-back 30 m out, clear of the press */
static void smart_puckout_target(const GameState *game, int team,
                                 int *out_plan, float *out_x, float *out_z)
{
    float dir = team == 0 ? 1.0f : -1.0f;
    float ox = team == 0 ? GAME_KICKOUT_LINE : GAME_PITCH_LENGTH - GAME_KICKOUT_LINE;
    float short_x = ox + dir * PUCKOUT_SHORT;
    float short_z_l = 14.0f, short_z_r = GAME_PITCH_WIDTH - 14.0f;
    float wing_x = ox + dir * 38.0f;
    float wing_z_l = 13.5f, wing_z_r = GAME_PITCH_WIDTH - 13.5f;
    float long_x = ox + dir * 57.0f;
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
    float long_z = GAME_PITCH_WIDTH * 0.5f + gaa_open_wing_bias(sp_wing_l, sp_wing_r, 12.0f);     /* towards the side with room, not down the middle on to a crowd */

    /* Open space alone always picked the short one. A keeper mixes it, settled once per puck-out so that
     * receivers know where to go. The shares are the GAA's for the 2026 season: 36% short, 8% medium, 55% long
     * (REAL_MATCH_STATS.md). Half used to go short and a tenth long. */
    if (game->press_height == 0 || (game->press_height != 2 && best_short_sp > 6.0f && game->puckout_mix < PUCKOUT_MIX_SHORT)) {
        *out_plan = 1;
        *out_x = short_x;
        *out_z = best_short_z;
    } else if (game->press_height != 2 && best_wing_sp > 6.5f && game->puckout_mix < PUCKOUT_MIX_WING) {
        *out_plan = 3;
        *out_x = wing_x;
        *out_z = best_wing_z;
    } else if (game->puckout_mix < PUCKOUT_MIX_WING && best_wing_sp > 9.0f && game->tactical_shape[1 - team] == GAME_TACTIC_PRESS) {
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

/* CPU restart: puck-outs, frees/65m frees (shoot if in range),
 * sideline kicks, penalties. */
/* Where the two men a tactical puck-out is meant for show for it. */
static void puckout_place(int team, float tx, float tz, int which, float *x, float *z)
{
    float dir = team == 0 ? 1.0f : -1.0f;
    *x = tx + dir * (which ? 5.0f : -2.0f);
    *z = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (which ? 6.0f : -6.0f);
}

/* The keeper's choice, settled once: men cannot run to a spot that changes under them. He calls the two
 * nearest of the line it is meant for, backs for a short one, midfield and half-forwards for a long one. */
static void settled_puckout_target(GameState *game, int team, int *plan, float *x, float *z)
{
    if (!game->puckout_plan) {
        int which, player, first, last;
        smart_puckout_target(game, team, &game->puckout_plan, &game->puckout_x, &game->puckout_z);
        first = game->puckout_plan == 1 ? 1 : game->puckout_plan == 3 ? 4 : 7;
        last = game->puckout_plan == 1 ? 8 : 11;
        game->puckout_men[0] = game->puckout_men[1] = -1;
        for (which = 0; which < 2; which++) {
            float px, pz, best = 1.0e9f;
            puckout_place(team, game->puckout_x, game->puckout_z, which, &px, &pz);
            for (player = first; player <= last; player++) {
                const GamePlayer *m = &game->players[team][player];
                float d = distance_squared(m->x, m->z, px, pz);
                if (m->off || (which && player == game->puckout_men[0]) || d >= best) continue;
                best = d;
                game->puckout_men[which] = player;
            }
        }
    }
    *plan = game->puckout_plan;
    *x = game->puckout_x;
    *z = game->puckout_z;
}

static int puckout_runner(const GameState *game, int team, float tx, float tz, int which, float *x, float *z)
{
    puckout_place(team, tx, tz, which, x, z);
    return game->puckout_men[which] >= 0 ? game->puckout_men[which] : 7 + which;
}

/* The keeper looks up and waits for a man to get there, up to PUCKOUT_WAIT. He used to strike at once at an
 * empty spot: most went to the other side, or ran out over the line. */
#define PUCKOUT_DROP 1.0f        /* m: a short or wing one drops to his chest */
#define PUCKOUT_HANG 2.0f        /* m: a long one hangs for the men contesting it */
#define PUCKOUT_WAIT 3.5f
static int puckout_ready(GameState *game)
{
    int team = game->ball_team, plan, i, there = 0;
    float tx, tz;
    if (game->restart_type != GAME_RESTART_KICKOUT || !game->tactical_ai || game->restart_time > PUCKOUT_WAIT) return 1;
    settled_puckout_target(game, team, &plan, &tx, &tz);
    for (i = 0; i < 2; i++) {
        float x, z;
        const GamePlayer *m = &game->players[team][puckout_runner(game, team, tx, tz, i, &x, &z)];
        if (m->off || distance_squared(m->x, m->z, x, z) >= 4.0f * 4.0f) continue;
        if (plan != 1 || nearest_defender_distance(game, team, m->x, m->z) > 5.0f) return 1;
        there = 1;
    }
    if (there && game->restart_time > 0.8f) {      /* the short men are marked: go long */
        game->puckout_mix = 0.9f;
        game->puckout_plan = 0;
    }
    return 0;
}

#define CPU_FREE_RANGE 66.0f      /* m from goal */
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
                              "puckout" : "restart_disposal",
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
            settled_puckout_target(game, team, &plan, &tx, &tz);
            game->kickout_plan = plan;
            {   /* to the freer of the two who are showing for it, dropping into his hands */
                int i, to = -1;
                float best_room = -1000000.0f, x, z, time;
                for (i = 0; i < 2; i++) {
                    int idx = puckout_runner(game, team, tx, tz, i, &x, &z);
                    const GamePlayer *m = &game->players[team][idx];
                    float room;
                    if (m->off || idx == kicker) continue;
                    room = fminf(nearest_defender_distance(game, team, m->x, m->z), 12.0f) -
                           3.0f * fmaxf(sqrtf(distance_squared(m->x, m->z, x, z)) - 1.0f, 0.0f);     /* and set for it */
                    if (room > best_room) { best_room = room; to = idx; }
                }
                if (to >= 0) {
                    const GamePlayer *m = &game->players[team][to];
                    d = sqrtf(distance_squared(k->x, k->z, m->x, m->z));
                    speed = 16.0f + d * 0.20f;
                    time = game_action_contact(GAME_ACT_KICKOUT) + d / speed;
                    tx = clampf(m->x + m->vel_x * fminf(time, 0.8f), 3.0f, GAME_PITCH_LENGTH - 3.0f);
                    tz = clampf(m->z + m->vel_z * fminf(time, 0.8f), 3.0f, GAME_PITCH_WIDTH - 3.0f);
                    d = sqrtf(distance_squared(k->x, k->z, tx, tz));
                    speed = 16.0f + d * 0.20f;
                    cpu_release_toward_team_player(game, team, kicker, tx, tz, speed,
                                                   lift_for(d, speed, 1.0f, plan == 2 ? PUCKOUT_HANG : PUCKOUT_DROP), GAME_EVENT_KICKED, to);
                    return;
                }
            }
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
        game->restart_type == GAME_RESTART_65M) {
        float d = game_distance_to_goal(team, k->x, k->z);
        float off = fabsf(k->z - GAME_PITCH_WIDTH * 0.5f);
        float range = game->shootout_active ? 72.0f : 48.0f;
        if (game->tactical_ai && !game->shootout_active && d < CPU_FREE_RANGE && off < 34.0f) {
            /* Points come from as far out as the 65. How far he pulls it grows with the distance: about nineteen in twenty
             * go over from close in and two in three from 55 m, as in real matches (REAL_MATCH_STATS.md). */
            float speed = 27.0f + 5.0f * clampf((d - 45.0f) / 20.0f, 0.0f, 1.0f);
            float z = GAME_PITCH_WIDTH * 0.5f + gaa_lateral_offset(team, (frand01(game) * 2.0f - 1.0f) * free_pull(d) * cpu_tune(game, team)->error);
            cpu_release_toward_team(game, team, kicker, gx, z, speed, lift_for(d, speed, 1.0f, d < 30.0f ? 6.0f : 5.2f), GAME_EVENT_KICKED);
            return;
        }
        if (d < range && off < 24.0f) {
            float speed = game->shootout_active ? 31.0f : 27.0f;
            cpu_release_toward_team(game, team, kicker, gx, GAME_PITCH_WIDTH * 0.5f, speed,
                                    lift_for(d, speed, 1.0f, game->shootout_active ? 5.2f : 4.5f),
                                    GAME_EVENT_KICKED);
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
            game_distance_to_goal(1 - team, m->x, m->z) < GAME_KICKOUT_LINE + 4.0f)
            continue;                      /* leave room for the puck-out to clear 20m */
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

static void update_formation(GameState *game, float delta_time, const int *chasers);

/* v3.2 (frontend flag ai_support): cheap support runs for the home carrier and
 * goal-side marking by the backs of the defending team.  Positioning only -
 * no rule is touched; players moved here skip the formation drift. */
static int ai_handled[2][GAME_TEAM_SIZE];

static int formation_player_available(const GameState *game, int team, int player,
                                      const int *chasers)
{
    const GamePlayer *m = &game->players[team][player];
    if (m->off || ai_handled[team][player]) return 0;
    if (team == 0 && game->human_team[0] && player == game->selected_player) return 0;
    if (team == 1 && game->human_team[1] && player == game->team_selected[1]) return 0;
    if (player == chasers[team]) return 0;
    if (game->ball_team == team && game->ball_player == player) return 0;
    if (game->pickup_team == team && game->pickup_player == player) return 0;
    if (!game->tactical_ai && team == 1 && game->ball_team == 1 &&
        (player == 7 || player == 8 || player == 12)) return 0;
    return !player_busy(m);
}

static int ai_free(const GameState *game, int team, int player, const int *chasers)
{
    const GamePlayer *m = &game->players[team][player];
    if (m->off || player == 0 || ai_handled[team][player]) return 0;
    /* #918/#941: learned and rule support runs never take a human stick.
     * Selected shirt, and the carrier while that team is human. Read every
     * tick so a switch, turnover or restart hands the shirt over cleanly. */
    if (team == 0 && game->human_team[0] && player == game->selected_player) return 0;
    if (team == 1 && game->human_team[1] && player == game->team_selected[1]) return 0;
    if (player == chasers[team]) return 0;
    if (game->ball_team == team && game->ball_player == player) return 0;
    if (game->pickup_team == team && game->pickup_player == player) return 0;
    if (player_busy(m)) return 0;
    return 1;
}

/* Slow down into the spot he is running to, so he stops on it instead of running past (#1045). */
float game_arrive_speed(const GameState *game, float speed, float distance)
{
    if (!game->tactical_ai) return speed;
    return fminf(speed, 0.6f + sqrtf(2.0f * RUN_ARRIVE_BRAKE * fmaxf(distance - 0.6f, 0.0f)));
}

/* How fast a man off the ball needs to run. Real hurlers cover 98 to 125 m a minute, only about one metre in six of
 * it above 17 km/h (REAL_MATCH_STATS.md): the men by the ball, or where it is coming down, go flat out and the rest
 * of the field jogs. A third of a midfielder's running used to be for loose balls that two others were nearer to. */
static float off_ball_pace(const GameState *game, const GamePlayer *m)
{
    float easy = game->ball_team == (m >= game->players[1]) ? EASY_PACE : EASY_PACE_WITHOUT;
    float land_x = game->ball.x, land_z = game->ball.z, away, loose = game->ball_team < 0 ? LOOSE_BALL_WIDER : 0.0f, most = RUN_MOST;
    /* Both sides run for a puck-out, from the swing until it is won. */
    if (game->kickout_in_progress || (game->ball_team >= 0 && game->players[game->ball_team][game->ball_player].action == GAME_ACT_KICKOUT))
        return RUN_MOST;
    if (game->ball_team < 0 && game->ball.height > 2.0f) ball_landing_position(game, &land_x, &land_z);
    if (game->ball_team < 0) {
        const GamePlayer *side = game->players[m >= game->players[1]];
        float near[LOOSE_BALL_GO], mine = am_hypotf(m->last_x - land_x, m->last_z - land_z);
        int i, k;
        for (k = 0; k < LOOSE_BALL_GO; k++) near[k] = 1000.0f;
        for (i = 1; i < GAME_TEAM_SIZE; i++) {          /* how far off the nearest few of his own side are,
                                                         * as the tick began: some have moved by now and some have not */
            float d = am_hypotf(side[i].last_x - land_x, side[i].last_z - land_z);
            if (side[i].off) continue;
            for (k = 0; k < LOOSE_BALL_GO; k++) if (d < near[k]) { float was = near[k]; near[k] = d; d = was; }
        }
        /* eased in, so two men as good as level are treated as good as alike */
        most = RUN_MOST - (RUN_MOST - LOOSE_BALL_REST) * clampf((mine - near[LOOSE_BALL_GO - 1]) / LOOSE_BALL_EASE, 0.0f, 1.0f);
    }
    away = fminf(am_hypotf(m->x - game->ball.x, m->z - game->ball.z), am_hypotf(m->x - land_x, m->z - land_z));
    return fminf(most, RUN_MOST - (RUN_MOST - easy) * clampf((away - loose - ALL_OUT_WITHIN) / (EASY_BEYOND - ALL_OUT_WITHIN), 0.0f, 1.0f));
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
            float want_x, want_z, want, pace, dvx, dvz, dv, most, vx, vz, v;
            if (m->off || player_busy(m) || human_controls(game, team, player)) continue;
            if (game->ball_team == team && game->ball_player == player) continue;
            if (game->pickup_team == team && game->pickup_player == player) continue;
            if (restart_walking(game) && game->restart_walk_team == team && game->restart_walk_player == player) continue;
            if (game->restart_pending && game->restart_type == GAME_RESTART_PENALTY && player == 0) continue;     /* on his line */
            want_x = (m->x - m->last_x) / delta_time;
            want_z = (m->z - m->last_z) / delta_time;
            want = sqrtf(want_x * want_x + want_z * want_z);
            if (want > 2.5f * AI_SPEED) continue;       /* placed there, not running */
            pace = !game->restart_pending ? off_ball_pace(game, m) :
                   game->restart_type == GAME_RESTART_KICKOUT ? RUN_MOST : DEAD_BALL_PACE;
            if (want > pace) { want_x *= pace / want; want_z *= pace / want; want = pace; capped = 1; }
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
            /* the margin: at the very pace he wants, rounding must not choose which of the two he turns by */
            most = (want > v + 0.05f ? RUN_ACCEL : RUN_BRAKE) / cpu_tune(game, team)->reaction * delta_time;   /* sharper sides are quicker off the mark */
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

/* A man standing or jogging where the ball is coming down has turned to watch it in, so he is not caught blind. */
static void watch_the_ball_in(GameState *game)
{
    float land_x, land_z;
    int team, player;
    if (!game->tactical_ai || game->ball_team >= 0 || game->restart_pending) return;
    ball_landing_position(game, &land_x, &land_z);
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            GamePlayer *m = &game->players[team][player];
            float dx = game->ball.x - m->x, dz = game->ball.z - m->z, d = am_hypotf(dx, dz);
            if (m->off || player_busy(m) || human_controls(game, team, player) || d < 1.0f) continue;
            if (am_hypotf(land_x - m->x, land_z - m->z) > WATCH_WITHIN || am_hypotf(m->vel_x, m->vel_z) > WATCH_PACE) continue;
            m->facing_x = dx / d;
            m->facing_z = dz / d;
        }
}

static void ai_move_to(GameState *game, GamePlayer *m, int team, int player, float tx, float tz, float delta_time)
{
    float dx, dz, d, step;
    if (player >= 1 && player <= 3) tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
    if (player >= 12) tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
    tx = clampf(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    tz = clampf(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
    tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                            tx, tz, -1, -1);
    dx = tx - m->x; dz = tz - m->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.8f) { m->movement *= 0.5f; return; }
    step = fminf(game_arrive_speed(game, d > 5.0f ? AI_SPEED : AI_JOG_SPEED, d) * delta_time, d);
    m->facing_x = dx / d; m->facing_z = dz / d;
    m->x += m->facing_x * step;
    m->z += m->facing_z * step;
    m->movement = clampf(step / (AI_SPEED * delta_time), 0.0f, 1.0f);
}

static void hurling_observe_decision(GameState *game, GamePlayer *player,
                                     const char *intent, const char *reason,
                                     unsigned int owner)
{
    tactical_observe_decision(&player->tactical_observation, game->tactical_tick,
                              intent, reason, owner);
}

/* During a kick-out, teammates show short / long / wing and the other side holds a press line.
 * This planner runs before formation and marks its players handled, so each
 * player has one movement author rather than a formation hold plus a puck-out role. */
static void shape_kickout_for(GameState *game, float delta_time, const int *chasers)
{
    int kicking, i, plan;
    float tx, tz, depth, dir, line;
    if (!game->restart_pending || game->restart_type != GAME_RESTART_KICKOUT || game->ball_team < 0)
        return;
    kicking = game->ball_team;
    dir = kicking == 0 ? 1.0f : -1.0f;
    if (game->tactical_ai) {
        settled_puckout_target(game, kicking, &plan, &tx, &tz);
    } else {
        plan = game->kickout_plan > 0 ? game->kickout_plan : 2;
        kickout_spot(kicking, plan, &tx, &tz);
    }
    for (i = 0; i < 2; i++) {
        int idx;
        float ox, oz;
        if (game->tactical_ai) {
            idx = puckout_runner(game, kicking, tx, tz, i, &ox, &oz);
        } else {
            idx = (plan == 2) ? (i ? 8 : 7) : (i ? 5 : 4);
            ox = tx + dir * (i ? 5.0f : -3.0f);
            oz = tz + (tz >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f) * (i ? 8.0f : -8.0f);
        }
        if (idx == game->ball_player || game->players[kicking][idx].off) continue;
        if (kicking == 0 && game->human_team[0] && idx == game->selected_player) continue;
        if (kicking == 1 && game->human_team[1] && idx == game->team_selected[1]) continue;
        /* Match the movement initialization formation would have performed;
         * players formation would have skipped keep their previous movement. */
        if (formation_player_available(game, kicking, idx, chasers))
            game->players[kicking][idx].movement = 0.0f;
        ai_move_to(game, &game->players[kicking][idx], kicking, idx, ox, oz, delta_time);
        hurling_observe_decision(game, &game->players[kicking][idx], "puckout_receiver",
                                 "show for puck-out plan", TACTICAL_OWNER_RESTART);
        ai_handled[kicking][idx] = 1;
    }
    dir = kicking == 0 ? 1.0f : -1.0f;
    depth = game->press_height == 2 ? 43.0f : game->press_height == 0 ? 70.0f : 54.0f;
    if (game->tactical_ai && game->tactical_shape[1 - kicking] == GAME_TACTIC_PRESS)
        depth = fminf(depth, 50.0f);
    line = (kicking == 0 ? 0.0f : GAME_PITCH_LENGTH) + dir * depth;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        GamePlayer *m = &game->players[1 - kicking][i];
        if (m->off) continue;
        if ((1 - kicking) == 0 && game->human_team[0] && i == game->selected_player) continue;
        if ((1 - kicking) == 1 && game->human_team[1] && i == game->team_selected[1]) continue;
        if (formation_player_available(game, 1 - kicking, i, chasers))
            m->movement = 0.0f;
        /* forwards hold the press line, midfield sits off it and the backs mind the house; all fourteen
         * used to stand on the one line, with nobody goal-side of a ball that cleared it */
        float hold = line, fx, fz;
        gaa_team_formation(1 - kicking, i, &fx, &fz);
        if (game->tactical_ai && i <= 8) hold = i <= 6 ? fx : line + dir * 11.0f;
        if (fabsf(m->x - hold) > 3.5f) {
            ai_move_to(game, m, 1 - kicking, i, hold, fz, delta_time);
        } else {
            tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                                    m->x, m->z, -1, -1);
            m->movement *= 0.4f;
        }
        hurling_observe_decision(game, m, "puckout_press", "hold puck-out press line",
                                 TACTICAL_OWNER_RESTART);
        ai_handled[1 - kicking][i] = 1;
    }
}

/* Both sides take up their places while the keeper is still on his way out with the ball (#1052). */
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

static float pass_lane(const GameState *game, int team, float ax, float az, float bx, float bz);

/* Where a supporting player should show for the ball.  Each role has a few places it may run to; he takes the one with a clear
 * line back to the ball and room round it that is not far out of his way.  They used to run to one fixed spot, marked or not,
 * and the carrier had nobody to give it to more than half the time. */
enum { SUPPORT_SHORT, SUPPORT_BEHIND, SUPPORT_AHEAD, SUPPORT_ROLES };
#define SUPPORT_SPOTS 6
#define SUPPORT_RUNNERS 4
static void support_spot(const GameState *game, int team, const GamePlayer *carrier, const GamePlayer *runner, int role, float dir,
                         const float taken[][2], int taken_count, float *out_x, float *out_z)
{
    /* metres ahead of the carrier, metres to the side the runner is on: no left or right, home or away preference */
    static const float SPOTS[SUPPORT_ROLES][SUPPORT_SPOTS][2] = {
        { { 3, 7 }, { 3, -7 }, { 6, 9 }, { 6, -9 }, { 0, 9 }, { 0, -9 } },
        { { -6, 5 }, { -6, -5 }, { -8, 0 }, { -5, 9 }, { -5, -9 }, { -11, 0 } },
        { { 14, 10 }, { 14, -10 }, { 19, 4 }, { 19, -4 }, { 12, 17 }, { 12, -17 } } };
    float cx = carrier->x + carrier->vel_x * 0.5f, cz = carrier->z + carrier->vel_z * 0.5f, best = -1000000.0f;
    float hand = runner->z > carrier->z ? 1.0f : runner->z < carrier->z ? -1.0f : carrier->z < GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
    int k;
    *out_x = cx + dir * SPOTS[role][0][0]; *out_z = cz + hand * SPOTS[role][0][1];
    for (k = 0; k < SUPPORT_SPOTS; k++) {
        float x = cx + dir * SPOTS[role][k][0], z = cz + hand * SPOTS[role][k][1], room, lane, way, score;
        int other;
        if (x < 3.0f || x > GAME_PITCH_LENGTH - 3.0f || z < 3.0f || z > GAME_PITCH_WIDTH - 3.0f) continue;
        room = nearest_defender_distance(game, team, x, z);
        lane = pass_lane(game, team, cx, cz, x, z);
        way = sqrtf(distance_squared(runner->x, runner->z, x, z));
        score = 2.0f * fminf(lane, 3.0f) + fminf(room, 7.0f) - 0.35f * way;
        if (lane > 2.3f && room > 3.4f) score += 4.0f;          /* open: a pass there is on */
        for (other = 0; other < taken_count; other++)          /* a team-mate is already going there */
            if (distance_squared(x, z, taken[other][0], taken[other][1]) < 7.0f * 7.0f) score -= 8.0f;
        if (score > best) { best = score; *out_x = x; *out_z = z; }
    }
}

/* One man goes to the carrier; the nearest free half-back, midfielder or half-forward fills the gap in front of him, so
 * beating the first man is not a clear run at goal. */
static void cover_the_carrier(GameState *game, float delta_time, const int *chasers)
{
    int def = 1 - game->ball_team, player, best = -1;
    const GamePlayer *c = &game->players[game->ball_team][game->ball_player];
    float gx = goal_x_of(game->ball_team) - c->x, gz = GAME_PITCH_WIDTH * 0.5f - c->z, goal = sqrtf(gx * gx + gz * gz);
    float from = game->tactical_shape[def] == GAME_TACTIC_PRESS ? COVER_FROM_PRESSING :
                 game->tactical_shape[def] == GAME_TACTIC_SWEEPER ? COVER_FROM_SWEEPING : COVER_FROM;
    float x, z, nearest = from * from;
    if (goal < COVER_UNTIL) return;
    x = c->x + c->vel_x * 0.6f + gx / goal * COVER_AHEAD;
    z = c->z + c->vel_z * 0.6f + gz / goal * COVER_AHEAD;
    for (player = 4; player <= 11; player++) {
        float d;
        if (!ai_free(game, def, player, chasers)) continue;
        d = distance_squared(game->players[def][player].x, game->players[def][player].z, x, z);
        if (d < nearest) { nearest = d; best = player; }
    }
    if (best < 0) return;
    ai_handled[def][best] = 1;
    ai_move_to(game, &game->players[def][best], def, best, x, z, delta_time);
    hurling_observe_decision(game, &game->players[def][best], "cover_carrier", "fill the gap goal-side of the carrier",
                             TACTICAL_OWNER_MARKING);
}

static void update_support_and_marking(GameState *game, float delta_time, const int *chasers)
{
    int team, player, k;
    /* Support runs: home team always; both teams when tactical_ai is enabled */
    if (game->ball_team >= 0 && game->ball_player >= 0 &&
        (game->ball_team == 0 || game->tactical_ai)) {
        int att = game->ball_team;
        const GamePlayer *c = &game->players[att][game->ball_player];
        float side = c->z < GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
        float dir = goal_x_of(att) > GAME_PITCH_LENGTH * 0.5f ? 1.0f : -1.0f;
        float taken_spot[SUPPORT_RUNNERS][2] = { { 0 } };
        for (k = 0; k < (game->tactical_ai ? SUPPORT_RUNNERS : 2); k++) {
            int best = -1; float bd = 34.0f * 34.0f;
            if (hurling_ai_active()) {
                /* #831: scorer-ranked support selection (learned/hybrid only;
                 * rule mode keeps the legacy nearest-distance heuristics). */
                float bestSuit = -1.0f;
                for (player = 1; player < GAME_TEAM_SIZE; player++) {
                    AiIntent intents[AI_INTENT_COUNT];
                    float suit;
                    if (!ai_free(game, att, player, chasers)) continue;
                    if (hurling_ai_score(game, att, player, intents) <= 0) continue;
                    suit = intents[AI_INTENT_SHORT].utility;
                    if (intents[AI_INTENT_OUTLET].utility > suit) suit = intents[AI_INTENT_OUTLET].utility;
                    if (intents[AI_INTENT_LEAD].utility > suit) suit = intents[AI_INTENT_LEAD].utility;
                    if (suit > bestSuit) { bestSuit = suit; best = player; }
                }
            } else {
                for (player = 1; player < GAME_TEAM_SIZE; player++) {
                    float d;
                    if (!ai_free(game, att, player, chasers)) continue;
                    if (game->tactical_ai) {      /* ai_move_to keeps full-backs and full-forwards in their own half: no run they cannot finish */
                        float up = att == 0 ? c->x : GAME_PITCH_LENGTH - c->x;
                        if ((player <= 3 && up > 62.0f) || (player >= 12 && up < (k == 1 || k == 3 ? 58.0f : 70.0f))) continue;
                    }
                    d = distance_squared(game->players[att][player].x, game->players[att][player].z, c->x, c->z);
                    if (d < bd) { bd = d; best = player; }
                }
            }
            if (best < 0) break;
            ai_handled[att][best] = 1;
            if (hurling_ai_active()) {
                /* run type from the scorer's best support intent */
                AiIntent intents[AI_INTENT_COUNT];
                int close = 1;
                if (hurling_ai_score(game, att, best, intents) > 0) {
                    float u = intents[AI_INTENT_SHORT].utility;
                    if (intents[AI_INTENT_OUTLET].utility > u || intents[AI_INTENT_LEAD].utility > u) close = 0;
                }
                if (close) {
                    ai_move_to(game, &game->players[att][best], att, best, c->x + dir * 3.0f, c->z - side * 7.0f, delta_time);
                    hurling_observe_decision(game, &game->players[att][best], "support_close",
                                             "scorer-ranked close support", TACTICAL_OWNER_SUPPORT);
                } else {
                    ai_move_to(game, &game->players[att][best], att, best, c->x + dir * 15.0f, c->z + side * 12.0f, delta_time);
                    hurling_observe_decision(game, &game->players[att][best], "support_deep",
                                             "scorer-ranked deep support", TACTICAL_OWNER_SUPPORT);
                }
            } else if (game->tactical_ai) {
                static const int ROLE[SUPPORT_RUNNERS] = { SUPPORT_SHORT, SUPPORT_AHEAD, SUPPORT_BEHIND, SUPPORT_AHEAD };
                GamePlayer *runner = &game->players[att][best];
                float tx, tz;
                support_spot(game, att, c, runner, ROLE[k], dir, (const float (*)[2])taken_spot, k, &tx, &tz);
                taken_spot[k][0] = tx; taken_spot[k][1] = tz;
                ai_move_to(game, runner, att, best, tx, tz, delta_time);
                hurling_observe_decision(game, runner, ROLE[k] == SUPPORT_AHEAD ? "support_deep" : "support_close",
                                         ROLE[k] == SUPPORT_AHEAD ? "run ahead into space" : ROLE[k] == SUPPORT_BEHIND ?
                                         "show behind the ball" : "show short in space", TACTICAL_OWNER_SUPPORT);
            } else if (k == 0) {
                ai_move_to(game, &game->players[att][best], att, best, c->x + dir * 3.0f, c->z - side * 7.0f, delta_time);
                hurling_observe_decision(game, &game->players[att][best], "support_close",
                                         "close support lane", TACTICAL_OWNER_SUPPORT);
            } else {
                ai_move_to(game, &game->players[att][best], att, best, c->x + dir * 15.0f, c->z + side * 12.0f, delta_time);
                hurling_observe_decision(game, &game->players[att][best], "support_deep",
                                         "deep support lane", TACTICAL_OWNER_SUPPORT);
            }
        }
    }
    if (game->tactical_ai && game->ball_team >= 0 && game->ball_player >= 0) cover_the_carrier(game, delta_time, chasers);
    /* marking: backs (1-6) of the defending team pick up the nearest attacker goal-side */
    for (team = 0; team < 2; team++) {
        int att = 1 - team;
        float goal = goal_x_of(att);          /* the goal this team defends */
        int taken[GAME_TEAM_SIZE] = { 0 };
        int max_marker = 6;
        if (game->ball_team != att) continue;
        for (player = 1; player <= max_marker; player++) {
            int best = -1; float bd = 26.0f * 26.0f;
            if (game->tactical_ai && game->tactical_shape[team] == GAME_TACTIC_SWEEPER && player == 5)
                continue; /* #6 holds the sweeper pocket in front of the full-back line */
            if (!ai_free(game, team, player, chasers)) continue;
            for (k = 1; k < GAME_TEAM_SIZE; k++) {
                const GamePlayer *a = &game->players[att][k];
                float d;
                if (a->off || taken[k] || k == game->ball_player) continue;
                if (fabsf(a->x - goal) > MARK_WITHIN) continue;
                d = distance_squared(a->x, a->z, game->players[team][player].x, game->players[team][player].z);
                if (d < bd) { bd = d; best = k; }
            }
            if (best < 0) continue;
            taken[best] = 1;
            ai_handled[team][player] = 1;
            {
                const GamePlayer *a = &game->players[att][best];
                float mx, mz;
                /* A man running at goal gets away from a marker who aims for where he is now: drop off
                 * early. A run upfield is not followed early, or the marker is drawn out of position. */
                float in_x = goal > a->x ? fmaxf(a->vel_x, 0.0f) : fminf(a->vel_x, 0.0f);
                gaa_goalside_point(clampf(a->x + (game->tactical_ai ? in_x * MARK_LEAD : 0.0f), 1.0f, GAME_PITCH_LENGTH - 1.0f),
                                   a->z, goal, GAME_PITCH_WIDTH * 0.5f, MARK_ROOM, &mx, &mz);
                if (game->tactical_ai) {        /* and most of the way round to the ball's side of him, to cut the pass out */
                    const GamePlayer *c = &game->players[att][game->ball_player];
                    float bx = c->x - a->x, bz = c->z - a->z, far = sqrtf(bx * bx + bz * bz) + 0.01f;
                    mx += (a->x + bx / far * MARK_ROOM - mx) * MARK_BALL_SIDE;
                    mz += (a->z + bz / far * MARK_ROOM - mz) * MARK_BALL_SIDE;
                }
                ai_move_to(game, &game->players[team][player], team, player, mx, mz, delta_time);
                tactical_observe_target(&game->players[team][player].tactical_observation,
                                        game->tactical_tick, mx, mz, att, best);
                hurling_observe_decision(game, &game->players[team][player], "mark_goalside",
                                         "mark attacker goal-side", TACTICAL_OWNER_MARKING);
            }
        }
    }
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
        const GameInput *tin = team == 0 ? home_in : away_in;
        int sel = team == 0 ? game->selected_player : game->team_selected[1];
        float county_drain = game->use_role_profiles ?
            game_county_profile(team == 0 ? game->home_team : game->away_team).stamina_drain_scale : 1.0f;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            GamePlayer *p = &game->players[team][player];
            int sprint;
            if (tin && player == sel)
                sprint = tin->sprint && !tin->jockey && p->movement > 0.45f;
            else
                sprint = p->movement > 0.92f;
            p->stamina = gaa_stamina_step(profile, p->stamina, p->off, sprint,
                                          p->movement, county_drain * cpu_tune(game, team)->stamina_drain,
                                          delta_time);
        }
    }
}

/* #595 Legal hurley hook (behind/beside) or block-down (in front) during a
 * striker's wind-up, or live shot block-down against a low incoming sliotar. */
/* A hook, block or tackle used to be settled on the tick the defender began his swing, so the ball jumped away
 * a third of a second before his hurley got there. In a real match it is settled when the hurley arrives. */
#define DUEL_REACH 2.1f         /* m between the two men for hurley to meet hurley */
#define LIFT_CONTEST 2.5f       /* per second while he is bent over it */
#define DUEL_TACKLE_SWING 0.30f /* s from the start of a tackle to the flick */
static void start_duel(GameState *game, int kind, int team, int player, float in)
{
    GamePlayer *def = &game->players[team][player];
    float swing = kind == GAME_DUEL_STRIP || kind == GAME_DUEL_RIDE || kind == GAME_DUEL_SHOULDER ? DUEL_TACKLE_SWING : fmaxf(game_action_contact(def->action), 0.2f);
    if (in > swing) in = swing;
    def->action_time = swing - in;      /* a quick one starts part-way through the swing */
    def->shouldering = kind == GAME_DUEL_SHOULDER;
    game->duel_kind = kind;
    game->duel_team = team;
    game->duel_player = player;
    game->duel_time = in;
}

/* Alongside the carrier and going his way: near enough to put a shoulder into him. From in front it is a swing at the
 * ball, from behind it is a free. */
#define CPU_RASH_TACKLE 0.13f    /* swings from behind or across him rather than wait to get in front: a free */
#define CPU_CLUMSY_TACKLE 0.16f  /* gets the man and not the ball from a fair position: a free */
#define SHOULDER_ROOM 0.60f     /* m between two men with their shoulders together */
static int alongside(const GameState *game, const GamePlayer *def, const GamePlayer *carrier)
{
    float dx = def->x - carrier->x, dz = def->z - carrier->z, d = sqrtf(dx * dx + dz * dz), ahead;
    int t = carrier >= game->players[1];
    if (d < 0.05f || d > 2.1f || player_speed_now(carrier) < 2.0f) return 0;
    if (carrier == &game->players[t][0] && game_in_small_rectangle(t, carrier->x, carrier->z)) return 0;      /* rules 1.9, 5.13: not the goalkeeper, there */
    ahead = (dx * carrier->facing_x + dz * carrier->facing_z) / d;
    return ahead > -0.26f && ahead < 0.60f;
}

static void bump(GamePlayer *p, float x, float z, float strength, float seconds)
{
    float d = fmaxf(sqrtf(x * x + z * z), 0.01f);
    p->bump_x = x / d * strength;
    p->bump_z = z / d * strength;
    p->stumble_time = seconds;
}

static void knock_ball_loose(GameState *game, float vx, float vz, float vy, float delay, int def_team)
{
    game->ball_team = -1;
    game->ball_player = -1;
    game->ball_on_hurley = 0;
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->ball.in_flight = 1;
    game->ball.height = clampf(game->ball.height, 0.85f, 1.3f);
    game->ball.velocity_x = vx;
    game->ball.velocity_z = vz;
    game->ball.velocity_y = vy;
    game->ball.curve = 0.0f;
    game->pickup_delay = delay;
    game->last_touch_team = def_team;
    game->event_team = def_team;
}

static void first_time_strike(GameState *game, int team, int player_idx, int is_air, float aim_x, float aim_z,
                              float speed, float lift, float curve);

static void settle_duel(GameState *game)
{
    int kind = game->duel_kind, team = game->duel_team, index = game->duel_player;
    GamePlayer *def = &game->players[team][index], *carrier;
    float side, dx, dz;
    game->duel_kind = GAME_DUEL_NONE;
    if (def->off || def->action == GAME_ACT_NONE) return;
    if (kind == GAME_DUEL_AIR || kind == GAME_DUEL_GROUND) {
        int is_air = kind == GAME_DUEL_AIR;
        if (game->ball_team >= 0 || game->ball.height > (is_air ? 3.2f : 0.6f) ||
            distance_squared(def->x, def->z, game->ball.x, game->ball.z) > 2.35f * 2.35f) return;      /* missed it */
        first_time_strike(game, team, index, is_air, def->release_dx, def->release_dz, def->release_speed, def->release_lift, def->release_curve);
        return;
    }
    side = gaa_lateral_offset(team, frand01(game) < 0.5f ? -1.0f : 1.0f);
    if (kind == GAME_DUEL_BLOCK_BALL) {
        float vx = game->ball.velocity_x, vz = game->ball.velocity_z, sp = sqrtf(vx * vx + vz * vz);
        if (game->ball_team >= 0 || !game->ball.in_flight || game->last_release_team != 1 - team || game->ball.height > 2.1f ||
            sp < 1.0f || distance_squared(def->x, def->z, game->ball.x, game->ball.z) > 1.5f * 1.5f ||
            vx * def->facing_x + vz * def->facing_z > 0.0f) return;       /* it went by, or came back off the keeper */
        knock_ball_loose(game, -vx * 0.30f - vz / sp * 3.8f * side, -vz * 0.30f + vx / sp * 3.8f * side, 3.0f, 0.22f, team);
        set_event(game, GAME_EVENT_BLOCK_DOWN);
        return;
    }
    if (kind == GAME_DUEL_STRIP && game->pickup_team == 1 - team && game->pickup_player >= 0) {
        /* he pulls on it as the other man bends to lift: it squirts away along the ground */
        carrier = &game->players[game->pickup_team][game->pickup_player];
        dx = game->ball.x - def->x;
        dz = game->ball.z - def->z;
        if (dx * dx + dz * dz > DUEL_REACH * DUEL_REACH) return;
        {
            float length = fmaxf(sqrtf(dx * dx + dz * dz), 0.2f);
            /* to one side or the other of his pull: by the angle they stand at, so that a mirrored match plays the same */
            side = gaa_lateral_offset(team, side) * (dx * dz > 1e-5f ? 1.0f : dx * dz < -1e-5f ? -1.0f : 0.0f);
            game->pickup_team = game->pickup_player = -1;
            game->pickup_time = 0.0f;
            knock_ball_loose(game, dx / length * 5.0f - dz / length * 2.5f * side, dz / length * 5.0f + dx / length * 2.5f * side, 1.2f, 0.15f, team);
            game->ball.height = 0.25f;
            carrier->action = GAME_ACT_NONE;
            carrier->tackle_cooldown = fmaxf(carrier->tackle_cooldown, 0.4f);
            game->event_team = team;
            set_event(game, GAME_EVENT_TACKLE);
        }
        return;
    }
    if (game->ball_team != 1 - team || game->ball_player < 0) return;
    carrier = &game->players[1 - team][game->ball_player];
    dx = def->x - carrier->x;
    dz = def->z - carrier->z;
    if (dx * dx + dz * dz > DUEL_REACH * DUEL_REACH) return;        /* he got away from it */
    if (kind == GAME_DUEL_SHOULDER) {   /* the hit goes through both of them; the carrier gives more ground */
        if (dx * dx + dz * dz > 1.25f * 1.25f) return;
        bump(carrier, -dx, -dz, 1.0f, 0.45f);
        bump(def, dx, dz, 0.6f, 0.30f);
        return;
    }
    if (kind == GAME_DUEL_RIDE) {       /* knocked off his stride, still on his feet, ball still his */
        separate_contact_pair(carrier, def, 0.92f, 0.55f);
        bump(carrier, -dx, -dz, 0.6f, 0.40f);
        return;
    }
    if (kind == GAME_DUEL_STRIP) {      /* flicked off his hurley, across his run */
        float length = sqrtf(dx * dx + dz * dz), fx = carrier->facing_x, fz = carrier->facing_z;
        if (length > 0.01f) { dx /= length; dz /= length; } else { dx = -fx; dz = -fz; }
        side = dx * -fz + dz * fx >= 0.0f ? 1.0f : -1.0f;       /* to the tackler's side */
        knock_ball_loose(game, dx * 2.4f - fz * side * 1.6f + carrier->vel_x * 0.25f,
                         dz * 2.4f + fx * side * 1.6f + carrier->vel_z * 0.25f, 1.6f, 0.12f, team);
        carrier->action = GAME_ACT_NONE;
        bump(carrier, -dx, -dz, 0.6f, 0.55f);
        carrier->tackle_cooldown = fmaxf(carrier->tackle_cooldown, 0.8f);
        game->cpu_possession_time = 0.0f;
        game->team_possession_time[team] = 0.0f;
        set_event(game, GAME_EVENT_TACKLE);
        return;
    }
    if (carrier->action_released ||
        (carrier->action != GAME_ACT_KICK && carrier->action != GAME_ACT_FREE_KICK && carrier->action != GAME_ACT_GROUND_KICK)) return;
    if (frand01(game) < 0.12f) {
        commit_foul(game, team, index, game->ball_player, GAME_FOUL_TECHNICAL, carrier->x, carrier->z, GAME_EVENT_FOUL_TACKLE);
        return;
    }
    carrier->action_released = 1;       /* the swing dies there: a strike with no speed in it */
    carrier->release_speed = 0.0f;
    if (kind == GAME_DUEL_BLOCK) {
        knock_ball_loose(game, -carrier->facing_x * 5.5f - carrier->facing_z * 4.0f * side,
                         -carrier->facing_z * 5.5f + carrier->facing_x * 4.0f * side, 3.2f, 0.24f, team);
        set_event(game, GAME_EVENT_BLOCK_DOWN);
    } else {        /* hooked: the ball he had thrown up just drops, still going his way */
        knock_ball_loose(game, carrier->vel_x * 0.45f - carrier->facing_z * 1.2f * side,
                         carrier->vel_z * 0.45f + carrier->facing_x * 1.2f * side, 1.0f, 0.24f, team);
        set_event(game, GAME_EVENT_HOOK);
    }
}

/* The defender goes with his man until the hurleys meet. */
static void update_duel(GameState *game, float delta_time)
{
    GamePlayer *def;
    if (game->duel_kind == GAME_DUEL_NONE) return;
    if (game->restart_pending) { game->duel_kind = GAME_DUEL_NONE; return; }
    def = &game->players[game->duel_team][game->duel_player];
    if (game->ball_team == 1 - game->duel_team && game->ball_player >= 0) {
        const GamePlayer *carrier = &game->players[game->ball_team][game->ball_player];
        float dx = carrier->x - def->x, dz = carrier->z - def->z, d = sqrtf(dx * dx + dz * dz);
        if (d > 0.01f && game->duel_kind == GAME_DUEL_SHOULDER) {      /* stride for stride, closing on him from the side */
            float close = clampf((d - SHOULDER_ROOM) / fmaxf(game->duel_time, delta_time), 0.0f, 4.0f);
            float vx = carrier->vel_x + dx / d * close, vz = carrier->vel_z + dz / d * close, v = sqrtf(vx * vx + vz * vz);
            if (v > RUN_MOST) { vx *= RUN_MOST / v; vz *= RUN_MOST / v; }
            def->x = clampf(def->x + vx * delta_time, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            def->z = clampf(def->z + vz * delta_time, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            def->facing_x = carrier->facing_x;
            def->facing_z = carrier->facing_z;
            tactical_observe_physics(&def->tactical_observation, TACTICAL_PHYSICS_CONTACT);
        } else if (d > 0.01f) {
            float step = clampf((d - 1.0f) / fmaxf(game->duel_time, delta_time), 0.0f, 6.5f) * delta_time;
            def->facing_x = dx / d;
            def->facing_z = dz / d;
            def->x = clampf(def->x + def->facing_x * step, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            def->z = clampf(def->z + def->facing_z * step, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            tactical_observe_physics(&def->tactical_observation, TACTICAL_PHYSICS_CONTACT);
        }
    }
    game->duel_time -= delta_time;
    if (game->duel_time <= 0.0f) settle_duel(game);
}

static int attempt_hook_or_block(GameState *game, int def_team, int def_idx)
{
    GamePlayer *def;
    if (def_team < 0 || def_team > 1 || def_idx < 0 || def_idx >= GAME_TEAM_SIZE)
        return 0;
    def = &game->players[def_team][def_idx];
    if (def->off || player_busy(def) || def->tackle_cooldown > 0.0f || game->restart_pending)
        return 0;

    /* 1. Duel during opponent's strike wind-up */
    if (game->ball_team == (1 - def_team) && game->ball_player >= 0) {
        GamePlayer *carrier = &game->players[1 - def_team][game->ball_player];
        int winding_up = (carrier->action == GAME_ACT_KICK ||
                          carrier->action == GAME_ACT_FREE_KICK ||
                          carrier->action == GAME_ACT_GROUND_KICK) &&
                         !carrier->action_released;
        float dx = def->x - carrier->x, dz = def->z - carrier->z;
        float dist = sqrtf(dx * dx + dz * dz);
        if (winding_up && dist <= 1.85f && game->tactical_ai) {
            /* He must meet the hurley just before it reaches the ball, so late in the swing is too late. */
            float left = game_action_contact(carrier->action) - carrier->action_time - 0.04f;
            int block = dx * carrier->facing_x + dz * carrier->facing_z > 0.25f * fmaxf(dist, 0.01f);
            if (left < 0.12f || game->duel_kind != GAME_DUEL_NONE) return 0;
            begin_action(def, block ? GAME_ACT_BLOCK : GAME_ACT_HOOK);
            def->tackle_cooldown = 0.9f;
            start_duel(game, block ? GAME_DUEL_BLOCK : GAME_DUEL_HOOK, def_team, def_idx, left);
            return 1;
        }
        if (winding_up && dist <= 1.85f) {
            float fdot = dx * carrier->facing_x + dz * carrier->facing_z;
            int is_block = fdot > 0.25f * fmaxf(dist, 0.01f);
            float roll = frand01(game);
            if (dist > 0.01f) {
                def->facing_x = -dx / dist;
                def->facing_z = -dz / dist;
            }
            begin_action(def, is_block ? GAME_ACT_BLOCK : GAME_ACT_HOOK);
            def->tackle_cooldown = 0.7f;
            if (roll < 0.12f) {
                commit_foul(game, def_team, def_idx, game->ball_player, GAME_FOUL_TECHNICAL,
                            carrier->x, carrier->z, GAME_EVENT_FOUL_TACKLE);
                return 1;
            }
            /* Clean hook or block-down: interrupt strike and spill the sliotar */
            carrier->action_released = 1;
            carrier->action = GAME_ACT_NONE;
            game->ball_team = -1;
            game->ball_player = -1;
            game->ball.in_flight = 1;
            game->ball.height = fmaxf(game->ball.height, 0.85f);
            game->pickup_delay = 0.24f;
            game->last_touch_team = def_team;
            game->event_team = def_team;
            if (is_block) {
                float dirx = carrier->facing_x, dirz = carrier->facing_z;
                float side = (frand01(game) < 0.5f ? -1.0f : 1.0f);
                game->ball.velocity_x = -dirx * 6.5f - dirz * 4.5f * side;
                game->ball.velocity_z = -dirz * 6.5f + dirx * 4.5f * side;
                game->ball.velocity_y = 3.2f;
                set_event(game, GAME_EVENT_BLOCK_DOWN);
            } else {
                float side = (frand01(game) < 0.5f ? -1.0f : 1.0f);
                game->ball.velocity_x = -carrier->facing_x * 3.8f - carrier->facing_z * 2.5f * side;
                game->ball.velocity_z = -carrier->facing_z * 3.8f + carrier->facing_x * 2.5f * side;
                game->ball.velocity_y = 2.4f;
                set_event(game, GAME_EVENT_HOOK);
            }
            game->ball.curve = 0.0f;
            return 1;
        }
    }

    if (game->tactical_ai && game->ball_team < 0) {
        /* 2. The same on a low ball coming at him: he puts the hurley where it will pass. */
        float vx = game->ball.velocity_x, vz = game->ball.velocity_z, v2 = vx * vx + vz * vz, when, h, off;
        if (!game->ball.in_flight || game->last_release_team != 1 - def_team || game->duel_kind != GAME_DUEL_NONE || v2 < 16.0f) return 0;
        when = ((def->x - game->ball.x) * vx + (def->z - game->ball.z) * vz) / v2;
        if (when < 0.10f || when > 0.42f) return 0;
        h = game->ball.height + game->ball.velocity_y * when - 0.5f * GAME_BALL_GRAVITY * when * when;
        off = distance_squared(def->x, def->z, game->ball.x + vx * when, game->ball.z + vz * when);
        if (h < 0.1f || h > 2.0f || off > 1.3f * 1.3f) return 0;
        def->facing_x = -vx / sqrtf(v2);
        def->facing_z = -vz / sqrtf(v2);
        begin_action(def, GAME_ACT_BLOCK);
        def->tackle_cooldown = 0.9f;
        start_duel(game, GAME_DUEL_BLOCK_BALL, def_team, def_idx, when);
        return 1;
    }

    /* 2. Live block-down on an incoming low sliotar in flight */
    if (game->ball_team < 0 && game->ball.in_flight &&
        game->last_release_team == (1 - def_team) &&
        game->ball.height <= 1.85f &&
        distance_squared(def->x, def->z, game->ball.x, game->ball.z) <= 1.75f * 1.75f) {
        float vx = game->ball.velocity_x, vz = game->ball.velocity_z;
        float bx = def->x - game->ball.x, bz = def->z - game->ball.z;
        if (vx * bx + vz * bz > 0.0f) {
            float sp = sqrtf(vx * vx + vz * vz);
            float nx = sp > 0.1f ? vx / sp : 1.0f, nz = sp > 0.1f ? vz / sp : 0.0f;
            float side = (frand01(game) < 0.5f ? -1.0f : 1.0f);
            def->facing_x = -nx;
            def->facing_z = -nz;
            begin_action(def, GAME_ACT_BLOCK);
            def->tackle_cooldown = 0.7f;
            game->ball.velocity_x = -vx * 0.42f - nz * 3.8f * side;
            game->ball.velocity_z = -vz * 0.42f + nx * 3.8f * side;
            game->ball.velocity_y = 3.0f;
            game->ball.curve = 0.0f;
            game->pickup_delay = 0.22f;
            game->last_touch_team = def_team;
            game->event_team = def_team;
            set_event(game, GAME_EVENT_BLOCK_DOWN);
            return 1;
        }
    }
    return 0;
}

/* When a ball in the air will pass within his swing, or 0 if it will not. */
static float air_strike_in(const GameState *game, const GamePlayer *p)
{
    float vx = game->ball.velocity_x, vz = game->ball.velocity_z, v2 = vx * vx + vz * vz, when, h;
    if (!game->ball.in_flight) return 0.0f;
    when = v2 > 4.0f ? ((p->x - game->ball.x) * vx + (p->z - game->ball.z) * vz) / v2 : 0.25f;
    if (when < 0.10f || when > 0.50f) return 0.0f;
    h = game->ball.height + game->ball.velocity_y * when - 0.5f * GAME_BALL_GRAVITY * when * when;
    if (h < 0.5f || h > 2.7f || distance_squared(p->x, p->z, game->ball.x + vx * when, game->ball.z + vz * when) > 1.5f * 1.5f) return 0.0f;
    return when;
}

/* The ball leaves a first-time strike. */
static void first_time_strike(GameState *game, int team, int player_idx, int is_air, float aim_x, float aim_z,
                              float speed, float lift, float curve)
{
    game->pickup_team = -1;
    game->pickup_player = -1;
    game->pickup_time = 0.0f;
    game->from_kickout = 0;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->ball.velocity_x = aim_x * speed;
    game->ball.velocity_z = aim_z * speed;
    game->ball.velocity_y = lift;
    game->ball.curve = curve;
    game->ball.in_flight = 1;
    game->pickup_delay = 0.18f;
    game->last_release_team = team;
    game->last_release_player = player_idx;
    game->last_release_action = is_air ? GAME_ACT_KICK : GAME_ACT_GROUND_KICK;
    game->last_touch_team = team;
    game->event_team = team;
    set_event(game, is_air ? GAME_EVENT_AIR_BAT : GAME_EVENT_GROUND_PULL);
}

/* #595 Mid-air doubling / batting or first-time turf pull without a pickup first. */
static int attempt_air_or_ground_strike(GameState *game, int team, int player_idx,
                                        GameInput input, int is_air)
{
    GamePlayer *p;
    float aim_x, aim_z, al;
    int fe = input.power > 0.0f;
    float power = clampf(input.power, 0.0f, 1.0f);
    float speed, lift, dist;
    if (team < 0 || team > 1 || player_idx < 0 || player_idx >= GAME_TEAM_SIZE)
        return 0;
    p = &game->players[team][player_idx];
    if (p->off || player_busy(p) || game->restart_pending || game->ball_team >= 0)
        return 0;
    if (game->tactical_ai && (game->duel_kind != GAME_DUEL_NONE || (is_air && air_strike_in(game, p) <= 0.0f))) return 0;
    if (is_air) {
        if (!game->ball.in_flight || (!game->tactical_ai && (game->ball.height < 0.55f || game->ball.height > 3.65f)))
            return 0;
        if (game->last_release_team == team && game->last_release_player == player_idx &&
            game->pickup_delay > 0.0f)
            return 0;
    } else {
        if (game->ball.in_flight || game->ball.height > 0.45f)
            return 0;
    }
    dist = sqrtf(distance_squared(p->x, p->z, game->ball.x, game->ball.z));
    if (dist > (is_air ? (game->tactical_ai ? 14.0f : 2.45f) : 2.35f)) return 0;

    aim_x = fabsf(input.move_x) + fabsf(input.move_z) > 0.05f ? input.move_x : p->facing_x;
    aim_z = fabsf(input.move_x) + fabsf(input.move_z) > 0.05f ? input.move_z : p->facing_z;
    al = sqrtf(aim_x * aim_x + aim_z * aim_z);
    if (al < 0.01f) { aim_x = team == 0 ? 1.0f : -1.0f; aim_z = 0.0f; }
    else { aim_x /= al; aim_z /= al; }
    p->facing_x = aim_x;
    p->facing_z = aim_z;

    if (team == 0 && game->pass_assist_mode < 2 && fe) {
        float gx = goal_x_of(team), gz = GAME_PITCH_WIDTH * 0.5f;
        float dx = gx - p->x, dz = gz - p->z;
        float gd = sqrtf(dx * dx + dz * dz);
        if (gd < 58.0f && (dx * aim_x + dz * aim_z) / fmaxf(gd, 0.1f) > 0.65f) {
            float w = game->pass_assist_mode == 1 ? 0.35f : 0.60f;
            float k = 1.0f - w;
            aim_x = aim_x * k + (dx / gd) * w;
            aim_z = aim_z * k + (dz / gd) * w;
            al = sqrtf(aim_x * aim_x + aim_z * aim_z);
            if (al > 0.01f) { aim_x /= al; aim_z /= al; }
        }
    }

    if (is_air) {
        speed = input.kick_low ? 32.0f : input.kick_long ? 35.0f :
                (fe ? 24.0f + 11.0f * power : 30.0f);
        lift = input.kick_low ? 1.1f : (fe ? 3.5f + 3.0f * power : 4.6f);
    } else {
        speed = input.kick_low ? 33.0f : input.kick_long ? 35.0f :
                (fe ? 23.0f + 12.0f * power : 30.0f);
        lift = input.kick_low ? 0.9f : (fe ? 2.4f + 3.6f * power : 3.2f);
    }
    speed *= role_strike_scale(game, team, player_idx);

    begin_action(p, is_air ? GAME_ACT_KICK : GAME_ACT_GROUND_KICK);
    p->release_dx = aim_x;
    p->release_dz = aim_z;
    p->release_speed = speed;
    p->release_lift = lift;
    p->release_curve = input.curve;
    if (game->tactical_ai) {        /* struck when the hurley gets to it, not when he starts to swing */
        start_duel(game, is_air ? GAME_DUEL_AIR : GAME_DUEL_GROUND, team, player_idx, is_air ? air_strike_in(game, p) : 1.0f);
        return 1;
    }
    first_time_strike(game, team, player_idx, is_air, aim_x, aim_z, speed, lift, input.curve);
    return 1;
}

/* Where and when a runner can first take a ball in the air at chest height, running flat out.
 * Vacuum flight is close enough: the answer is refreshed every tick. Returns 0 when it will be
 * on the ground before he gets there. */
static int meet_flight(const GameState *game, const GamePlayer *runner, float speed,
                       float *x, float *z, float *when)
{
    float t;
    for (t = 0.05f; t < 2.6f; t += 0.05f) {
        float h = game->ball.height + game->ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
        float bx = game->ball.x + game->ball.velocity_x * t;
        float bz = game->ball.z + game->ball.velocity_z * t;
        float reach = speed * t + 0.6f;
        if (h < STRIDE_CATCH_LOW + 0.1f && game->ball.velocity_y - GAME_BALL_GRAVITY * t < 0.0f) return 0;
        if (h > STRIDE_CATCH_HIGH - 0.2f) continue;
        if (distance_squared(runner->x, runner->z, bx, bz) > reach * reach) continue;
        *x = bx;
        *z = bz;
        *when = t;
        return 1;
    }
    return 0;
}

/* ---- High balls. Tactical AI only: a computer player goes up to meet the sliotar where he can reach it. He used to
 * take it anywhere within 2.1 m and up to 4.2 m off the ground, as he left it. One man goes for it with his free hand;
 * his marker may go up with the hurley instead, which reaches higher, to break it down. ------------------------- */
#define LEAP_TOP 2.75f              /* m: ball height at full stretch of the hand, at the top of a good leap */
#define LEAP_HURLEY_TOP 2.95f       /* m: and of a hurley: as high as the drawn player gets it */
#define LEAP_LOW 1.95f              /* below this he takes it with his feet on the ground */
#define LEAP_NEAR 1.05f             /* m from him, along the ground, that his hand covers */
#define LEAP_HURLEY_NEAR 1.35f
#define LEAP_LEAD 0.42f             /* s from going up to being at the top */
#define LEAP_HANDS_UP 0.22f         /* s before his hand is above his head */
#define LEAP_LASTS 0.70f
#define LEAP_RIVAL 2.4f             /* m: near enough to be contesting it */
#define LEAP_BREAKS_OWN_HALF 0.60f  /* how often a man goes up to break it: more often near his own goal */
#define LEAP_BREAKS_FAR_HALF 0.25f
#define LEAP_HURLEY_MEETS 0.60f     /* how often the hurley gets to it when he does */
#define PUCKOUT_LONG 55.0f          /* m from his own end line: men of both sides will be under it */
#define THROW_IN_STEP 2.6f          /* m/s: closing on the ball at a throw-in */
#define LEAP_FUMBLE 0.22f           /* two hands up for the same ball and it breaks off them */

static int leaps_to_meet(const GameState *game, int team, int player)
{
    return game->tactical_ai && !human_controls(game, team, player);
}

/* Seconds until the ball is in his reach overhead, or -1 if it is not going to be. */
static float leap_meets(const GameState *game, const GamePlayer *m)
{
    float t;
    for (t = 0.0f; t < 0.6f; t += 1.0f / 60.0f) {
        float vy = game->ball.velocity_y - GAME_BALL_GRAVITY * t;
        float h = game->ball.height + game->ball.velocity_y * t - 0.5f * GAME_BALL_GRAVITY * t * t;
        if (h < LEAP_LOW) { if (vy < 0.0f) return -1.0f; continue; }
        if (h > LEAP_TOP) continue;
        if (distance_squared(m->x + m->vel_x * t, m->z + m->vel_z * t, game->ball.x + game->ball.velocity_x * t,
                             game->ball.z + game->ball.velocity_z * t) <= LEAP_NEAR * LEAP_NEAR)
            return t;
    }
    return -1.0f;
}

/* Where a dropping ball comes down into reach. Returns 0 if it already has, or never gets that high. */
static int overhead_spot(const GameState *game, float *x, float *z)
{
    float vy = game->ball.velocity_y, over = vy * vy + 2.0f * GAME_BALL_GRAVITY * (game->ball.height - (LEAP_TOP - 0.3f)), t;
    if (over <= 0.0f) return 0;
    t = (vy + sqrtf(over)) / GAME_BALL_GRAVITY;
    if (t <= 0.0f) return 0;
    *x = game->ball.x + game->ball.velocity_x * t;
    *z = game->ball.z + game->ball.velocity_z * t;
    return 1;
}

static int leap_rival(const GameState *game, int team, const GamePlayer *m, float within, int in_the_air)
{
    int i, who = -1;
    float best = within * within;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *o = &game->players[1 - team][i];
        float d = distance_squared(o->x, o->z, m->x, m->z);
        if (o->off || (in_the_air && o->jump_time <= 0.0f) || d >= best) continue;
        best = d;
        who = i;
    }
    return who;
}

/* Nobody near and it is dropping on him: he waits for it with his feet on the ground. */
static int drops_to_him(const GameState *game, int team, const GamePlayer *m)
{
    float h = STRIDE_CATCH_HIGH - 0.45f, over = game->ball.velocity_y * game->ball.velocity_y + 2.0f * GAME_BALL_GRAVITY * (game->ball.height - h), t;
    if (over < 0.0f || (game->from_kickout && team != game->last_release_team) || leap_rival(game, team, m, LEAP_RIVAL, 0) >= 0) return 0;
    t = (game->ball.velocity_y + sqrtf(over)) / GAME_BALL_GRAVITY;
    return distance_squared(m->x + m->vel_x * t, m->z + m->vel_z * t, game->ball.x + game->ball.velocity_x * t,
                            game->ball.z + game->ball.velocity_z * t) < STRIDE_CATCH_RADIUS * STRIDE_CATCH_RADIUS;
}

/* One roll serves both sides, turned round for the side the ball is not travelling towards. Rolling in team order would
 * favour a side; this way a mirrored match plays the same, and men who go up together tend to choose differently. */
static float high_ball_roll(const GameState *game, int team, float roll)
{
    int with_it = (goal_x_of(team) > GAME_PITCH_LENGTH * 0.5f) == (game->ball.velocity_x > 0.0f);
    return with_it ? roll : 1.0f - roll;
}

static void go_up(GameState *game, int team, GamePlayer *m, float roll)
{
    int own_half = (goal_x_of(1 - team) < GAME_PITCH_LENGTH * 0.5f) == (m->x < GAME_PITCH_LENGTH * 0.5f);
    m->jump_time = LEAP_LASTS;
    m->leap_hurley = GAME_LEAP_HAND;
    if (leap_rival(game, team, m, LEAP_RIVAL, 0) >= 0 &&
        high_ball_roll(game, team, roll) < (own_half ? LEAP_BREAKS_OWN_HALF : LEAP_BREAKS_FAR_HALF)) m->leap_hurley = GAME_LEAP_HURLEY;
}

/* A hurley up for it gets there before any hand can. Returns 1 when it breaks the ball down. */
static int break_high_ball(GameState *game)
{
    int team, i, bt = -1, bp = -1;
    float best = LEAP_HURLEY_NEAR * LEAP_HURLEY_NEAR;
    if (!game->tactical_ai || game->ball_team >= 0 || !game->ball.in_flight || game->restart_pending ||
        game->ball.height > LEAP_HURLEY_TOP || game->ball.height < LEAP_LOW) return 0;
    for (team = 0; team < 2; team++)
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *m = &game->players[team][i];
            float d = distance_squared(m->x, m->z, game->ball.x, game->ball.z);
            if (m->off || m->leap_hurley != GAME_LEAP_HURLEY || m->jump_time <= 0.0f || LEAP_LASTS - m->jump_time < LEAP_HANDS_UP ||
                !leaps_to_meet(game, team, i) || d > best + 1e-3f) continue;
            if (bt >= 0 && d > best - 1e-3f && high_ball_roll(game, team, 0.0f) > 0.5f) continue;      /* level: the side it is travelling with */
            if (game->kickout_in_progress && team == game->kickout_team) continue;
            best = d;
            bt = team;
            bp = i;
        }
    if (bt < 0) return 0;
    game->players[bt][bp].leap_hurley = GAME_LEAP_SPENT;        /* one swing at it */
    if (frand01(game) >= LEAP_HURLEY_MEETS) return 0;
    {
        float up = goal_x_of(bt) > GAME_PITCH_LENGTH * 0.5f ? 1.0f : -1.0f, side = gaa_lateral_offset(bt, frand01(game) < 0.5f ? -1.0f : 1.0f);
        float height = game->ball.height;
        knock_ball_loose(game, up * 3.6f, side * 4.4f, 0.8f, 0.10f, bt);
        game->ball.height = height;         /* off the hurley up there, then down among them */
    }
    game->from_kickout = 0;
    game->kickout_in_progress = 0;
    game->kickout_team = -1;
    game->contest_grade = 4;
    game->contest_time = 1.8f;
    set_event(game, GAME_EVENT_BREAKING_BALL);
    return 1;
}

/* Who contests a throw-in for a side. At the start of a half it is the front man of the two, not a shirt number. */
static int throw_in_front(const GameState *game, int team)
{
    const GamePlayer *a = &game->players[team][7], *b = &game->players[team][8];
    if (!game->throw_in_active) return game->throw_in_man[team];
    if (a->off) return 8;
    if (b->off) return 7;
    return fabsf(b->x - GAME_PITCH_LENGTH * 0.5f) < fabsf(a->x - GAME_PITCH_LENGTH * 0.5f) ? 8 : 7;
}

static int update_cpu_players_impl(GameState *game, float delta_time)
{
    int team;
    int player;
    int chasers[2] = { -1, -1 };
    if (game->shootout_active) return 2;
    if (game->restart_type == GAME_RESTART_THROW_IN && game->ball_team < 0) {
        /* only the men the ball is thrown in between contest it; everyone else holds */
        for (team = 0; team < 2; ++team) {
            int player;
            for (player = 0; player < GAME_TEAM_SIZE; ++player) {
                GamePlayer *m = &game->players[team][player];
                if (m->off) continue;
                if (player == throw_in_front(game, team)) {
                    tactical_observe_target(&m->tactical_observation, game->tactical_tick,
                                            game->ball.x, game->ball.z, -1, -1);
                    hurling_observe_decision(game, m, "contest_loose", "contest throw-in",
                                             TACTICAL_OWNER_CHASER);
                } else {
                    tactical_observe_hold_owner(&m->tactical_observation, game->tactical_tick,
                                                "throw_in_hold", "hold throw-in shape",
                                                TACTICAL_OWNER_RESTART);
                }
            }
        }
        {
            /* The two in front close on it as it rolls, and pull for it once it is down (update_ball). */
            for (team = 0; team < 2; team++) {
                GamePlayer *m = &game->players[team][throw_in_front(game, team)];
                float dx = game->ball.x - m->x, dz = game->ball.z - m->z, d = sqrtf(dx * dx + dz * dz), step;
                if (m->off || human_controls(game, team, throw_in_front(game, team)) || d < 0.05f) continue;
                m->facing_x = dx / d;
                m->facing_z = dz / d;
                step = clampf(d - 0.75f, 0.0f, THROW_IN_STEP * delta_time);
                m->x += dx / d * step;
                m->z += dz / d * step;
                m->movement = step > 0.0f ? THROW_IN_STEP / PLAYER_SPEED : 0.0f;
            }
        }
        return 3;
    }
    float target_x = game->ball.x;
    float target_z = game->ball.z;
    float leap_roll = -1.0f;        /* rolled when somebody first goes up this tick */
    if (game->ball_team < 0 && game->ball.in_flight)
    {
        ball_landing_position(game, &target_x, &target_z);
        /* a long puck-out is fought for in the air, not where it bounces */
        float ox, oz;
        if (game->tactical_ai && game->from_kickout && overhead_spot(game, &ox, &oz) &&
            fabsf(ox - goal_x_of(1 - game->last_release_team)) > PUCKOUT_LONG) {
            target_x = ox;
            target_z = oz;
        }
    }

    for (team = 0; team < 2; team++) {
        int closest = -1, meeting = 0;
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
            if (team == 1 && game->human_team[1] && player == game->team_selected[1]) continue;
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
            if (player != 0 && member->jump_time <= 0.0f && game->ball_team < 0 && game->ball.in_flight &&
                member->stumble_time <= 0.0f && leaps_to_meet(game, team, player)) {
                float meets = team == game->last_release_team && player == game->last_release_player ? -1.0f : leap_meets(game, member);
                if (meets >= 0.0f && meets <= LEAP_LEAD && !drops_to_him(game, team, member)) {
                    if (leap_roll < 0.0f) leap_roll = frand01(game);
                    go_up(game, team, member, leap_roll);
                }
            }
            if (player != 0 && !game->tactical_ai && member->jump_time <= 0.0f && game->ball_team < 0 && game->ball.in_flight &&
                game->ball.height >= 1.2f && game->ball.height <= 4.8f &&
                distance_squared(member->x, member->z, game->ball.x,
                                 game->ball.z) <= 4.0f * 4.0f) {
                member->jump_time = 0.7f;   /* start the leap once; do not freeze it at the takeoff */
            }
            if (game->ball_team != team) {
                float distance;
                if (player == 0 &&
                    (game->ball_team >= 0 || !game_in_small_rectangle(team, chase_x, chase_z)))
                    continue;
                if (game->tactical_ai && game->tactical_shape[team] == GAME_TACTIC_SWEEPER &&
                    player == 5 && game_distance_to_goal(1 - team, chase_x, chase_z) > 34.0f)
                    continue; /* sweeper holds D screen unless danger enters inside 34m */
                distance = distance_squared(member->x, member->z,
                                                  chase_x, chase_z);
                if (in_the_air && player != 0 &&
                    !(team == game->last_release_team && player == game->last_release_player)) {
                    float mx, mz, when;
                    if (meet_flight(game, member, AI_SPEED * stamina_scale(member), &mx, &mz, &when) &&
                        when < soonest) {
                        soonest = when;
                        meeting = player + 1;
                        meet_x = mx;
                        meet_z = mz;
                    }
                }
                if (distance < closest_distance) {
                    closest_distance = distance;
                    closest = player;
                }
            }
        }

        if (meeting) {      /* somebody can take it on the full: he goes, not the man under the bounce */
            closest = meeting - 1;
            chase_x = meet_x;
            chase_z = meet_z;
            closest_distance = distance_squared(game->players[team][closest].x,
                                                game->players[team][closest].z, meet_x, meet_z);
        }
        if (closest >= 0) {
            GamePlayer *chaser = &game->players[team][closest];
            chasers[team] = closest;
            tactical_observe_target(&chaser->tactical_observation, game->tactical_tick,
                                    chase_x, chase_z,
                                    game->ball_team >= 0 ? game->ball_team : -1,
                                    game->ball_team >= 0 ? game->ball_player : -1);
            hurling_observe_decision(game, chaser,
                                     game->ball_team >= 0 ? "press_carrier" : "contest_loose",
                                     "authoritative chaser selection", TACTICAL_OWNER_CHASER);
        }
        if (closest >= 0 && game->tactical_ai && game->ball_team == 1 - team && game->ball_player >= 0) {
            const GamePlayer *carrier = &game->players[game->ball_team][game->ball_player];
            float to_carrier = distance_squared(game->players[team][closest].x,
                                                game->players[team][closest].z, carrier->x, carrier->z);
            if (to_carrier < 2.6f * 2.6f) {     /* arrived: close on the man himself */
                chase_x = carrier->x;
                chase_z = carrier->z;
                closest_distance = to_carrier;
            }
        }
        if (closest >= 0 && closest_distance >
            (game->tactical_ai && game->ball_team < 0 ? 0.25f * 0.25f : 1.2f * 1.2f)) {
            GamePlayer *chaser = &game->players[team][closest];
            float dx = chase_x - chaser->x;
            float dz = chase_z - chaser->z;
            float length = sqrtf(dx * dx + dz * dz);
            if (length > 0.001f) {
                float cap = AI_SPEED * stamina_scale(chaser) * role_speed_scale(game, team, closest) / cpu_tune(game, team)->reaction;
                float step;
                float gap = length;
                /* a CPU defender closing on a human carrier holds his line
                 * instead of sprinting through him. Both-CPU matches do not. */
                if (game->ball_team >= 0 && game->ball_team <= 1 &&
                    game->human_team[game->ball_team] && game->ball_player >= 0 &&
                    team != game->ball_team)
                    cap = (gap > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) *
                          stamina_scale(chaser) * role_speed_scale(game, team, closest) / cpu_tune(game, team)->reaction;
                /* Most defenders get in front before they tackle. About one
                 * approach in six dives in from behind and takes the free. */
                if (game->ball_team >= 0 && game->ball_player >= 0 && game->ball_team != team) {
                    const GamePlayer *car = &game->players[game->ball_team][game->ball_player];
                    float ax = chaser->x - car->x, az = chaser->z - car->z;
                    float al = sqrtf(ax * ax + az * az);
                    float ap = al > 0.05f ? (ax * car->facing_x + az * car->facing_z) / al : 1.0f;
                    if (game->human_team[game->ball_team] && team != game->ball_team)
                        cap = (al > 8.0f ? AI_CHASE_FAR : AI_CHASE_NEAR) *
                              stamina_scale(chaser) * role_speed_scale(game, team, closest) / cpu_tune(game, team)->reaction;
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
                            dx = car->x + fx / fl * (game->tactical_ai ? HEAD_OFF : 1.65f) - chaser->x;
                            dz = car->z + fz / fl * (game->tactical_ai ? HEAD_OFF : 1.65f) - chaser->z;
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
        /* A man bending to lift with an opponent beside him does not always get to finish. */
        if (game->tactical_ai && !game->human_team[team] && game->pickup_team == 1 - team && game->pickup_player >= 0 &&
            game->duel_kind == GAME_DUEL_NONE && closest >= 0 && !player_busy(&game->players[team][closest]) &&
            game->players[team][closest].tackle_cooldown <= 0.0f &&
            distance_squared(game->players[team][closest].x, game->players[team][closest].z, game->ball.x, game->ball.z) < 1.7f * 1.7f &&
            frand01(game) < LIFT_CONTEST * delta_time) {
            GamePlayer *who = &game->players[team][closest];
            float bx = game->ball.x - who->x, bz = game->ball.z - who->z, bl = fmaxf(sqrtf(bx * bx + bz * bz), 0.05f);
            who->facing_x = bx / bl;
            who->facing_z = bz / bl;
            begin_action(who, GAME_ACT_TACKLE);
            who->tackle_cooldown = 1.15f;
            start_duel(game, GAME_DUEL_STRIP, team, closest, 0.18f);
        }
        /* #595 Tactical AI: block incoming low shot, double mid-air or pull off the turf near goal */
        if (game->tactical_ai && closest >= 0 && game->ball_team < 0 &&
            !game->restart_pending && !game->human_team[team]) {
            const GamePlayer *c = &game->players[team][closest];
            float gd = game_distance_to_goal(team, c->x, c->z);
            if (game->ball.in_flight && game->last_release_team == (1 - team) &&
                distance_squared(c->x, c->z, game->ball.x, game->ball.z) <= 11.0f * 11.0f &&
                frand01(game) < 2.6f * delta_time) {     /* per second, not per tick: about one low pass in five */
                attempt_hook_or_block(game, team, closest);
            } else if (gd < 26.0f && fabsf(c->z - GAME_PITCH_WIDTH * 0.5f) < 12.0f &&
                       (air_strike_in(game, c) > 0.0f || distance_squared(c->x, c->z, game->ball.x, game->ball.z) <= 2.2f * 2.2f)) {
                GameInput ai = { 0 };
                ai.move_x = goal_x_of(team) - c->x;
                ai.move_z = GAME_PITCH_WIDTH * 0.5f - c->z;
                if (game->ball.in_flight && game->ball.velocity_y < 0.0f &&
                    frand01(game) < 0.18f) {
                    ai.kick = 1;
                    attempt_air_or_ground_strike(game, team, closest, ai, 1);
                } else if (!game->ball.in_flight && game->ball.height <= 0.4f &&
                           nearest_defender_distance(game, team, c->x, c->z) < 3.0f &&
                           frand01(game) < 0.45f) {
                    ai.kick_low = 1;
                    attempt_air_or_ground_strike(game, team, closest, ai, 0);
                }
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
        int nearest_def = -1;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[def][player].off) continue;
            float distance = distance_squared(
                game->players[def][player].x, game->players[def][player].z,
                carrier->x, carrier->z);
            if (distance < nearest_distance) {
                nearest_distance = distance;
                nearest_def = player;
            }
        }
        /* #595 Timed hook or block-down if carrier is winding up a strike */
        if (nearest_def >= 0 && nearest_distance <= 1.85f * 1.85f &&
            (carrier->action == GAME_ACT_KICK || carrier->action == GAME_ACT_FREE_KICK ||
             carrier->action == GAME_ACT_GROUND_KICK) &&
            !carrier->action_released &&
            /* A hook or block comes off about one strike in five, over the whole swing. The old
             * roll ran every tick, so a defender in reach all but always got it (#1050). */
            frand01(game) < (game->tactical_ai ? 0.24f * delta_time / fmaxf(game_action_contact(GAME_ACT_KICK), 0.1f) : 0.35f)) {
            if (attempt_hook_or_block(game, def, nearest_def)) return 1;
        }
        if (nearest_distance <= CPU_TACKLE_RANGE * CPU_TACKLE_RANGE) {
            *t_time += delta_time;
            if (*t_time >= (game->tactical_ai ? TACTICAL_TACKLE_COMMIT : CPU_TACKLE_COMMIT_TIME) * cpu_tune(game, def)->tackle_commit &&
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
                    /* From behind or over the shoulder is a free; a frontal
                     * tackle is less certain while the carrier is balancing. */
                    GamePlayer *who = &game->players[def][tackler];
                    float bx = who->x - carrier->x, bz = who->z - carrier->z;
                    float bl = sqrtf(bx * bx + bz * bz);
                    int call = game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                                                who->x, who->z, who->facing_x, who->facing_z);
                    int heavy = carrier->action == GAME_ACT_SOLO;
                    float miss_at;
                    int swung = 0;
                    if (call != GAME_TACKLE_OK && (*t_plan == 2 || (game->tactical_ai && *t_plan != 1)) && !(game->tactical_ai && bl < 1.9f && frand01(game) < CPU_RASH_TACKLE)) {
                        /* still getting in front: no swing this time */
                    } else if (who->tackle_cooldown > 0.0f) {
                        /* Returning here skipped the off-ball planners, so everybody else on the
                         * pitch missed a stride. With carriers on the move that is every 0.2 s. */
                        if (game->tactical_ai) goto position_off_ball;
                        return 1;
                    } else {
                        begin_action(who, GAME_ACT_TACKLE);
                        who->tackle_cooldown = 1.15f;
                        if (bl < 3.2f && call != GAME_TACKLE_OK) {
                            commit_foul(game, def, tackler, game->ball_player, GAME_FOUL_TECHNICAL,
                                        carrier->x, carrier->z,
                                        call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND
                                                                  : GAME_EVENT_TACKLE_SHOULDER);
                            if (game->tactical_ai && !game->restart_pending) goto position_off_ball;  /* advantage */
                            return 1;
                        }
                        roll = frand01(game);
                        miss_at = heavy ? 0.40f : 0.62f;
                        if (roll < (game->tactical_ai ? CPU_CLUMSY_TACKLE : 0.10f)) {
                            int foul = roll < 0.10f ? pick_cynical_foul(game) : GAME_FOUL_TECHNICAL;
                            if (foul != GAME_FOUL_TECHNICAL)
                                begin_action(&game->players[def][tackler], GAME_ACT_TRIP);
                            commit_foul(game, def, tackler, game->ball_player, foul, carrier->x, carrier->z,
                                        GAME_EVENT_FOUL_TACKLE);
                            if (game->tactical_ai && !game->restart_pending) goto position_off_ball;  /* advantage */
                            return 1;
                        }
                        if (roll > miss_at && game->tactical_ai && roll < miss_at + SHOULDER_SHARE && alongside(game, who, carrier)) {
                            start_duel(game, GAME_DUEL_SHOULDER, def, tackler, DUEL_TACKLE_SWING);      /* no way to the ball: he leans on him */
                            goto position_off_ball;
                        }
                        if (roll > miss_at) {            /* tackle missed */
                            if (game->tactical_ai) goto position_off_ball;
                            return 1;
                        }
                        swung = 1;
                    }
                    if (swung && game->tactical_ai) {
                        start_duel(game, !heavy && roll > 0.10f + (miss_at - 0.10f) * TACKLE_STRIP_SHARE ?
                                   alongside(game, who, carrier) ? GAME_DUEL_SHOULDER : GAME_DUEL_RIDE : GAME_DUEL_STRIP, def, tackler, DUEL_TACKLE_SWING);
                        goto position_off_ball;
                    }
                    if (swung) {
                        game->ball_team = def;
                        game->ball_player = tackler;
                        game->steps_carried = 0;
                        game->step_time = 0.0f;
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
    if (!game->tactical_ai && game->ball_team == 1 && game->ball_player >= 0) {
        static const int support_players[3] = {7, 8, 12};
        int support;
        const GamePlayer *carrier =
            &game->players[1][game->ball_player];
        for (support = 0; support < 3; support++) {
            int index = support_players[support];
            GamePlayer *member = &game->players[1][index];
            float target_x;
            float target_z;
            float dx;
            float dz;
            float length;
            float step;
            if (index == game->ball_player) continue;
            target_x = clampf(carrier->x - 9.0f - (float)support * 6.0f,
                              1.0f, GAME_PITCH_LENGTH - 1.0f);
            target_z = GAME_PITCH_WIDTH * 0.5f +
                (support == 0 ? -13.0f : support == 1 ? 13.0f : 0.0f);
            dx = target_x - member->x;
            dz = target_z - member->z;
            length = sqrtf(dx * dx + dz * dz);
            if (length <= 1.5f) continue;
            step = fminf(AI_JOG_SPEED * delta_time, length - 1.5f);
            member->facing_x = dx / length;
            member->facing_z = dz / length;
            member->x = clampf(member->x + member->facing_x * step,
                               1.0f, GAME_PITCH_LENGTH - 1.0f);
            member->z = clampf(member->z + member->facing_z * step,
                               1.0f, GAME_PITCH_WIDTH - 1.0f);
            member->movement = clampf(step / (AI_JOG_SPEED * delta_time), 0.0f, 1.0f);
            tactical_observe_target(&member->tactical_observation, game->tactical_tick,
                                    target_x, target_z, -1, -1);
            hurling_observe_decision(game, member,
                                     support < 2 ? "support_close" : "support_deep",
                                     "legacy CPU support lane", TACTICAL_OWNER_SUPPORT);
        }
    }
    memset(ai_handled, 0, sizeof ai_handled);
    if (game->ai_support && !game->restart_pending) update_support_and_marking(game, delta_time, chasers);
    shape_kickout(game, delta_time, chasers);
    update_formation(game, delta_time, chasers);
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
                (team == 1 && game->human_team[1] && player == game->team_selected[team])) continue;
            tactical_observe_hold_owner(&member->tactical_observation, game->tactical_tick,
                                        "candidate_decay",
                                        "candidate selection decayed movement before CPU planner early return",
                                        TACTICAL_OWNER_OTHER_AI);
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
        /* Without the ball, get men behind it. A short puck-out scores one time in four in real matches because there is a
         * whole side to play through (REAL_MATCH_STATS.md). */
        float drop_off = game->tactical_ai ? -BEHIND_BALL : -5.0f;
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (game->players[team][player].off) continue;
            GamePlayer *m = &game->players[team][player];
            float fx, fz;
            gaa_team_formation(team, player, &fx, &fz);
            float hx = fx;
            float hz = fz;
            float tx, tz, dx, dz, d, step;
            if (!formation_player_available(game, team, player, chasers)) continue;
            tx = hx + (game->ball.x - GAME_PITCH_LENGTH * 0.5f) * 0.45f +
                 (possession == team ? 9.0f : drop_off) * dir;
            tz = hz + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.3f;
            if (shape == GAME_TACTIC_SWEEPER) {
                if (player == 5) {
                    /* #6 sweeper holds D screen 24-30m ahead of own goal */
                    float sw_x = team == 0 ? 27.0f : GAME_PITCH_LENGTH - 27.0f;
                    tx = sw_x + (possession == team ? 4.0f * dir : 0.0f);
                    tz = GAME_PITCH_WIDTH * 0.5f + (game->ball.z - GAME_PITCH_WIDTH * 0.5f) * 0.45f;
                } else if (player == 12 || player == 14) {
                    /* Two-man inside line: wide, and working back towards the play. (#11 holds his place: when he dropped into
                     * midfield nobody went with him, and once passes were struck the shape won 264-111.) Standing on a fixed
                     * 21 m spot left them free whatever the ball did, and the shape won two games to one. Once fewer men chased
                     * every loose ball, working back 14 m was worth 58 games in 100; 10 m is worth 51. */
                    tx -= dir * 10.0f;
                    tz = team == 0
                        ? (player == 12 ? 25.0f : GAME_PITCH_WIDTH - 25.0f)
                        : (player == 12 ? GAME_PITCH_WIDTH - 25.0f : 25.0f);
                }
            } else if (shape == GAME_TACTIC_PRESS && player >= 4 && player <= 8) {
                tx += dir * 2.0f;       /* at 3 m, once passes were chosen by what they are worth, the shape won 56 in 100 */
            }
            if (player == 0) {
                SportsGoalTarget tgt = hurling_goal_target_for(team);
                SportsGoalDefenceInput kin;
                SportsGoalDefenceDecision kdec;
                fill_keeper_defence_input(game, team, m, game->ball.x, game->ball.height,
                                          game->ball.z, game->ball.in_flight, &kin);
                gaelic_keeper_decide(&tgt, &kin, &kdec);
                tx = kdec.target_x;
                tz = kdec.target_z;
            }
            if (player >= 1 && player <= 3)
                tx = team == 0 ? fminf(tx, 66.0f) : fmaxf(tx, 74.0f);
            if (player >= 12)
                tx = team == 0 ? fmaxf(tx, 74.0f) : fminf(tx, 66.0f);
            tx = clampf(tx, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            tz = clampf(tz, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            if (game->restart_pending) {      /* hold position during a restart */
                m->movement = 0.0f;
                hurling_observe_decision(game, m, "hold_restart", "hold shape for restart",
                                         TACTICAL_OWNER_RESTART);
                tactical_observe_hold(&m->tactical_observation, game->tactical_tick,
                                      "hold_restart", "hold shape for restart");
                continue;
            }
            tactical_observe_target(&m->tactical_observation, game->tactical_tick, tx, tz, -1, -1);
            hurling_observe_decision(game, m, "formation", "hold team formation",
                                     TACTICAL_OWNER_FORMATION);
            dx = tx - m->x; dz = tz - m->z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 1.0f) { m->movement = 0.0f; continue; }
            step = fminf(game_arrive_speed(game, d > 10.0f ? AI_SPEED : AI_JOG_SPEED, d) * delta_time, d);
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

/* A fifth step while carrying in hand is overcarrying. */
static int count_steps(GameState *game, float distance)
{
    if (game->ball_on_hurley) return 0;
    return gaa_count_steps(&game->steps_carried, &game->step_time, distance, GAME_CARRY_STEPS);
}

static void start_solo(GameState *game, GamePlayer *carrier)
{
    begin_action(carrier, GAME_ACT_SOLO);
    game->steps_carried = 0;
    game->step_time = 0.0f;
    game->ball_on_hurley = 1;
    set_event(game, GAME_EVENT_SOLOED);
}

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
 * 6.5 m apart. In real matches 55 shots from play in 100 score (REAL_MATCH_STATS.md); at 0.21 a metre ours scored 65. */
static float shot_spread(float distance, float pressure)
{
    return 1.6f + distance * 0.27f + (pressure < 2.5f ? 2.5f : 0.0f);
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

const PassChoiceProbe *hurling_pass_probe;

float hurling_pass_worth(int kind, const PassOption *option)
{
    float worth = PASS_OUT_BIAS[kind];
    int i, k;
    for (i = 0; i < PASS_HIDDEN; i++) {
        float on = PASS_IN_BIAS[kind][i];
        for (k = 0; k < PASS_FEATURES; k++) on += PASS_IN[kind][i][k] * option->feature[k];
        if (on > 0.0f) worth += on * PASS_OUT[kind][i];
    }
    return worth * 3.0f;
}

static void describe_pass(const GameState *game, int team, const GamePlayer *mate, float from_x, float from_z, float space,
                          float lane, float pressure, float dir, PassOption *o)
{
    float crowd = 0.0f, ahead = 20.0f, *f = o->feature;
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        const GamePlayer *d = &game->players[1 - team][i];
        float away, goalside = (d->x - o->x) * dir;
        if (d->off) continue;
        away = sqrtf(distance_squared(d->x, d->z, o->x, o->z));
        if (away < 10.0f) crowd += 1.0f;
        if (i > 0 && goalside > 0.5f && away < ahead && goalside > 0.5f * away) ahead = away;
    }
    f[0] = o->distance / 42.0f;
    f[1] = (o->x - from_x) * dir / 42.0f;
    f[2] = fminf(space, 12.0f) / 12.0f;                         /* round the man now */
    f[3] = fminf(lane, 8.0f) / 8.0f;
    f[4] = fabsf(goal_x_of(team) - o->x) / 140.0f;
    f[5] = fabsf(o->z - GAME_PITCH_WIDTH * 0.5f) / 45.0f;
    f[6] = fminf(nearest_defender_distance(game, team, o->x, o->z), 12.0f) / 12.0f;      /* and where it comes down */
    f[7] = mate->vel_x * dir / 9.0f;
    f[8] = fminf(pressure, 10.0f) / 10.0f;
    f[9] = ahead / 20.0f;                                       /* nobody goalside of him for this far */
    f[10] = fabsf(o->z - from_z) / 45.0f;
    f[11] = crowd / 5.0f;
}

static int best_pass(const GameState *game, int team, int kind, const PassOption *options, int count)
{
    int learned = (game->learned_passing >> team) & 1, best = 0, i;
    float most = -1000000.0f;
    for (i = 0; i < count; i++) {
        float worth = learned ? hurling_pass_worth(kind, &options[i]) : options[i].rule_score;
        if (worth > most) { most = worth; best = i; }
    }
    if (hurling_pass_probe && hurling_pass_probe->pick) best = hurling_pass_probe->pick(game, team, kind, options, count, best);
    return best;
}

#define PASS_WILD 0.3f           /* m to the side for every metre, times how careless the level is */
#define LOOKS_AGAIN 0.85f        /* share of an easier side's strikes. At none of them the top level won nine in ten */
#define STRIKE_EDGE 0.06f        /* points: a strike has to be this much better than a hand pass. Keeps 63 in 100 struck */
#define STRIKE_SHARE 0.70f       /* how often he strikes a pass when a hand pass is on as well */
#define STRIKE_ROOM 1.5f         /* m: nearer than this there is no room to swing */
/* The CPU carrier's choice between running on, a hand-pass and a kick-pass (#1050).
 *
 * He runs while there is grass in front of him and his run is young. Closed down, or once he
 * has had his run (or a little before, when a good hand-pass is on), he gives it to a supporting
 * player, by hand when one is close enough and by foot when only a longer ball is on. Returns 1 when a release was started. */
static int cpu_carrier_pass(GameState *game, int team, float t, float pressure, float dir, int can_kick)
{
    GamePlayer *carrier = &game->players[team][game->ball_player];
    float ahead = defender_ahead(game, team, carrier);
    int pressed = pressure < 1.8f || ahead < 4.0f || carrier->stumble_time > 0.0f;
    int tired_of_it = t > game->carry_budget;
    int learned = (game->learned_passing >> team) & 1, hands = 0, strikes = 0, hand = -1, foot = -1, player;
    PassOption by_hand[GAME_TEAM_SIZE], struck[GAME_TEAM_SIZE * 4], h = { 0 }, k = { 0 };
    float hand_score = -1000000.0f, foot_score = -1000000.0f;
    float hx, hz, kx, kz;

    if (t < CARRY_MIN_TIME || !(pressed || tired_of_it || t > 0.9f)) return 0;
    release_point(carrier, GAME_ACT_HANDPASS, &hx, &hz);
    release_point(carrier, GAME_ACT_KICK, &kx, &kz);
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *mate = &game->players[team][player];
        float space, forward, d, x, z, lane, score, time, run_x, run_z;
        int aim;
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
        if (d >= 2.5f && d <= 14.0f && forward > (pressed ? -6.0f : -2.0f) && lane > 1.1f && space > 1.6f) {
            PassOption *o = &by_hand[hands++];
            score = forward * 0.35f + fminf(space, 8.0f) + fminf(lane, 4.0f) - d * 0.15f;
            *o = (PassOption){ player, x, z, d, score, { 0 } };
            describe_pass(game, team, mate, hx, hz, space, lane, pressure, dir, o);
            hand_score = fmaxf(hand_score, score);
        }
        /* kick-pass into his run; a side that has learned also looks at the grass in front of him and either side of him */
        d = sqrtf(distance_squared(kx, kz, mate->x, mate->z));
        time = game_action_contact(GAME_ACT_KICK) + d / (15.0f + d * 0.3f);
        run_x = mate->x + mate->vel_x * time * 0.6f;
        run_z = mate->z + mate->vel_z * time * 0.6f;
        for (aim = 0; aim < (learned ? 4 : 1); aim++) {
            x = clampf(run_x + (aim == 1 ? dir * 5.0f : 0.0f), 4.0f, GAME_PITCH_LENGTH - 4.0f);
            z = clampf(run_z + (aim == 2 ? 5.0f : aim == 3 ? -5.0f : 0.0f), 6.0f, GAME_PITCH_WIDTH - 6.0f);
            d = sqrtf(distance_squared(kx, kz, x, z));
            forward = (x - kx) * dir;
            if (d >= 14.0f && d <= (aim ? 50.0f : 42.0f) && forward > 2.0f && space > (aim ? 1.2f : 2.5f) &&
                nearest_defender_distance(game, team, x, z) > 3.0f) {
                PassOption *o = &struck[strikes++];
                score = forward * 0.35f + fminf(space, 12.0f) - d * 0.12f +
                        (game_distance_to_goal(team, x, z) < 40.0f ? 3.0f : 0.0f);
                *o = (PassOption){ player, x, z, d, score, { 0 } };
                describe_pass(game, team, mate, kx, kz, space, pass_lane(game, team, kx, kz, x, z), pressure, dir, o);
                foot_score = fmaxf(foot_score, score);
            }
        }
    }
    if (hands) { h = by_hand[best_pass(game, team, PASS_BY_HAND, by_hand, hands)]; hand = h.player; }
    if (strikes) { k = struck[best_pass(game, team, PASS_STRUCK, struck, strikes)]; foot = k.player; }
    /* A really good ball over the top is worth an early kick; otherwise work it by hand. */
    if (can_kick && foot >= 0 && !pressed && t > 0.9f && foot_score > KICK_EARLY_SCORE &&
        frand01(game) < 0.02f) hand = -1;
    else if (!pressed && !tired_of_it &&
             /* nobody on him yet, but a man is closing and a good hand-pass is on: often he gives it early */
             !(hand >= 0 && pressure < 8.0f && hand_score > 6.0f && frand01(game) < 0.04f)) return 0;
    {   /* an easier side is less accurate; the top level passes where it means to */
        float wild = cpu_tune(game, team)->error - 1.0f;
        if (wild > 0.0f && (hand >= 0 || foot >= 0)) {
            h.z += gaa_lateral_offset(team, (frand01(game) - 0.5f) * 2.0f * wild * h.distance * PASS_WILD);
            k.z += gaa_lateral_offset(team, (frand01(game) - 0.5f) * 2.0f * wild * k.distance * PASS_WILD);
        }
    }
    /* Both on: more often than not he strikes it. In real matches 63 passes in 100 are struck (REAL_MATCH_STATS.md); ours
     * were one in six, because he only looked for one when there was nobody to hand it to. */
    if (hand >= 0 && foot >= 0 && can_kick && pressure > STRIKE_ROOM) {
        float roll = frand01(game);
        if (learned ? hurling_pass_worth(PASS_STRUCK, &k) > hurling_pass_worth(PASS_BY_HAND, &h) + STRIKE_EDGE : roll < STRIKE_SHARE) hand = -1;
    }
    if (hand >= 0) {
        float speed = HANDPASS_SPEED + h.distance * 0.45f;
        if (hurling_pass_probe && hurling_pass_probe->passed) hurling_pass_probe->passed(game, team, PASS_BY_HAND, &h);
        hurling_observe_decision(game, carrier, "handpass", "hand-pass to open support", TACTICAL_OWNER_CARRIER);
        cpu_release_toward_team_player(game, team, game->ball_player, h.x, h.z, speed,
                                       lift_for(h.distance, speed, HANDPASS_HEIGHT, 1.25f), GAME_EVENT_HANDPASSED, hand);
        return 1;
    }
    if (foot >= 0 && can_kick && (!pressed || t > 0.8f || pressure > STRIKE_ROOM)) {
        float speed = 15.0f + k.distance * 0.3f;
        if (hurling_pass_probe && hurling_pass_probe->passed) hurling_pass_probe->passed(game, team, PASS_STRUCK, &k);
        hurling_observe_decision(game, carrier, "kickpass", "strike forward into space", TACTICAL_OWNER_CARRIER);
        cpu_release_toward_team_player(game, team, game->ball_player, k.x, k.z, speed,
                                       lift_for(k.distance, speed, 0.28f, 1.6f), GAME_EVENT_KICKED, foot);
        /* an easier side does not always look again as he swings */
        carrier->pass_to = cpu_tune(game, team)->error > 1.0f && frand01(game) > LOOKS_AGAIN ? 0 : foot + 1;
        return 1;
    }
    return 0;       /* nothing on: keep the ball and keep running */
}

/* Is a free team-mate well nearer the posts, with a clear line to him?  Then a long shot can wait. */
static int better_placed_mate(const GameState *game, int team, const GamePlayer *carrier, float goal_distance)
{
    int player;
    for (player = 1; player < GAME_TEAM_SIZE; player++) {
        const GamePlayer *m = &game->players[team][player];
        float d;
        if (m == carrier || m->off || player_busy(m)) continue;
        d = sqrtf(distance_squared(m->x, m->z, carrier->x, carrier->z));
        if (d < 4.0f || d > 34.0f || game_distance_to_goal(team, m->x, m->z) > goal_distance - 6.0f) continue;
        if (nearest_defender_distance(game, team, m->x, m->z) > 3.0f &&
            pass_lane(game, team, carrier->x, carrier->z, m->x, m->z) > 1.8f) return 1;
    }
    return 0;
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
    float kick_x, kick_z, kick_distance;
    int can_kick;
    float shot_range = game->tactical_ai ? 58.0f : 36.0f;
    float shot_off_max = game->tactical_ai ? 24.0f : 20.0f;

    if (player_busy(carrier)) {
        /* update_cpu_players already recorded this tick's single carrier owner. */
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

    /* The run goes on through the swing, so aim and weight it from where the ball will leave. A
     * strike takes up to two more steps with the ball in hand; on the hurley they do not count. */
    release_point(carrier, GAME_ACT_KICK, &kick_x, &kick_z);
    kick_distance = game->tactical_ai ? game_distance_to_goal(team, kick_x, kick_z) : goal_distance;
    can_kick = game->ball_on_hurley || game->steps_carried <= GAME_CARRY_STEPS - 2;

    if (t > (game->tactical_ai ? 0.45f : 0.3f) && goal_distance <= shot_range && goal_offset <= shot_off_max &&
        (!game->tactical_ai ||
         (can_kick && (goal_distance <= 30.0f || (goal_distance <= 44.0f && pressure > 2.6f) ||
                       (pressure > 4.0f && t > 0.9f) || t > game->carry_budget) &&
          !(goal_distance > 22.0f && goal_distance < 44.0f && goal_offset < 19.0f && t < game->carry_budget + 1.5f &&
            defender_ahead(game, team, carrier) > 6.0f) &&      /* the way to goal is open: take it on */
          (goal_distance <= 30.0f || t > game->carry_budget + 2.0f ||
           !better_placed_mate(game, team, carrier, goal_distance))))) {
        int go_for_goal = goal_distance <= (game->tactical_ai ? 25.0f : 22.0f) && goal_offset < (game->tactical_ai ? 10.0f : 8.0f);   /* from a tighter angle he takes his point */
        float speed = go_for_goal ? 29.0f : (goal_distance > 46.0f ? 29.5f : 26.5f);
        float target_z = GAME_PITCH_WIDTH * 0.5f;
        float lift;
        if (game->tactical_ai) {
            if (go_for_goal) {
                target_z += gaa_lateral_offset(team, (frand01(game) < 0.5f ? -1.8f : 1.8f) * cpu_tune(game, team)->error);
            } else {
                /* Natural inter-county point spread: mostly between posts, occasional wide */
                float spread = (frand01(game) - 0.5f) * shot_spread(kick_distance, pressure);
                target_z += gaa_lateral_offset(team, spread * cpu_tune(game, team)->error);
            }
        }
        /* a point from close in goes well over the men in front of goal; hit flat, half were caught */
        lift = lift_for(kick_distance, speed, 1.0f, go_for_goal ? 1.35f :
                        game->tactical_ai && kick_distance < 44.0f ? 4.4f + (44.0f - kick_distance) * 0.25f : 4.4f);
        hurling_observe_decision(game, carrier, "shoot", "CPU strike toward goal",
                                 TACTICAL_OWNER_CARRIER);
        cpu_release_toward_team(game, team, game->ball_player, target_goal_x, target_z,
                                speed, lift, GAME_EVENT_KICKED);
        return;
    }
    if (game->tactical_ai && cpu_carrier_pass(game, team, t, pressure, dir, can_kick)) return;

    if (!game->tactical_ai) for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (game->players[team][player].off) continue;
        GamePlayer *teammate = &game->players[team][player];
        float forward = (teammate->x - carrier->x) * dir;
        float distance = sqrtf(distance_squared(carrier->x, carrier->z,
                                                teammate->x, teammate->z));
        float space;
        float score;
        if (player == game->ball_player || player == 0 || forward < 2.0f ||
            forward > 42.0f || distance < 5.0f || distance > 46.0f)
            continue;
        space = nearest_defender_distance(game, team, teammate->x, teammate->z);
        score = forward * 0.7f + space * 0.85f - distance * 0.14f;
        if (game->tactical_ai && fabsf(teammate->z - carrier->z) > 10.0f && forward > 10.0f)
            score += 4.0f; /* diagonal ball into wing/inside space */
        if (score > best_receiver_score) {
            best_receiver_score = score;
            receiver = player;
        }
    }

    if (receiver >= 0 && t > 0.25f && (pressure < 4.5f || t > 1.3f)) {
        GamePlayer *target = &game->players[team][receiver];
        float lead_x = target->x;
        float lead_z = target->z;
        float distance;
        int hand;
        float speed;
        if (game->tactical_ai && (target->x - carrier->x) * dir > 10.0f) {
            lead_x = clampf(target->x + dir * 4.5f, 4.0f, GAME_PITCH_LENGTH - 4.0f);
            lead_z = clampf(target->z + (target->z < GAME_PITCH_WIDTH * 0.5f ? -1.5f : 1.5f),
                            4.0f, GAME_PITCH_WIDTH - 4.0f);
        }
        distance = sqrtf(distance_squared(carrier->x, carrier->z, lead_x, lead_z));
        hand = distance <= 13.0f;
        speed = hand ? 8.0f + distance * 0.6f : 15.5f + distance * 0.3f;
        hurling_observe_decision(game, carrier, hand ? "handpass" : "kickpass",
                                 "CPU disposal to selected receiver", TACTICAL_OWNER_CARRIER);
        cpu_release_toward_team_player(game, team, game->ball_player, lead_x, lead_z, speed,
                                       lift_for(distance, speed, 1.1f, hand ? 1.3f : 2.1f),
                                       hand ? GAME_EVENT_HANDPASSED : GAME_EVENT_KICKED, receiver);
        return;
    }

    {
        float target_z = GAME_PITCH_WIDTH * 0.5f +
                         (carrier->z - GAME_PITCH_WIDTH * 0.5f) * 0.35f;
        float dx = target_goal_x - carrier->x;
        float dz = target_z - carrier->z;
        float length = sqrtf(dx * dx + dz * dz);
        if (length > 0.001f) {
            float now = player_speed_now(carrier);
            float step = fminf(CPU_CARRY_SPEED, fmaxf(now, 1.5f) + CARRY_ACCEL * delta_time) *
                         (carrier->stumble_time > 0.0f ? 0.90f : 1.0f) * delta_time;
            if (step > length) step = length;
            float raw_x, raw_z;
            dx /= length;
            dz /= length;
            if (game->tactical_ai) steer_past_defenders(game, team, carrier, &dx, &dz);
            if (now > 2.0f) {
                /* a running man bends his run; he does not turn on the spot */
                float turn = CARRY_TURN * delta_time;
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
            /* Preserve the existing count-then-solo action order. The carry
             * waypoint and immediate solo are one composite planner branch,
             * recorded once with both reasons visible rather than filtered. */
            if (count_steps(game, step)) {
                hurling_observe_decision(game, carrier, "carry_advance", "carry toward scoring zone",
                                         TACTICAL_OWNER_CARRIER);
                award_free(game, 1 - team, carrier->x, carrier->z, GAME_EVENT_FOUR_STEPS);
                return;
            }
            if (hands_free(carrier) && !game->ball_on_hurley && game->steps_carried >= (game->tactical_ai ? CARRY_HAND_STEPS : GAME_CARRY_STEPS - 1)) {
                start_solo(game, carrier);
                hurling_observe_decision(game, carrier, "solo",
                                         "carry toward scoring zone; balance sliotar on hurley to reset steps",
                                         TACTICAL_OWNER_CARRIER);
            } else {
                hurling_observe_decision(game, carrier, "carry_advance", "carry toward scoring zone",
                                         TACTICAL_OWNER_CARRIER);
            }
        }
    }
}

/* Could this player take a ball at chest height as he runs? */
/* Rule 4.28: a team-mate played it before it had gone 13 m. Not a free: the puck-out is cancelled and the ball is thrown
 * in on that side's own 20 m line, in front of the goal. */
static void cancel_puckout(GameState *game)
{
    int team = game->kickout_team;
    throw_in_between(game, goal_x_of(1 - team) + (team == 0 ? GAME_KICKOUT_LINE : -GAME_KICKOUT_LINE),
                     GAME_PITCH_WIDTH * 0.5f, GAME_EVENT_KICKOUT_TOUCHED);
}

static int can_catch_in_stride(const GameState *game, int team, int player, int pickup_input)
{
    const GamePlayer *m = &game->players[team][player];
    float vx = game->ball.velocity_x - m->vel_x, vz = game->ball.velocity_z - m->vel_z;
    float limit = team == game->last_release_team ? CATCH_FASTEST : 13.0f;  /* a pass to him, or a cut-out */
    if (game->restart_type == GAME_RESTART_THROW_IN) return 0;
    if (game->from_kickout && !(game->tactical_ai && team == game->last_release_team)) return 0;    /* the man it was struck to takes it in his hands */
    if (player_busy(m) || m->stumble_time > 0.0f) return 0;
    if (team == game->last_release_team && player == game->last_release_player) return 0;
    if (human_controls(game, team, player) && !pickup_input) return 0;
    return vx * vx + vz * vz <= limit * limit;
}

static void update_ball(GameState *game, float delta_time, int pickup_input)
{
    float previous_x = game->ball.x;
    float previous_z = game->ball.z;
    float previous_height = game->ball.height;
    float previous_velocity_x = game->ball.velocity_x;
    float previous_velocity_z = game->ball.velocity_z;
    float previous_velocity_y = game->ball.velocity_y;
    int was_in_flight = game->ball.in_flight;

    if (restart_walking(game)) return;      /* dead on its spot until he gets there */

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
            game->ball.spin_rate = 0.0f;
            game->last_touch_team = team;
            game->steps_carried = 0;
            game->step_time = 0.0f;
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
        game->ball.spin_rate = 0.0f;
        game->ball.x = carrier->x;
        game->ball.z = carrier->z;
        game->ball.height = 1.05f;
        return;
    }

    game->ball.spin_angle = fmodf(game->ball.spin_angle +
                                   game->ball.spin_rate * delta_time,
                                   6.28318530718f);
    game->ball.spin_rate *= am_expf(-0.35f * delta_time); /* #989 portable kernel */

    if (game->use_shared_contracts) {
        sports_sim_step_ball_flight(delta_time, GAME_BALL_GRAVITY, GAME_BALL_REST,
                                    &game->ball.x, &game->ball.height, &game->ball.z,
                                    &game->ball.velocity_x, &game->ball.velocity_y,
                                    &game->ball.velocity_z, &game->ball.curve,
                                    &game->ball.in_flight);
    } else {
    if (was_in_flight && fabsf(game->ball.curve) > 0.001f) {
        float horizontal_speed = sqrtf(
            game->ball.velocity_x * game->ball.velocity_x +
            game->ball.velocity_z * game->ball.velocity_z);
        if (horizontal_speed > 0.001f) {
            float curve_acceleration = game->ball.curve * 6.0f;
            game->ball.velocity_x +=
                -previous_velocity_z / horizontal_speed *
                curve_acceleration * delta_time;
            game->ball.velocity_z +=
                previous_velocity_x / horizontal_speed *
                curve_acceleration * delta_time;
            game->ball.curve *= fmaxf(0.0f, 1.0f - 0.35f * delta_time);
        }
    }
    game->ball.x += (previous_velocity_x + game->ball.velocity_x) *
                    0.5f * delta_time;
    game->ball.z += (previous_velocity_z + game->ball.velocity_z) *
                    0.5f * delta_time;

    if (was_in_flight) {
        float next_height = game->ball.height +
                            game->ball.velocity_y * delta_time -
                            0.5f * GAME_BALL_GRAVITY * delta_time * delta_time;
        if (next_height <= GAME_BALL_REST) {
            float discriminant = game->ball.velocity_y *
                game->ball.velocity_y +
                2.0f * GAME_BALL_GRAVITY *
                fmaxf(game->ball.height - GAME_BALL_REST, 0.0f);
            float landing_time = (game->ball.velocity_y +
                                  sqrtf(discriminant)) /
                                 GAME_BALL_GRAVITY;
            float roll_time;
            if (landing_time < 0.0f) landing_time = 0.0f;
            if (landing_time > delta_time) landing_time = delta_time;
            roll_time = delta_time - landing_time;
            {
                float drag = fmaxf(0.0f, 1.0f - 1.8f * roll_time);
                float rolling_time = roll_time * (1.0f + drag) * 0.5f;
                float acceleration_x = (game->ball.velocity_x -
                    previous_velocity_x) / delta_time;
                float acceleration_z = (game->ball.velocity_z -
                    previous_velocity_z) / delta_time;
                game->ball.x = previous_x +
                    previous_velocity_x * landing_time +
                    0.5f * acceleration_x * landing_time * landing_time +
                    game->ball.velocity_x * rolling_time;
                game->ball.z = previous_z +
                    previous_velocity_z * landing_time +
                    0.5f * acceleration_z * landing_time * landing_time +
                    game->ball.velocity_z * rolling_time;
                game->ball.velocity_x *= drag;
                game->ball.velocity_z *= drag;
            }
            game->ball.height = GAME_BALL_REST;
            game->ball.velocity_y = 0.0f;
            game->ball.in_flight = 0;
            game->ball.curve = 0.0f;
        } else {
            game->ball.height = next_height;
            game->ball.velocity_y -= GAME_BALL_GRAVITY * delta_time;
        }
    } else {
        float drag = 1.0f - 1.8f * delta_time;
        if (drag < 0.0f) drag = 0.0f;
        game->ball.velocity_x *= drag;
        game->ball.velocity_z *= drag;
    }
    }

    /* Rule 4.18 square ball: flag if an attacking player is already inside the
     * small rectangle when an open-play sliotar enters that rectangle. */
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

    /* #404 shared goal-defence: H-post/crossbar collision and live goalkeeper save. */
    if ((previous_x < GAME_PITCH_LENGTH && game->ball.x >= GAME_PITCH_LENGTH - 0.35f) ||
        (previous_x > 0.0f && game->ball.x <= 0.35f)) {
        int def_team = game->ball.x > previous_x ? 1 : 0;
        SportsGoalTarget tgt = hurling_goal_target_for(def_team);
        SportsPostHitKind post_hit = sports_collide_goal_target(
            &tgt, previous_x, previous_height, previous_z,
            &game->ball.x, &game->ball.height, &game->ball.z,
            &game->ball.velocity_x, &game->ball.velocity_y, &game->ball.velocity_z,
            GAME_BALL_REST, 0.58f);
        if (post_hit != SPORTS_POST_NONE) {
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

    if (was_in_flight && game->ball_team < 0 && fabsf(game->ball.velocity_x) > 0.5f) {
        int def_team = game->ball.velocity_x > 0.0f ? 1 : 0;
        GamePlayer *keeper = &game->players[def_team][0];
        if (!keeper->off && game->ball_team != def_team) {
            float kx = keeper->x;
            int crossed_keeper = def_team == 1 ?
                (previous_x < kx && game->ball.x >= kx) :
                (previous_x > kx && game->ball.x <= kx);
            if (crossed_keeper) {
                SportsGoalTarget tgt = hurling_goal_target_for(def_team);
                SportsGoalDefenceInput kin;
                SportsGoalDefenceDecision kdec;
                fill_keeper_defence_input(game, def_team, keeper, previous_x, previous_height,
                                          previous_z, 1, &kin);
                if (game->penalty_active) {
                    float shot_side = game->ball.z >= GAME_PITCH_WIDTH * 0.5f ? 1.0f : -1.0f;
                    kin.reflex = (shot_side == (float)game->keeper_guess) ? 0.85f : 0.15f;
                }
                gaelic_keeper_decide(&tgt, &kin, &kdec);
                if (kdec.will_intercept && kdec.shot.valid &&
                    (kdec.shot.kind == SPORTS_CROSSING_GOAL ||
                     kdec.shot.kind == SPORTS_CROSSING_GOAL_POST) &&
                    kdec.shot.crossing_y <= GAME_CROSSBAR_HEIGHT + 0.15f) {
                    int was_pen = game->penalty_active;
                    begin_action(keeper, GAME_ACT_DIVE);
                    game->penalty_active = 0;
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
                        game->steps_carried = 0;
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
        float crossing_time = delta_time * fraction;
        float crossing_height = was_in_flight ?
            previous_height + previous_velocity_y * crossing_time -
            0.5f * GAME_BALL_GRAVITY * crossing_time * crossing_time :
            previous_height +
            (game->ball.height - previous_height) * fraction;
        float goal_center = GAME_PITCH_WIDTH * 0.5f;
        int scoring_team = goal_x > GAME_PITCH_LENGTH * 0.5f ? 0 : 1;

        if (fraction >= 0.0f && fraction <= 1.0f &&
            fabsf(crossing_z - goal_center) <= GAME_GOAL_WIDTH * 0.5f &&
            (game->shootout_active || crossing_height <= 15.0f)) {
            float offset = crossing_z - goal_center;
            game->event_team = scoring_team;
            if (game->shootout_active) {
                int scored = (crossing_height <= GAME_CROSSBAR_HEIGHT &&
                              game->last_release_action != GAME_ACT_HANDPASS) ||
                             (crossing_height > GAME_CROSSBAR_HEIGHT);
                set_event(game, crossing_height > GAME_CROSSBAR_HEIGHT ?
                          GAME_EVENT_POINT : GAME_EVENT_GOAL);
                game_shootout_advance(game, scored && scoring_team == game->shootout_turn);
                return;
            }
            if (game->last_release_action == GAME_ACT_HANDPASS && game->last_release_team == scoring_team &&
                game->last_release_player >= 0) {
                /* Rules 3.1 and 4.13: a man in possession may not score with the hand, a point or a goal. */
                const GamePlayer *hand = &game->players[scoring_team][game->last_release_player];
                award_free(game, 1 - scoring_team, hand->x, hand->z, GAME_EVENT_HAND_SCORE);
                return;
            }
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
                    game->last_touch_team = 1 - scoring_team;
                    set_event(game, GAME_EVENT_PENALTY_SAVED);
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
                /* Defender put it over the end line: 65-metre free to the attackers. */
                int team = 1 - defending;
                float x = defending == 0 ? GAME_65M_LINE : GAME_PITCH_LENGTH - GAME_65M_LINE;
                float z = clampf(previous_z, 10.0f, GAME_PITCH_WIDTH - 10.0f);
                int kicker = nearest_player_of(game, team, x, z, 1);
                game->event_team = team;
                place_restart(game, team, kicker, x, z, GAME_RESTART_65M);
                set_event(game, GAME_EVENT_65M_FREE);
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
    if (was_in_flight && game->pickup_delay <= 0.0f && break_high_ball(game)) return;
    if (was_in_flight && game->pickup_delay <= 0.0f &&
        (previous_height > STRIDE_CATCH_LOW || game->ball.height > STRIDE_CATCH_LOW)) {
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
                if (member->jump_time <= 0.0f &&
                    !can_catch_in_stride(game, team, player, pickup_input)) continue;
                fraction = segment_closest_fraction(previous_x, previous_z,
                    game->ball.x, game->ball.z, member->x, member->z);
                ball_x = previous_x + (game->ball.x - previous_x) * fraction;
                ball_z = previous_z + (game->ball.z - previous_z) * fraction;
                crossing_time = delta_time * fraction;
                ball_height = was_in_flight ?
                    previous_height + previous_velocity_y * crossing_time -
                    0.5f * GAME_BALL_GRAVITY * crossing_time *
                        crossing_time :
                    previous_height +
                    (game->ball.height - previous_height) * fraction;
                distance = distance_squared(member->x, member->z,
                                            ball_x, ball_z);
                if (member->jump_time <= 0.0f) {
                    /* into the chest or the hands without leaving the ground (#1050) */
                    if (distance <= STRIDE_CATCH_RADIUS * STRIDE_CATCH_RADIUS &&
                        ball_height >= STRIDE_CATCH_LOW && ball_height <= STRIDE_CATCH_HIGH &&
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
                    if (member->leap_hurley != GAME_LEAP_HAND || up < LEAP_HANDS_UP || near > LEAP_NEAR ||
                        ball_height < 1.0f || ball_height > LEAP_TOP) continue;
                    if (3.0f - near > best_score + 0.02f) {
                        best_score = 3.0f - near;
                        best_grade = 2;
                        catcher_team = team;
                        catcher_player = player;
                        catch_tie = 0;
                        stride_catch = 0;
                    } else if (catcher_team >= 0 && team != catcher_team && 3.0f - near > best_score - 0.02f &&
                               high_ball_roll(game, team, frand01(game)) < 0.5f) {      /* dead level: either of them */
                        catcher_team = team;
                        catcher_player = player;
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
        if (catcher_team >= 0 && !stride_catch && !catch_tie && leaps_to_meet(game, catcher_team, catcher_player) &&
            leap_rival(game, catcher_team, &game->players[catcher_team][catcher_player], LEAP_NEAR * 1.5f, 1) >= 0 &&
            frand01(game) < LEAP_FUMBLE) best_grade = 1;
        if (catch_tie) catcher_team = -1;
        if (catcher_team >= 0 && game->kickout_in_progress &&
            catcher_team == game->kickout_team &&
            puckout_travel(game) < GAME_PUCKOUT_TRAVEL) {
            /* Rules 2.6 and 4.28: a team-mate cannot play a puck-out before it has gone 13 m. */
            cancel_puckout(game);
            return;
        }
        if (catcher_team >= 0 &&
            game->square_ball_team == catcher_team &&
            game_in_small_rectangle(1 - catcher_team,
                                    game->players[catcher_team][catcher_player].x,
                                    game->players[catcher_team][catcher_player].z)) {
            int def = 1 - catcher_team;
            game->square_ball_team = -1;        /* rule 4.10: a free from where he was */
            award_free(game, def, game->players[catcher_team][catcher_player].x, game->players[catcher_team][catcher_player].z,
                       GAME_EVENT_SQUARE_BALL);
            return;
        }
        if (catcher_team >= 0 && best_grade != 2 &&
            (fabsf(game->ball.velocity_y) > 4.0f || leaps_to_meet(game, catcher_team, catcher_player))) {
            /* mistimed contest on a dropping ball: it spills sideways into a scramble */
            float vx = game->ball.velocity_x, vz = game->ball.velocity_z;
            float sp = sqrtf(vx * vx + vz * vz);
            float side = best_grade == 1 ? 1.0f : -1.0f;
            if (sp < 0.5f) { vx = 1.0f; vz = 0.0f; sp = 1.0f; }
            game->ball.velocity_x = -vz / sp * 6.5f * side;
            game->ball.velocity_z = vx / sp * 6.5f * side;
            game->ball.velocity_y = 3.4f;
            if (game->ball.height < 1.2f) game->ball.height = 1.2f;
            game->ball.in_flight = 1;
            game->players[catcher_team][catcher_player].jump_time = 0.0f;
            game->contest_grade = 4;
            game->contest_time = 1.8f;
            game->last_touch_team = catcher_team;
            set_event(game, GAME_EVENT_BREAKING_BALL);
            return;
        }
        if (catcher_team >= 0) {
            GamePlayer *c = &game->players[catcher_team][catcher_player];
            game->contest_grade = best_grade;
            game->contest_time = 1.5f;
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
            game->ball.curve = 0.0f;
            game->players[catcher_team][catcher_player].jump_time = 0.0f;
            game->last_touch_team = catcher_team;
            game->steps_carried = 0;
            game->ball_on_hurley = 0;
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

    if (game->kickout_in_progress) {
        if (puckout_travel(game) >= GAME_PUCKOUT_TRAVEL) {
            game->kickout_in_progress = 0;
            game->kickout_team = -1;
        }       /* stopping short is no foul: the other side may play it, and so may the man who struck it */
    }
    if (game->restart_type == GAME_RESTART_THROW_IN && !game->ball.in_flight)
        game->restart_type = GAME_RESTART_NONE;

    if (game->pickup_delay > 0.0f) {
        game->pickup_delay -= delta_time;
        if (game->pickup_delay < 0.0f) game->pickup_delay = 0.0f;
    }

    if (game->pickup_delay == 0.0f &&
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
                if (((team == 0 && game->human_team[0] && player == game->selected_player) ||
                     (team == 1 && game->human_team[1] && player == game->team_selected[1])) &&
                    !pickup_input)
                    continue;
                if (game->kickout_in_progress && team == game->kickout_team && player != game->last_release_player &&
                    !human_controls(game, team, player)) continue;      /* computer players know to leave it */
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
            game->square_ball_team == nearest_team &&
            game_in_small_rectangle(1 - nearest_team,
                                    game->players[nearest_team][nearest_player].x,
                                    game->players[nearest_team][nearest_player].z)) {
            int def = 1 - nearest_team;
            game->square_ball_team = -1;        /* rule 4.10: a free from where he was */
            award_free(game, def, game->players[nearest_team][nearest_player].x, game->players[nearest_team][nearest_player].z,
                       GAME_EVENT_SQUARE_BALL);
            return;
        }
        if (nearest_team >= 0 && game->kickout_in_progress) {
            if (nearest_team == game->kickout_team && nearest_player != game->last_release_player) {
                cancel_puckout(game);
                return;
            }
            game->kickout_in_progress = 0;
            game->kickout_team = -1;
        }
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
            {
                int jab = picker->movement > 0.35f;
                game->pickup_time = jab ? 0.22f : PICKUP_ANIMATION_TIME;
                game->last_lift_type = jab ? 2 : 1;
            }
            begin_action(picker, GAME_ACT_PICKUP);
            game->ball.x = picker->x + picker->facing_x * 0.45f;
            game->ball.z = picker->z + picker->facing_z * 0.45f;
            game->ball.height = GAME_BALL_REST;
            game->ball.in_flight = 0;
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
    move_length = sqrtf(input.move_x * input.move_x + input.move_z * input.move_z);
    if (move_length > 1.0f) {
        input.move_x /= move_length;
        input.move_z /= move_length;
        move_length = 1.0f;
    }
    if (game->pickup_team == team && game->pickup_player == player_idx)
        move_length *= (game->last_lift_type == 2) ? 0.55f : 0.0f;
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
        float speed = (input.sprint ? SPRINT_SPEED : PLAYER_SPEED) *
                      (team_has_ball ? 0.95f : 1.0f) *
                      (!busy ? 1.0f : runs_through(controlled->action) ? 0.6f : 0.3f) *
                      stamina_scale(controlled) * role_speed_scale(game, team, player_idx);
        controlled->facing_x = input.move_x / move_length;
        controlled->facing_z = input.move_z / move_length;
        if (game->restart_pending && team_has_ball) {
            controlled->movement = 0.0f;          /* free taker: aim only */
        } else {
            float step = speed * move_length * delta_time;
            float raw_x = controlled->x + controlled->facing_x * step;
            float raw_z = controlled->z + controlled->facing_z * step;
            controlled->movement = move_length;
            controlled->x = clampf(raw_x, 1.0f, GAME_PITCH_LENGTH - 1.0f);
            controlled->z = clampf(raw_z, 1.0f, GAME_PITCH_WIDTH - 1.0f);
            tactical_observe_boundary_clamp(&controlled->tactical_observation,
                                            raw_x, raw_z, controlled->x, controlled->z);
            if (team_has_ball && count_steps(game, step)) {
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

    if (player_idx < 0 || player_idx >= GAME_TEAM_SIZE) return 0;
    controlled = &game->players[team][player_idx];
    if (controlled->off) return 0;
    busy = player_busy(controlled);
    team_has_ball = (game->ball_team == team && game->ball_player == player_idx);

    if (game->restart_pending) {
        /* Rule 4.21: a free is struck. It is not hopped on the hurley or taken in the hand, so there is no
         * tapping it and running on; that is football's. */
        input.handpass = 0;
        input.solo = 0;
        if (game->restart_type == GAME_RESTART_PENALTY) {
            input.kick_high = input.kick_long = 0;
            if (input.kick) { input.kick = 0; input.kick_low = 1; }
        }
    }

    if (team_has_ball && !busy) {
        int action = restart_kick_action(game);
        /* power > 0 comes from the 3D frontend (charge bar + aim assist);
         * power == 0 keeps the original fixed strike values. */
        int fe = input.power > 0.0f;
        float p = clampf(input.power, 0.0f, 1.0f);
        if (input.kick) {
            release_ball_team(game, team, player_idx,
                              fe ? 20.0f + 14.0f * p : 30.0f, fe ? 3.5f + 5.0f * p : 3.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe);
        } else if (input.kick_high) {
            release_ball_team(game, team, player_idx, 20.0f, 9.0f, input.curve,
                              GAME_EVENT_KICKED, action, fe);
        } else if (input.kick_low) {
            release_ball_team(game, team, player_idx,
                              game->restart_type == GAME_RESTART_PENALTY ? 27.0f : fe ? 30.0f : 34.0f,
                              game->restart_type == GAME_RESTART_PENALTY ? 0.9f : fe ? 0.8f : -1.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe);
        } else if (input.kick_long) {
            release_ball_team(game, team, player_idx, fe ? 36.0f : 38.0f, fe ? 8.0f : 7.0f,
                              input.curve, GAME_EVENT_KICKED, action, fe);
        } else if (input.handpass) {
            /* hand pass: struck with the fist / open hand, never thrown */
            release_ball_team(game, team, player_idx, 13.0f, 2.0f, 0.0f,
                              GAME_EVENT_HANDPASSED, GAME_ACT_HANDPASS, fe);
        } else if (input.solo && hands_free(controlled)) {
            start_solo(game, controlled);
        }
    } else if (!team_has_ball && !busy && !game->restart_pending) {
        int acted = 0;
        /* Hurling-only hook/block assist (#825): auto-attempt the legal hurley
         * duel when a striker winds up in range; the cooldown inside keeps it
         * from spamming. Off in STANDARD and Simulation. */
        if (game->hook_block_assist && attempt_hook_or_block(game, team, player_idx)) return 1;
        if (game->ball_team < 0 && (input.kick || input.kick_low || input.kick_long)) {
            if (game->ball.in_flight)
                acted = attempt_air_or_ground_strike(game, team, player_idx, input, 1);
            else if (game->ball.height <= 0.45f)
                acted = attempt_air_or_ground_strike(game, team, player_idx, input, 0);
        }
        if (!acted && input.tackle && controlled->tackle_cooldown <= 0.0f) {
            if (attempt_hook_or_block(game, team, player_idx)) return 1;
            if (game->ball_team == (1 - team) && game->protect_time <= 0.0f &&
                distance_squared(controlled->x, controlled->z,
                                 game->ball.x, game->ball.z) <= 2.5f * 2.5f) {
                float roll;
                GamePlayer *carrier = &game->players[1 - team][game->ball_player];
                float bx = controlled->x - carrier->x, bz = controlled->z - carrier->z;
                float bl = sqrtf(bx * bx + bz * bz);
                int call = game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                                            controlled->x, controlled->z, controlled->facing_x, controlled->facing_z);
                int heavy = carrier->action == GAME_ACT_SOLO;
                begin_action(controlled, GAME_ACT_TACKLE);
                controlled->tackle_cooldown = 0.6f;
                if (bl < 3.2f && call != GAME_TACKLE_OK) {
                    commit_foul(game, team, player_idx, game->ball_player, GAME_FOUL_TECHNICAL,
                                carrier->x, carrier->z,
                                call == GAME_TACKLE_BEHIND ? GAME_EVENT_TACKLE_BEHIND
                                                          : GAME_EVENT_TACKLE_SHOULDER);
                    return 1;
                }
                roll = frand01(game);
                if (roll < 0.20f) {          /* mistimed: foul (sometimes a cynical pull-down / trip) */
                    int foul = pick_cynical_foul(game);
                    if (foul != GAME_FOUL_TECHNICAL) begin_action(controlled, GAME_ACT_TRIP);
                    commit_foul(game, team, player_idx, game->ball_player, foul,
                                game->ball.x, game->ball.z, GAME_EVENT_FOUL_TACKLE);
                    return 1;
                }
                if (game->tactical_ai) {
                    start_duel(game, roll < (heavy ? 0.90f : 0.75f) ? GAME_DUEL_STRIP :
                               alongside(game, controlled, &game->players[1 - team][game->ball_player]) ? GAME_DUEL_SHOULDER : GAME_DUEL_RIDE, team, player_idx,
                               DUEL_TACKLE_SWING);
                } else if (roll < (heavy ? 0.90f : 0.75f)) {         /* clean flick; bonus on a heavy touch */
                    game->ball_team = team;
                    game->ball_player = player_idx;
                    game->steps_carried = 0;
                    game->ball.velocity_x = 0.0f;
                    game->ball.velocity_z = 0.0f;
                    game->ball.velocity_y = 0.0f;
                    game->last_touch_team = team;
                    set_event(game, GAME_EVENT_TACKLE);
                }
            }
        }
    }

    if (input.special && !team_has_ball && !busy && player_idx != 0 &&
        !game->restart_pending && hands_free(controlled)) {
        /* special move: reckless strike/head hit - lands on the contact frame, straight red */
        begin_action(controlled, GAME_ACT_HEAD_HIT);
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
            m->last_x = m->x;
            m->last_z = m->z;
            if (m->stumble_time > 0.0f) m->stumble_time = fmaxf(0.0f, m->stumble_time - delta_time);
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
    if (game->contest_time > 0.0f) {
        game->contest_time -= delta_time;
        if (game->contest_time <= 0.0f) game->contest_grade = 0;
    }
    update_stamina(game, home_in ? &home : NULL, away_in ? &away : NULL, delta_time);

    /* A new carrier starts with a fresh hand-carry count. */
    if (game->ball_team >= 0 && (game->ball_team != game->prev_ball_team ||
                                 game->ball_player != game->prev_ball_player)) {
        game->steps_carried = 0;
        game->step_time = 0.0f;
        game->ball_on_hurley = 0;
        game->hold_time = 0.0f;
        game->penalty_active = 0;
        /* How long this carrier means to run with it. Read from the generator without
         * advancing it, so choosing a run does not reshuffle every later roll. */
        game->carry_budget = 1.3f + 2.9f * (float)((game->rng >> 9) & 255u) / 255.0f;
    }
    game->prev_ball_team = game->ball_team;
    game->prev_ball_player = game->ball_player;
    game->assist_target = home.pass_target - 1;
    if (game->protect_time > 0.0f) game->protect_time -= delta_time;
    update_discipline(game, delta_time);
    /* specification 2.3: substitutions are made in a break in play */
    if (game->auto_subs_enabled && game->half >= 2 && !game->shootout_active && game->restart_pending) {
        game_auto_substitute_tired(game, 1, 0.45f);
        if (game->tactical_ai && !home_in) game_auto_substitute_tired(game, 0, 0.45f);     /* both benches when nobody is playing */
    }
    if (game->restart_pending && game->card_time <= 0.0f && !restart_walking(game) && game->restart_clear)
        game->restart_time += delta_time;
    if (game->restart_pending && game->card_time > 0.0f) {
        home.kick = home.kick_high = home.kick_low = home.kick_long = 0;
        home.solo = home.handpass = 0;   /* play waits while the referee shows the card */
        away.kick = away.kick_high = away.kick_low = away.kick_long = 0;
        away.solo = away.handpass = 0;
    }

    update_actions(game, delta_time);
    update_duel(game, delta_time);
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

    /* Rules 1.7 (a) and 4.1: nor may he stand there holding it. A swing already begun is let finish. */
    if (game->ball_team >= 0 && game->ball_player >= 0 && !game->ball_on_hurley && !game->restart_pending && !game->shootout_active) {
        const GamePlayer *holder = &game->players[game->ball_team][game->ball_player];
        if (holder->action == GAME_ACT_NONE || holder->action == GAME_ACT_CATCH || holder->action == GAME_ACT_PICKUP) game->hold_time += delta_time;
        if (game->hold_time > GAME_HOLD_SECONDS) {
            game->hold_time = 0.0f;
            award_free(game, 1 - game->ball_team, holder->x, holder->z, GAME_EVENT_FOUR_STEPS);
            finish_tactical_observation_tick(game, 1, "held too long: free");
            return;
        }
    } else game->hold_time = 0.0f;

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
                finish_tactical_observation_tick(game, 1,
                    "throw-in early-entry foul returned before the remaining planners");
                return;
            }
        }
    }

    if (game->restart_pending) {
        if (!staged_restart(game)) {
            if (game->restart_type == GAME_RESTART_PENALTY) enforce_penalty_positions(game);
            clear_radius(game, game->ball_team, game->ball_player, game->ball.x,
                         game->ball.z, game_restart_ring(game));
        }
    }

    if (game->restart_pending && game->ball_team >= 0 &&
        ((game->ball_team == 1 && !away_in) ||
         (game->tactical_ai && game->ball_team == 0 && !home_in) ||
         (game->shootout_active && game->ball_team == 0 && !home_in)) &&
        game->restart_time > (!staged_restart(game) ? 0.7f : game->restart_type == GAME_RESTART_KICKOUT ? 0.15f : 0.4f) &&
        (!staged_restart(game) || game->restart_wait > 0.7f) &&        /* never on the whistle */
        puckout_ready(game) &&
        !player_busy(&game->players[game->ball_team][game->ball_player])) {
        cpu_kick_in(game, game->ball_team);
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

    apply_running_inertia(game, delta_time);
    watch_the_ball_in(game);
    carry_shoves(game, delta_time);
    keep_bodies_apart(game, delta_time);
    any_pickup = home.pickup || (away_in && away.pickup);
    update_ball(game, delta_time, any_pickup);
    if (game->advantage_enabled) update_advantage(game, delta_time);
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
        case GAME_EVENT_KICKED: return "Strike";
        case GAME_EVENT_HANDPASSED: return "Hand pass";
        case GAME_EVENT_SOLOED: return "Ball balanced on hurley";
        case GAME_EVENT_FOUR_STEPS: return "Free - more than four steps in hand";
        case GAME_EVENT_POINT: return "Point!";
        case GAME_EVENT_GOAL: return "Goal!";
        case GAME_EVENT_BALL_OUT: return "Ball out - restart";
        case GAME_EVENT_TACKLE: return "Clean tackle!";
        case GAME_EVENT_SHORT_KICKOUT: return "Short puck-out - turnover";
        case GAME_EVENT_HIGH_FIELD: return "Great high field!";
        case GAME_EVENT_PICKUP: return "Hurley lift";
        case GAME_EVENT_WIDE: return "Wide - puck-out";
        case GAME_EVENT_FREE: return "Free";
        case GAME_EVENT_FOUL_TACKLE: return "Foul - free";
        case GAME_EVENT_SIDELINE: return "Sideline cut";
        case GAME_EVENT_65M_FREE: return "65m free";
        case GAME_EVENT_KICKOUT: return "Puck-out";
        case GAME_EVENT_KICKOUT_SHORT: return "Puck-out did not go 13m";
        case GAME_EVENT_KICKOUT_TOUCHED: return "Puck-out played before 13m - throw-in";
        case GAME_EVENT_PENALTY: return "PENALTY! (20m, struck from the ground)";
        case GAME_EVENT_PENALTY_SAVED: return "Penalty saved!";
        case GAME_EVENT_THROW_IN: return "Throw-in";
        case GAME_EVENT_YELLOW_CARD: return "YELLOW CARD - caution";
        case GAME_EVENT_BLACK_CARD: return "BLACK CARD - 10 minutes in the sin bin";
        case GAME_EVENT_RED_CARD: return "RED CARD - sent off!";
        case GAME_EVENT_SECOND_YELLOW: return "Second card - RED, sent off!";
        case GAME_EVENT_BLACK_PENALTY: return "BLACK CARD + PENALTY (goal chance denied)";
        case GAME_EVENT_DISSENT: return "Dissent! Free brought forward 13m";
        case GAME_EVENT_SIN_BIN_OVER: return "Sin bin over - back to 15";
        case GAME_EVENT_BREAKING_BALL: return "Broke! The high ball spills";
        case GAME_EVENT_TACKLE_BEHIND: return "Free - tackle from behind";
        case GAME_EVENT_TACKLE_SHOULDER: return "Free - over the shoulder";
        case GAME_EVENT_KEEPER_SAVE: return "Saved by the goalkeeper!";
        case GAME_EVENT_POST_HIT: return "Off the woodwork!";
        case GAME_EVENT_SQUARE_BALL: return "Free - square ball (inside small rectangle)";
        case GAME_EVENT_ADVANTAGE: return "Advantage - play on";
        case GAME_EVENT_ADVANTAGE_CALLBACK: return "No advantage - back for free";
        case GAME_EVENT_SUBSTITUTION: return "Substitution - fresh legs on";
        case GAME_EVENT_BLOOD_SUB: return "Blood sub - temporary replacement";
        case GAME_EVENT_EXTRA_TIME: return "Level after 70 - Extra Time!";
        case GAME_EVENT_SHOOTOUT: return "Still level - 65m shootout!";
        case GAME_EVENT_SHOOTOUT_WIN: return "Shootout winner decided!";
        case GAME_EVENT_HAND_SCORE: return "Free out - scored with the hand";
        case GAME_EVENT_THROW_IN_FOUL: return "Free - early entry at throw-in";
        case GAME_EVENT_HOOK: return "Hooked! Great hurley work";
        case GAME_EVENT_BLOCK_DOWN: return "Blocked down on the hurley!";
        case GAME_EVENT_AIR_BAT: return "Doubled on in mid-air!";
        case GAME_EVENT_GROUND_PULL: return "First-time ground pull!";
        default: return "";
    }
}

void game_build_render_snapshot(const GameState *sim, float alpha,
                                const GaaRenderConfig *cfg,
                                GaaWeatherMode weather,
                                float match_clock, float crowd_excite,
                                GaaRenderSnapshot *out)
{
    int t, i;
    if (!sim || !out) return;
    gaa_render_snapshot_init(out, GAA_SPORT_HURLING, alpha, weather, cfg);
    out->match_clock = match_clock;
    out->half = sim->half;
    out->home_team = sim->home_team;
    out->away_team = sim->away_team;
    for (t = 0; t < 2; t++) {
        out->team_goals[t] = sim->team_goals[t];
        out->team_points[t] = sim->team_points[t];
        out->team_two_pointers[t] = 0;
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
    out->ball.on_hurley = sim->ball_on_hurley;
    out->referee.x = sim->referee.x;
    out->referee.z = sim->referee.z;
    out->referee.facing_x = sim->referee.facing_x;
    out->referee.facing_z = sim->referee.facing_z;
    out->referee.movement = sim->referee.movement;
    out->referee.signal = sim->referee.signal;
    out->referee.signal_time = sim->referee.signal_time;
    out->referee.signal_dir = sim->referee.signal_dir;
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
    h = gaa_fnv_i32(h, game->fouls);
    h = gaa_fnv_i32(h, game->half);
    h = gaa_fnv_i32(h, (int)game->event);
    h = gaa_fnv_i32(h, game->event_team);
    h = gaa_fnv_i32(h, game->restart_pending);
    h = gaa_fnv_i32(h, game->restart_type);
    h = gaa_fnv_i32(h, game->steps_carried);
    h = gaa_fnv_i32(h, game->ball_on_hurley);
    h = gaa_fnv_i32(h, game->duel_kind);
    h = gaa_fnv_u32(h, game->rng);
    h = gaa_fnv_f32(h, game->ball.x);
    h = gaa_fnv_f32(h, game->ball.z);
    h = gaa_fnv_f32(h, game->ball.height);
    h = gaa_fnv_f32(h, game->ball.velocity_x);
    h = gaa_fnv_f32(h, game->ball.velocity_z);
    h = gaa_fnv_f32(h, game->ball.velocity_y);
    h = gaa_fnv_f32(h, game->ball.spin_angle);
    h = gaa_fnv_f32(h, game->ball.spin_rate);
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
