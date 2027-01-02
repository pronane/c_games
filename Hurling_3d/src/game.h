#ifndef HURLING_GAME_H
#define HURLING_GAME_H

#include "gaa_rules.h"
#include "gaa_match_settings.h"
#include "gaa_presentation.h"
#include "tactical_telemetry.h"

#define GAME_PITCH_LENGTH GAA_PITCH_LENGTH
#define GAME_PITCH_WIDTH GAA_PITCH_WIDTH
#define GAME_GOAL_WIDTH 6.5f         /* Official Guide Part 2, hurling specification 1 */
#define GAME_CROSSBAR_HEIGHT 2.5f
#define GAME_KICKOUT_LINE GAA_RESTART_LINE
#define GAME_PUCKOUT_SPOT 4.0f      /* m from the end line, inside the 4.5 m small rectangle */
#define GAME_KICKOUT_ARC_RADIUS GAA_CLEARANCE_RADIUS
#define GAME_FREE_RADIUS 20.0f        /* m everyone stays from a free or a 65 (rule 2.4) */
#define GAME_PUCKOUT_TRAVEL 13.0f     /* m a puck-out goes before a team-mate may play it (rule 2.6) */
#define GAME_DISSENT_ADVANCE 30.0f    /* m (rule 6.4, from 28 March 2026; it was 13) */
#define GAME_HOLD_SECONDS 3.0f        /* rule 1.7 (a), 4.1: held in the hand no longer than four steps take. The guide gives no seconds */
#define GAME_EXTRA_TIME_SUBS 3        /* specification 2.3 (ii) */
#define GAME_65M_LINE 65.0f
#define GAME_LARGE_RECT_DEPTH GAA_LARGE_RECT_DEPTH
#define GAME_LARGE_RECT_HALF GAA_LARGE_RECT_HALF
#define GAME_PENALTY_SPOT 20.0f
#define GAME_BALL_REST 0.0365f          /* regulation sliotar diameter is about 7.3 cm */
#define GAME_STEP_LENGTH GAA_STEP_LENGTH           /* metres per running step */
#define GAME_CARRY_STEPS GAA_CARRY_STEPS              /* a player must play the sliotar before taking a fifth step */
#define GAME_BALL_GRAVITY GAA_BALL_GRAVITY
#define GAME_TEAM_SIZE GAA_TEAM_SIZE
#define GAME_TEAM_COUNT GAA_TEAM_COUNT /* selectable county profiles, not match sides */
#define GAME_MATCH_SIDE_COUNT 2
#define GAME_MAX_SUBS GAA_MAX_SUBS
#define GAME_SUB_NORMAL 0
#define GAME_SUB_BLOOD 1
#define GAME_SUB_BLACK_CARD 2
#define GAME_SHOOTOUT_KICKS 5

typedef enum GameEvent {
    GAME_EVENT_NONE,
    GAME_EVENT_KICKED,
    GAME_EVENT_HANDPASSED,
    GAME_EVENT_SOLOED,
    GAME_EVENT_FOUR_STEPS,
    GAME_EVENT_POINT,
    GAME_EVENT_GOAL,
    GAME_EVENT_BALL_OUT,
    GAME_EVENT_TACKLE,
    GAME_EVENT_SHORT_KICKOUT,
    GAME_EVENT_HIGH_FIELD,
    GAME_EVENT_PICKUP,
    GAME_EVENT_WIDE,
    GAME_EVENT_FREE,
    GAME_EVENT_FOUL_TACKLE,
    GAME_EVENT_SIDELINE,
    GAME_EVENT_65M_FREE,
    GAME_EVENT_KICKOUT,
    GAME_EVENT_KICKOUT_SHORT,
    GAME_EVENT_KICKOUT_TOUCHED,
    GAME_EVENT_PENALTY,
    GAME_EVENT_PENALTY_SAVED,
    GAME_EVENT_THROW_IN,
    GAME_EVENT_SOLO_AND_GO,       /* unused: football's rule. Kept so the later numbers do not move */
    /* --- v3: discipline and marks --- */
    GAME_EVENT_YELLOW_CARD,
    GAME_EVENT_BLACK_CARD,
    GAME_EVENT_RED_CARD,
    GAME_EVENT_SECOND_YELLOW,
    GAME_EVENT_BLACK_PENALTY,     /* cynical foul denied a goal chance: black + penalty */
    GAME_EVENT_KICKOUT_MARK,      /* unused: hurling has no mark. Kept so the later numbers do not move */
    GAME_EVENT_DISSENT,           /* free brought forward 13m */
    GAME_EVENT_SIN_BIN_OVER,
    GAME_EVENT_BREAKING_BALL, /* high catch spilled: a scramble */
    GAME_EVENT_TACKLE_BEHIND,   /* free: tackle came from behind */
    GAME_EVENT_TACKLE_SHOULDER, /* free: tackle came over the shoulder */
    GAME_EVENT_KEEPER_SAVE,     /* goalkeeper open-play save / block */
    GAME_EVENT_POST_HIT,        /* sliotar struck goalpost or crossbar */
    GAME_EVENT_SQUARE_BALL,     /* attacking player in small rectangle before ball in open play */
    GAME_EVENT_ADVANTAGE,       /* referee playing advantage after technical foul */
    GAME_EVENT_ADVANTAGE_CALLBACK, /* advantage yielded no gain: free brought back */
    GAME_EVENT_SUBSTITUTION,    /* tactical or black-card bench substitution */
    GAME_EVENT_BLOOD_SUB,       /* temporary blood/concussion replacement */
    GAME_EVENT_EXTRA_TIME,      /* level after 70 min: 2x10 min extra time */
    GAME_EVENT_SHOOTOUT,        /* still level after extra time: 65m shootout */
    GAME_EVENT_SHOOTOUT_WIN,    /* shootout winner decided */
    GAME_EVENT_THROW_IN_FOUL,   /* early entry across 45m throw-in zone */
    GAME_EVENT_HOOK,            /* #595 legal hurley-on-hurley hook */
    GAME_EVENT_BLOCK_DOWN,      /* #595 legal hurley block-down on strike/shot */
    GAME_EVENT_AIR_BAT,         /* #595 mid-air bat / double on airborne sliotar */
    GAME_EVENT_GROUND_PULL,     /* #595 first-time pull along the turf */
    GAME_EVENT_HAND_SCORE,      /* rule 4.13: in possession and scored with the hand: free out */
    GAME_EVENT_COUNT
} GameEvent;

/* Colour of the step ring around the carrier's feet. */
typedef enum GameStepRing {
    GAME_RING_NONE = 0,
    GAME_RING_NORMAL,    /* steps 1 and 2 */
    GAME_RING_ORANGE,    /* step 3 */
    GAME_RING_RED        /* step 4: final legal hand-carry step */
} GameStepRing;

typedef enum GameDuel {
    GAME_DUEL_NONE = 0,
    GAME_DUEL_HOOK,         /* from behind, on the striker's hurley */
    GAME_DUEL_BLOCK,        /* from in front, as he strikes */
    GAME_DUEL_BLOCK_BALL,   /* on a low ball already struck */
    GAME_DUEL_STRIP,        /* flicks the ball away from the carrier */
    GAME_DUEL_RIDE,         /* the carrier keeps it but is knocked off his stride */
    GAME_DUEL_AIR,          /* a first-time strike on a ball in the air: the hurley has to meet it */
    GAME_DUEL_GROUND,       /* and on one on the ground */
    GAME_DUEL_SHOULDER      /* shoulder to shoulder, alongside the carrier: legal, and he keeps the ball if he keeps his feet */
} GameDuel;

/* Where a tackle comes from, relative to the carrier. */
typedef enum GameTackleCall {
    GAME_TACKLE_OK = 0,
    GAME_TACKLE_BEHIND,
    GAME_TACKLE_SHOULDER
} GameTackleCall;

/* Timed player actions: the renderer plays the matching clip and the ball is
 * released on the clip's contact frame (see game_set_action_timing). */
typedef enum GameAction {
    GAME_ACT_NONE,
    GAME_ACT_KICK,          /* hurley strike in play                      */
    GAME_ACT_FREE_KICK,     /* strike for a free or sideline cut           */
    GAME_ACT_KICKOUT,       /* goalkeeper puck-out                         */
    GAME_ACT_GROUND_KICK,   /* penalty: struck off the ground             */
    GAME_ACT_HANDPASS,
    GAME_ACT_SOLO,
    GAME_ACT_PICKUP,
    GAME_ACT_TACKLE,
    GAME_ACT_DIVE,
    GAME_ACT_CATCH,
    GAME_ACT_HOOK,          /* legal hurley hook (or special punch foul)    */
    GAME_ACT_BLOCK,         /* #595 legal hurley block-down                 */
    GAME_ACT_HEAD_HIT,      /* special move: head butt - straight red        */
    GAME_ACT_TRIP,          /* cynical trip / pull-down (black card)         */
    GAME_ACT_FALL,          /* fouled player knocked to the ground           */
    GAME_ACT_COUNT
} GameAction;

typedef enum GameRestart {
    GAME_RESTART_NONE,
    GAME_RESTART_KICKOUT,
    GAME_RESTART_FREE,
    GAME_RESTART_SIDELINE,
    GAME_RESTART_65M,
    GAME_RESTART_PENALTY,
    GAME_RESTART_THROW_IN
} GameRestart;

typedef enum GameSignal {
    GAME_SIGNAL_NONE, GAME_SIGNAL_FREE, GAME_SIGNAL_POINT,
    GAME_SIGNAL_GOAL, GAME_SIGNAL_WIDE, GAME_SIGNAL_THROW, GAME_SIGNAL_CARD,
    GAME_SIGNAL_MARK
} GameSignal;

typedef enum GameCard { GAME_CARD_NONE, GAME_CARD_YELLOW, GAME_CARD_BLACK, GAME_CARD_RED } GameCard;

typedef enum GameFoul {
    GAME_FOUL_NONE,
    GAME_FOUL_TECHNICAL,    /* hold / push / mistimed tackle: free (3rd = yellow) */
    GAME_FOUL_PULL_DOWN,    /* cynical (rule 5.41): black card                   */
    GAME_FOUL_TRIP,         /* cynical (rule 5.41): black card                   */
    GAME_FOUL_STRIKE        /* hook / head hit: red card, sent off                */
} GameFoul;

typedef struct GameInput {
    float move_x;
    float move_z;
    int kick;
    int kick_high;
    int kick_low;
    int kick_long;
    int high_field;
    int pickup;
    int handpass;
    int solo;
    int tackle;
    float curve;
    int sprint;
    float power;            /* 0..1 kick power (charge) */
    int special;            /* hook / head hit on the carrier (straight red!) */
    int pass_target;        /* v3.2 pass assist: teammate index + 1 (0 = engine picks) */
    int jockey;             /* v3.4: hold to shadow the carrier, goal-side, without sprinting in */
    int kickout_plan;       /* 0 keep, 1 short, 2 long middle, 3 wing */
    int press_height;       /* 0 keep, 1 drop off, 2 zonal, 3 press up on a kick-out */
    int tactical_shape;     /* #596: 0 keep, 1 traditional, 2 sweeper, 3 press */
} GameInput;

typedef enum GameTacticalShape {
    GAME_TACTIC_TRADITIONAL = 0,
    GAME_TACTIC_SWEEPER = 1,
    GAME_TACTIC_PRESS = 2
} GameTacticalShape;

/* A man goes up for a high ball with his free hand to catch it, or with the hurley to break it before the other man can. */
typedef enum GameLeap { GAME_LEAP_HAND = 0, GAME_LEAP_HURLEY, GAME_LEAP_SPENT } GameLeap;

typedef struct GamePlayer {
    float x;
    float z;
    float facing_x;
    float facing_z;
    float movement;
    float jump_time;
    int action;             /* GameAction */
    float action_time;
    int action_released;
    float release_dx, release_dz, release_speed, release_lift, release_curve;
    int release_event;
    int pass_to;            /* 1 + the team-mate a computer player is striking to, 0 for none: he looks again as he strikes */
    float tackle_cooldown;
    /* --- v3 discipline --- */
    int yellow, black;      /* cards received */
    int off;                /* 0 on the pitch, 1 sin bin, 2 sent off */
    float sin_bin;          /* real seconds left in the sin bin */
    int fouls_committed;
    int charges;            /* rule 5.11: into the back or over the shoulder; the second is a caution */
    float stamina;          /* v3.4: 0..1, drained by sprinting */
    /* #1050: how fast the player really moved last tick (m/s), so that a catch, pickup, kick
     * or hand-pass carries on from it instead of stopping him dead. */
    float last_x, last_z;
    float vel_x, vel_z;
    float run_vx, run_vz;      /* velocity the inertia pass set, before positions round it */
    float stumble_time;     /* rides a tackle: off his stride for this long */
    int shouldering;        /* the tackle he is making is a shoulder, not a swing of the hurley */
    float bump_x, bump_z;   /* which way the last knock sent him, while stumble_time runs; length 1 for a shoulder, less for a flick */
    int leap_hurley;        /* GameLeap: how he went up for a high ball */
    /* #1007 observation only: excluded from hashes; reads only guard observation writes. */
    TacticalPlayerObservation tactical_observation;
} GamePlayer;

typedef struct GameOfficial {
    float x, z, facing_x, facing_z, movement;
    int signal;             /* GameSignal */
    float signal_time;
    float signal_dir;       /* +1 / -1 direction of a free */
} GameOfficial;

typedef struct GameBall {
    float x;
    float z;
    float height;
    float velocity_x;
    float velocity_z;
    float velocity_y;
    float curve;
    float spin_angle;       /* visual seam rotation, radians; simulation-owned */
    float spin_rate;        /* angular velocity driving visible seam rotation */
    int in_flight;
} GameBall;

typedef struct HurlingRoleProfile {
    float speed_scale;
    float strike_power_scale;
    float catch_reach_bonus;
    float tackle_reach_scale;
} HurlingRoleProfile;

typedef struct HurlingCountyProfile {
    float speed_scale;
    float strike_power_scale;
    float stamina_drain_scale;
} HurlingCountyProfile;

typedef struct GameState {
    GamePlayer players[GAME_MATCH_SIDE_COUNT][GAME_TEAM_SIZE];
    int selected_player;
    int team_selected[2];   /* selected player per team for 2-human local play */
    int human_team[2];      /* 1 when team is human-controlled in game_update_two */
    int home_team;
    int away_team;
    int ball_team;
    int ball_player;
    int team_goals[2];
    int team_points[2];
    float player_x;
    float player_z;
    float facing_x;
    float facing_z;
    float step_time;
    float event_time;
    float pickup_delay;
    float cpu_possession_time;
    float cpu_tackle_time;
    float pickup_time;
    int steps_carried;
    int has_ball;
    int last_touch_team;
    int restart_pending;
    int kickout_in_progress;
    int kickout_team;
    int pickup_team;
    int pickup_player;
    int last_release_team;
    int last_release_player;
    int last_release_action;
    int ball_on_hurley;
    /* A tackle, hook or block in progress: decided when the defender swings, settled when his hurley arrives. */
    int duel_kind;          /* GameDuel; 0 when there is none */
    int duel_team;
    int duel_player;
    float duel_time;        /* s until the hurleys meet */
    int points;
    int goals;
    int fouls;
    GameEvent event;
    GameBall ball;
    /* --- 2025/26 rules additions --- */
    int restart_type;       /* GameRestart while restart_pending */
    float restart_time;     /* seconds since the taker has had the ball and the area was clear */
    int restart_walk_team, restart_walk_player;     /* who is on his way to take it (#1052); team -1 = nobody */
    float restart_walk_facing;                      /* which way he will face, +1 or -1 along the pitch */
    float restart_wait;     /* seconds since the whistle */
    int restart_clear;      /* 1 once everyone else is far enough away */
    int prev_ball_team, prev_ball_player;
    float protect_time;     /* solo & go: 4m protection */
    int penalty_active, keeper_guess;
    int half;
    int event_team;         /* team the last event favours */
    unsigned int rng;
    GameOfficial referee;
    /* --- v3: cards, marks, dissent --- */
    int card_type, card_team, card_player, card_second_yellow;  /* card being shown */
    float card_time;        /* referee showing a card: play held until 0 */
    float sin_bin_seconds;  /* real seconds a black card lasts (600 = 10 min) */
    float dissent_chance;   /* per foul free; 0 in unit tests */
    int last_foul_type;     /* GameFoul */
    int from_kickout;       /* ball in flight straight from a kick-out */
    int cards_given[2][4];  /* per team, per GameCard */
    /* --- v3.2 gameplay assists (set by the 3D frontend; off in unit tests) --- */
    int ai_support;         /* AI support runs for the carrier + goal-side marking */
    int learned_passing;    /* one bit a team: computer players choose a pass by what it was worth in our own matches (pass_choice.h); off = the rules */
    int assist_target;      /* this frame's pass-assist receiver, -1 none */
    /* --- v3.4: mark clock, kick-out plan, high-ball grade, stamina is per player --- */
    int kickout_plan;       /* 1 short, 2 long, 3 wing */
    int press_height;       /* 0 drop, 1 zonal, 2 press */
    int contest_grade;      /* 0 none, 1 early, 2 perfect, 3 late, 4 break */
    float contest_time;
    /* CPU defender closing from behind: 0 not chosen, 1 dive in, 2 get in front. */
    int cpu_tackle_plan;
    /* #825 difficulty: per-team CPU scaling (reaction, tackle commit, error,
     * pressing budget, stamina drain). Identity = today's behaviour; rules and
     * physics never read this. */
    GaaDifficultyTuning cpu_tuning[2];
    /* #825 assist profile: which player aids are active. STANDARD = today's
     * startup defaults exactly. */
    GaaAssistProfile assist_profile;
    /* Hurling-only assist (#825): auto-attempt the legal hurley hook/block
     * duel when a striker winds up in range. Off in STANDARD and Simulation. */
    int hook_block_assist;
    /* #404/#310 rollback switch: 1 = shared/sports_core contracts, 0 = legacy inline path. */
    int use_shared_contracts;
    /* County/role attribute scaling (off in default unit tests, on in match mode). */
    int use_role_profiles;
    /* 0 = Assisted, 1 = Semi, 2 = Manual (synced with frontend). */
    int pass_assist_mode;
    /* Referee advantage rule (Rule 6.2/6.3): off by default in legacy tests, on in match mode. */
    int advantage_enabled;
    int advantage_team;
    float advantage_time;
    float advantage_x;
    float advantage_z;
    int advantage_foul;
    /* Rule 4.18 square ball: attacking team already inside small rectangle when ball entered. */
    int square_ball_team;
    int square_ball_set_play;
    /* #597 substitutions, extra time (2x10 min), 65m shootout & throw-in early entry */
    int subs_used[2];
    int blood_subs_used[2];
    int blood_sub_active[2][GAME_TEAM_SIZE];
    int sub_generation[2][GAME_TEAM_SIZE];
    int auto_subs_enabled;
    int throw_in_enforce;
    int throw_in_active;
    int throw_in_man[2];    /* who contests it, one from each side */
    float hold_time;        /* s the ball has been in the carrier's hand (rule 1.7 (a)) */
    int line_free;          /* a free from the middle of the 20 m line for a technical foul in the large rectangle (2.4 (c)) */
    int extra_time_enabled;
    int shootout_active;
    int shootout_round;
    int shootout_turn;
    int shootout_score[2];
    int shootout_kicks[2];
    int shootout_winner;
    /* #596 inter-county tactical AI: off (0) by default in unit tests */
    int tactical_ai;
    int tactical_shape[2];  /* GameTacticalShape per team */
    float team_possession_time[2];
    float tick_seconds;     /* length of the tick being stepped */
    int puckout_plan;       /* the keeper's settled choice (0 none yet) and where it goes */
    float puckout_x, puckout_z;
    int puckout_men[2];     /* the two he calls for it */
    int toss_side;          /* first-half throw-in leans towards team 1 (+1) or team 0 (-1) */
    float puckout_mix;      /* 0..1, settled at each puck-out: short, wing or long */
    float carry_budget;     /* #1050: seconds the CPU carrier wants to run with this ball */
    float team_tackle_time[2];
    int team_tackle_plan[2];
    int cpu_wides[2];
    int last_lift_type;     /* #595: 0 none, 1 roll lift, 2 jab lift */
    int player_goals[2][GAME_TEAM_SIZE];
    int player_points[2][GAME_TEAM_SIZE];
    void (*on_release)(struct GameState *game, int team, int player, int action, void *user);
    void *user;
    /* #822 fixed-step diagnostics. Not part of game_state_hash. See shared/sports_core/FIXED_STEP.md. */
    int sim_paused;
    int sim_dropped_steps;
    int sim_last_dropped_steps;
    float sim_dropped_seconds;
    /* #1007 observation-only clock/A-B switch; excluded from game_state_hash. */
    unsigned int tactical_tick;
    int tactical_observations_enabled;
} GameState;

HurlingRoleProfile game_role_profile(int player_index);
HurlingCountyProfile game_county_profile(int county_index);
void game_init(GameState *game);
void game_set_tactical_observations_enabled(GameState *game, int enabled);
void game_set_tactical_shape(GameState *game, int team, int shape);
const char *game_tactical_shape_name(int shape);
void game_start_half(GameState *game, int half);
void game_start_extra_time(GameState *game, int et_period);
void game_start_shootout(GameState *game);
int game_shootout_advance(GameState *game, int scored);
int game_substitute(GameState *game, int team, int player_idx, int sub_type);
int game_auto_substitute_tired(GameState *game, int team, float stamina_threshold);
int game_total_score(const GameState *game, int team);
/* #825: apply an assist profile (player aids only - rules and physics
 * unchanged) and apply a whole GaaMatchSettings (both games read the same
 * struct: difficulty + assists). */
void game_apply_assist_profile(GameState *game, GaaAssistProfile profile);
void game_apply_match_settings(GameState *game, const GaaMatchSettings *settings);
int game_is_level(const GameState *game);
void game_set_action_timing(int action, float contact, float duration);
float game_action_duration(int action);
float game_action_contact(int action);
int game_carrier_steps(const GameState *game);
int game_step_ring(const GameState *game);
int game_tackle_call(float cx, float cz, float fx, float fz,
                     float tx, float tz, float tfx, float tfz);
float game_distance_to_goal(int team, float x, float z);
void game_set_teams(GameState *game, int home_team, int away_team, int starting_player);
void game_select_player(GameState *game, int player_index);
void game_select_next_player(GameState *game, int direction);
void game_select_nearest_player(GameState *game);
void game_update(GameState *game, GameInput input, float delta_time);
void game_update_two(GameState *game, const GameInput *home_in,
                     const GameInput *away_in, float delta_time);
int game_step_fixed(GameState *game, const GameInput *home_in,
                    const GameInput *away_in, float frame_dt, float *accumulator);
const char *game_event_text(GameEvent event);
int game_players_on(const GameState *game, int team);
void game_force_foul(GameState *game, int off_team, int off_idx, int foul);  /* scripted scenes */
int game_goal_chance_zone(int attacking_team, float x, float z);
int game_in_small_rectangle(int defending_team, float x, float z);
const char *game_team_name(int team_index);
const char *game_player_role(int player_index);
void game_build_render_snapshot(const GameState *sim, float alpha,
                                const GaaRenderConfig *cfg,
                                GaaWeatherMode weather,
                                float match_clock, float crowd_excite,
                                GaaRenderSnapshot *out);
/* Side taking the pending restart, also while its taker is still on his way to the ball; -1 if none. */
int game_restart_team(const GameState *game);
int game_swing_stopped(const GamePlayer *player);       /* hooked or blocked before he struck it */
float game_restart_ring(const GameState *game);      /* m everyone stays from the ball at this restart */
/* Running speed that still lets a player stop on a spot `distance` metres away. */
float game_arrive_speed(const GameState *game, float speed, float distance);
uint32_t game_state_hash(const GameState *game);

#endif
