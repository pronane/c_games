#ifndef GAELIC_GAME_H
#define GAELIC_GAME_H

#include "gaa_rules.h"
#include "gaa_match_settings.h"
#include "gaa_presentation.h"
#include "contest_impulse.h"
#include "tactical_telemetry.h"

#define GAME_PITCH_LENGTH GAA_PITCH_LENGTH
#define GAME_PITCH_WIDTH GAA_PITCH_WIDTH
#define GAME_GOAL_WIDTH 6.5f
#define GAME_CROSSBAR_HEIGHT 2.5f
#define GAME_KICKOUT_LINE GAA_RESTART_LINE
#define GAME_KICKOUT_ARC_RADIUS GAA_CLEARANCE_RADIUS   /* players must be 13m from a kick-out / free */
#define GAME_SCORING_ARC 40.0f          /* 2025/26 rules: 40m arc (2 points, kick-outs must pass it) */
#define GAME_LARGE_RECT_DEPTH GAA_LARGE_RECT_DEPTH
#define GAME_LARGE_RECT_HALF GAA_LARGE_RECT_HALF
#define GAME_SMALL_RECT_DEPTH GAA_SMALL_RECT_DEPTH
#define GAME_SMALL_RECT_HALF GAA_SMALL_RECT_HALF
#define GAME_PENALTY_SPOT 11.0f
#define GAME_BALL_REST 0.11f            /* size-5 ball, ~22cm diameter: centre height when on ground */
#define GAME_STEP_LENGTH GAA_STEP_LENGTH           /* metres per running step */
#define GAME_CARRY_STEPS GAA_CARRY_STEPS              /* GAA Rule 4.1: steps 1-4 are legal; the 5th is overcarrying */
#define GAME_BALL_GRAVITY GAA_BALL_GRAVITY
#define GAME_TEAM_SIZE GAA_TEAM_SIZE
#define GAME_TEAM_COUNT GAA_TEAM_COUNT /* selectable county profiles, not match sides */
#define GAME_MATCH_SIDE_COUNT 2
#define GAME_MAX_SUBS GAA_MAX_SUBS
#define GAME_EXTRA_TIME_SUBS 3
#define GAME_SUB_NORMAL 0
#define GAME_SUB_BLOOD 1
#define GAME_SUB_BLACK_CARD 2
#define GAME_SHOOTOUT_KICKS 5

typedef enum GameEvent {
    GAME_EVENT_NONE,
    GAME_EVENT_KICKED,
    GAME_EVENT_HANDPASSED,
    GAME_EVENT_SOLOED,
    GAME_EVENT_BOUNCED,
    GAME_EVENT_ILLEGAL_BOUNCE,
    GAME_EVENT_FOUR_STEPS,
    GAME_EVENT_POINT,
    GAME_EVENT_GOAL,
    GAME_EVENT_BALL_OUT,
    GAME_EVENT_TACKLE,
    GAME_EVENT_SHORT_KICKOUT,
    GAME_EVENT_HIGH_FIELD,
    GAME_EVENT_PICKUP,
    GAME_EVENT_TWO_POINT,
    GAME_EVENT_WIDE,
    GAME_EVENT_FREE,
    GAME_EVENT_FOUL_TACKLE,
    GAME_EVENT_SIDELINE,
    GAME_EVENT_FORTY_FIVE,
    GAME_EVENT_KICKOUT,
    GAME_EVENT_KICKOUT_SHORT,
    GAME_EVENT_KICKOUT_TOUCHED,
    GAME_EVENT_PENALTY,
    GAME_EVENT_PENALTY_SAVED,
    GAME_EVENT_THROW_IN,
    GAME_EVENT_SOLO_AND_GO,
    GAME_EVENT_THREE_V_THREE,
    /* --- v3: discipline and marks --- */
    GAME_EVENT_YELLOW_CARD,
    GAME_EVENT_BLACK_CARD,
    GAME_EVENT_RED_CARD,
    GAME_EVENT_SECOND_YELLOW,
    GAME_EVENT_BLACK_PENALTY,     /* cynical foul denied a goal chance: black + penalty */
    GAME_EVENT_ADVANCED_MARK,
    GAME_EVENT_KICKOUT_MARK,
    GAME_EVENT_DISSENT,           /* free brought forward 50m */
    GAME_EVENT_BACK_PASS,
    GAME_EVENT_SIN_BIN_OVER,
    GAME_EVENT_BREAKING_BALL, /* high catch spilled: a scramble */
    GAME_EVENT_TACKLE_BEHIND,   /* free: tackle came from behind */
    GAME_EVENT_TACKLE_SHOULDER, /* free: tackle came over the shoulder */
    GAME_EVENT_SQUARE_BALL,     /* GAA Rule 4.18: attacker inside small rectangle before ball */
    GAME_EVENT_KEEPER_SAVE,     /* goalkeeper saved / parried an open-play shot */
    GAME_EVENT_POST_HIT,        /* ball struck upright post or crossbar */
    GAME_EVENT_SHOULDER_BARGE,  /* legal shoulder contact jarred ball loose / stumbled */
    GAME_EVENT_ADVANTAGE,       /* referee playing advantage after a foul */
    GAME_EVENT_ADVANTAGE_CALLBACK, /* advantage did not accrue; called back for free */
    GAME_EVENT_SUBSTITUTION,    /* tactical or black-card bench substitution */
    GAME_EVENT_BLOOD_SUB,       /* temporary blood/concussion replacement */
    GAME_EVENT_EXTRA_TIME,      /* level after 70 min: 2x10 min extra time */
    GAME_EVENT_SHOOTOUT,        /* still level after extra time: 11m penalty shootout */
    GAME_EVENT_SHOOTOUT_WIN,    /* shootout winner decided */
    GAME_EVENT_THROW_IN_FOUL,   /* early entry across 45m throw-in zone */
    GAME_EVENT_HAND_GOAL,       /* Rule 4.13: put in the net from the hand, free out */
    GAME_EVENT_MARK_EXPIRED,    /* Rule 4.16: more than 15 s over a mark, free the other way */
    GAME_EVENT_KICK_BLOCKED,    /* a defender got his hands to the kick as it left the boot; event_team is his */
    GAME_EVENT_TOO_CLOSE,       /* he had not gone back from the free and it hit him: brought forward 50m */
    GAME_EVENT_PALMED,          /* up at the posts, one hand to it, open or a fist: turned at goal without being caught */
    GAME_EVENT_GROUND_HAND,     /* Rule 4.5: a hand on the ball on the ground, free to the other side */
    GAME_EVENT_PUSHED,          /* Rules 5.5, 5.8: pushed, or held with the arms, as he bent over the ball: free to him */
    GAME_EVENT_OVERHELD,        /* Rule 4.1: hemmed in, and held it longer than four steps would take: free against him */
    GAME_EVENT_PUNCHED,         /* a high ball in a crowd: a fist to it, on, back or to the side */
    GAME_EVENT_PALMED_DOWN,     /* or the palm, down to a man in space */
    GAME_EVENT_COUNT
} GameEvent;

/* Colour of the step ring around the carrier's feet. */
typedef enum GameStepRing {
    GAME_RING_NONE = 0,
    GAME_RING_NORMAL,    /* steps 1 and 2 */
    GAME_RING_ORANGE,    /* step 3 */
    GAME_RING_RED        /* step 4 (last legal step before 5th-step overcarry) */
} GameStepRing;

/* GAA-1102: how the tackler goes in. */
typedef enum GameTackleStyle {
    GAME_TACKLE_HAND = 0,   /* near hand in to knock the ball out */
    GAME_TACKLE_CHARGE      /* running alongside: fair shoulder to shoulder */
} GameTackleStyle;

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
    GAME_ACT_KICK,          /* drop punt in play (running kick)          */
    GAME_ACT_FREE_KICK,     /* deliberate drop punt: frees, 45s, sideline */
    GAME_ACT_KICKOUT,       /* goalkeeper kick-out                        */
    GAME_ACT_GROUND_KICK,   /* penalty: struck off the ground             */
    GAME_ACT_HANDPASS,
    GAME_ACT_SOLO,
    GAME_ACT_BOUNCE,
    GAME_ACT_PICKUP,
    GAME_ACT_TACKLE,
    GAME_ACT_DIVE,
    GAME_ACT_CATCH,
    GAME_ACT_HOOK,          /* special move: swinging punch - straight red   */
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
    GAME_RESTART_FORTY_FIVE,
    GAME_RESTART_PENALTY,
    GAME_RESTART_THROW_IN
} GameRestart;

typedef enum GameSignal {
    GAME_SIGNAL_NONE, GAME_SIGNAL_FREE, GAME_SIGNAL_POINT, GAME_SIGNAL_TWO_POINT,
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
    int bounce;
    int tackle;
    float curve;
    int sprint;
    float power;            /* 0..1 kick power (charge) */
    int special;            /* hook / head hit on the carrier (straight red!) */
    int pass_target;        /* v3.2 pass assist: teammate index + 1 (0 = engine picks) */
    int jockey;             /* v3.4: hold to shadow the carrier, goal-side, without sprinting in */
    int kickout_plan;       /* 0 keep, 1 short, 2 long middle, 3 wing */
    int press_height;       /* 0 keep, 1 drop off, 2 zonal, 3 press up on a kick-out */
    int kick_type;          /* 0 default, 1 driven low pass, 2 lobbed chip pass */
    int one_two;            /* trigger give-and-go overlap run after releasing */
    int shield;             /* hold while carrying to shield the ball from frontal tackles */
    int push_off;           /* with the ball: the free hand to a man running beside him */
    int stop_turn;          /* with the ball: stop dead, let him go by, and turn back */
    int punch;              /* a high ball: 1 punched the way the stick points, 2 palmed down to a man in space */
    int tactical_shape;     /* #601: 0 keep, 1 balanced, 2 zonal_12, 3 high_press */
} GameInput;

typedef enum GameTacticalShape {
    GAME_TACTIC_TRADITIONAL = 0,
    GAME_TACTIC_ZONAL_12 = 1,
    GAME_TACTIC_HIGH_PRESS = 2
} GameTacticalShape;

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
    float tackle_cooldown;
    int tackle_style;       /* GameTackleStyle of the current GAME_ACT_TACKLE */
    int tackle_due;         /* the swing has not landed: 1 fair approach, 2 going in from behind */
    int dive_at;            /* GAME_ACT_DIVE by an outfield man: at the kick of this opponent, counted from 1 */
    int dive_step;          /* and he steps across and gets down to it, rather than going full length */
    int pass_to;            /* the team-mate, counted from 1, a computer player's hand-pass is for */
    int pass_up;            /* and it is put up for him to palm in at the far post, not into his chest */
    float palm_time;        /* s since he palmed it at goal, counted down from GAME_PALM_FOLLOWS */
    int hand_off;           /* GAME_ACT_KICK: the opponent, counted from 1, he is holding off with his free hand */
    int comes_down;         /* knocked off balance in the air: he lands on his back */
    float bowled_time;      /* s left of being bent over and off his feet: hit as he picked the ball up */
    float push_time;        /* s into holding a man off with his free hand; <0 until he can again */
    int push_with;          /* that man, counted from 1 */
    int up_for;             /* a high ball: 0 to catch it, 1 to punch it, 2 to palm it down */
    float punch_x, punch_z; /* the way he was told to punch it */
    float punch_time;       /* s since he got his hand to it, counted down from GAME_PUNCH_FOLLOWS */
    int punch_down;         /* it was the palm, down to a man */
    float stop_time;        /* s into stopping dead and turning back to lose a man; <0 until he can try it again */
    float stop_in_x, stop_in_z;     /* the way he was running, */
    float stop_out_x, stop_out_z;   /* and the way he comes out of it */
    float stop_at_x, stop_at_z;     /* where he pulls up */
    float sold_time;        /* s left of running on past a man who has stopped */
    int shoulder_with;      /* shoulder to shoulder with this opponent, counted from 1 */
    int shoulder_due;       /* he is the one going in, and it has not landed */
    int shoulder_end;       /* ShoulderEnd, counted from 1: how it will finish, once they have pushed */
    float shoulder_press;   /* s they are still pushing */
    float shoulder_time;    /* s left of it; <0 until he can go in with another */
    float held_time;        /* s a carrier is still held up by the men round him */
    float shove_x, shove_z; /* m/s a contest is still pushing him, dying away */
    /* --- v3 discipline --- */
    int yellow, black;      /* cards received */
    int off;                /* 0 on the pitch, 1 sin bin, 2 sent off */
    float sin_bin;          /* real seconds left in the sin bin */
    int fouls_committed;
    float stamina;          /* v3.4: 0..1, drained by sprinting */
    float stumble_time;     /* recovery window after a heavy legal shoulder contact */
    int shielding;          /* 1 while shielding possession with body */
    float give_and_go_time; /* >0 while bursting into space on a 1-2 overlap run */
    float dart_x, dart_z;   /* where his run off the ball is going */
    float dart_time;        /* >0 seconds left of it; <0 until he is ready for another */
    /* #1050: how fast the player really moved last tick (m/s), so that a catch, pickup, kick
     * or hand-pass carries on from it instead of stopping him dead. */
    float last_x, last_z;
    float vel_x, vel_z;
    float run_vx, run_vz;      /* velocity the inertia pass set, before positions round it */
    int ai_intent;          /* GameAiIntent: traceable tactical reason */
    const char *ai_reason;  /* human-readable intent description */
    /* #1007 observation only: excluded from hashes; reads only guard observation writes. */
    TacticalPlayerObservation tactical_observation;
} GamePlayer;

typedef struct GaelicRoleProfile {
    float speed_scale;
    float kick_power_scale;
    float catch_bonus;
    float tackle_reach_scale;
} GaelicRoleProfile;

typedef struct GaelicCountyProfile {
    float speed_scale;
    float kick_power_scale;
    float stamina_drain_scale;
} GaelicCountyProfile;

typedef enum GameAiIntent {
    GAME_AI_NONE = 0,
    GAME_AI_HOLD_RESTART,
    GAME_AI_KICKOUT_ARC_CLEAR,
    GAME_AI_KICKOUT_RECEIVER,
    GAME_AI_KICKOUT_PRESS,
    GAME_AI_CONTEST_LOOSE,
    GAME_AI_PRESS_CARRIER,
    GAME_AI_MARK_GOALSIDE,
    GAME_AI_SUPPORT_CLOSE,
    GAME_AI_SUPPORT_DEEP,
    GAME_AI_FORMATION,
    GAME_AI_CARRY_SOLO_OR_BOUNCE,
    GAME_AI_CARRY_ADVANCE,
    GAME_AI_CARRY_HOLD_HALF,
    GAME_AI_SHOOT,
    GAME_AI_HANDPASS,
    GAME_AI_KICKPASS
} GameAiIntent;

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
    int in_flight;
    float tumble;   /* #694: orientation, radians; 0 for the round ball, which is
                     * all Gaelic has ever been - the oval rules never fire for
                     * it, so this stays 0 and the flight is bit-for-bit the same */
} GameBall;

typedef struct GameState {
    GamePlayer players[GAME_MATCH_SIDE_COUNT][GAME_TEAM_SIZE];
    int selected_player;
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
    int last_was_bounce;
    int last_touch_team;
    int restart_pending;
    int kickout_in_progress;
    int kickout_team;
    int pickup_team;
    int pickup_player;
    int pickup_running;     /* he runs on to it with nobody on him and chips it up into his hands without breaking stride */
    int last_release_team;
    int last_release_player;
    int points;
    int goals;
    int fouls;
    GameEvent event;
    GameBall ball;
    /* --- 2025/26 rules additions --- */
    int team_two_pointers[2];
    int restart_type;       /* GameRestart while restart_pending */
    float restart_time;     /* seconds since the taker has had the ball and the area was clear */
    int restart_walk_team, restart_walk_player;     /* who is on his way to take it (#1052); team -1 = nobody */
    float restart_walk_facing;                      /* which way he will face, +1 or -1 along the pitch */
    float restart_wait;     /* seconds since the whistle */
    int restart_clear;      /* 1 once everyone else is far enough away */
    int too_close;          /* the opponent who has not gone back from this free, counted from 1 */
    float too_close_call;   /* s until the whistle, once the kick has come off him */
    int kick_clean;         /* kicked, and no team-mate has touched it since: eligible for 2 pts (Rule 3.1) */
    float kick_origin_x, kick_origin_z;
    int kick_no_two;        /* 45s are worth one point */
    int cross_to;           /* put across for this man, counted from 1, to palm in */
    int kick_touched;       /* somebody got a hand to it on the way: no mark, though it may still be worth two */
    int release_by_hand;    /* played away with the hand and not touched since: no goal (Rule 4.13) */
    int set_play_taker;     /* he may not play it again until somebody else has (Rule 4.21); -1 nobody */
    float cross_z[2];       /* where each side's ball carrier last crossed halfway (Rule 4.35) */
    int prev_ball_team, prev_ball_player;
    float protect_time;     /* solo & go: 4m protection */
    int penalty_active, keeper_guess;
    int half;
    int event_team;         /* team the last event favours */
    unsigned int rng;
    float three_v_three_time;
    int enforce_three_v_three;  /* set by the match frontend (off in unit tests) */
    GameOfficial referee;
    /* --- v3: cards, marks, dissent --- */
    int card_type, card_team, card_player, card_second_yellow;  /* card being shown */
    float card_time;        /* referee showing a card: play held until 0 */
    float sin_bin_seconds;  /* real seconds a black card lasts (600 = 10 min) */
    float dissent_chance;   /* per foul free; 0 in unit tests */
    int last_foul_type;     /* GameFoul */
    int from_kickout;       /* ball in flight straight from a kick-out */
    int mark_play_on;       /* free came from a mark: may play on (solo & go) */
    int cards_given[2][4];  /* per team, per GameCard */
    /* --- v3.2 gameplay assists (set by the 3D frontend; off in unit tests) --- */
    int ai_support;         /* AI support runs for the carrier + goal-side marking */
    int assist_target;      /* this frame's pass-assist receiver, -1 none */
    /* --- v3.4: mark clock, kick-out plan, high-ball grade, stamina is per player --- */
    float mark_clock;       /* seconds left to play on from a mark (15) */
    int kickout_plan;       /* 1 short, 2 long, 3 wing */
    int press_height;       /* 0 drop, 1 zonal, 2 press */
    int contest_grade;      /* 0 none, 1 early, 2 perfect, 3 late, 4 break */
    float contest_time;
    /* Solo-rhythm helper: toe-tap or bounce on step 4. Off until toggled (T). */
    int solo_rhythm;
    /* CPU defender closing from behind: 0 not chosen, 1 dive in, 2 get in front. */
    int cpu_tackle_plan;
    /* #825 difficulty: per-team CPU scaling (reaction, tackle commit, error,
     * pressing budget, stamina drain). Identity = today's behaviour; rules and
     * physics never read this. */
    GaaDifficultyTuning cpu_tuning[2];
    /* #825 assist profile: which player aids are active. STANDARD = today's
     * startup defaults exactly. */
    GaaAssistProfile assist_profile;
    /* GAA Rule 4.18 square ball tracker: attacking team flagged when ball entered, -1 none. */
    int square_ball_team;
    int square_ball_set_play;
    unsigned square_ball_men;   /* attackers who were in the small rectangle too early, one bit a man */
    /* #310 migration rollback switch: 1 = shared/sports_core contracts, 0 = legacy inline path. */
    int use_shared_contracts;
    /* #584 / #585 FIFA-25 feel, symmetrical input & tactical modes (0 off in deterministic baseline). */
    int team_selected[2];
    int human_team[2];
    int pass_assist_mode;       /* 0 = Assisted, 1 = Semi, 2 = Manual */
    int use_role_profiles;      /* 1 = per-role attribute table active */
    int two_v_two_throw_in;     /* 1 = 2v2 midfield throw-in contest */
    int keeper_sweeper;         /* 1 = keeper sweeps loose balls inside 20 m */
    int shoulder_barge;         /* 1 = legal shoulder barge & stumble physics */
    /* #781 S4: contest impulses from shared/sports_core/contest_impulse.c.
     * Off in the deterministic baseline, like every other physics slice: the
     * solver suggests, and only this flag lets it change what a player does. */
    int contest_physics;        /* 1 = barge/bump strength from the shared solver */
    SportsContestParams contest_params[3]; /* indexed by SportsContestKind */
    /* #585/#586 referee advantage window & penalty keeper rush state (0 off in baseline) */
    int advantage_enabled;      /* 1 = technical fouls play advantage before whistle */
    int advantage_team;         /* -1 none, 0/1 team currently playing advantage */
    float advantage_time;       /* countdown seconds remaining in advantage window */
    float advantage_x, advantage_z; /* spot of original foul for call-back free */
    int advantage_foul;         /* GameFoul held during advantage */
    int penalty_keeper_rush;    /* 1 = penalty keeper is rushing off the line */
    /* #602 substitutions, extra time (2x10 min), 11m shootout & throw-in early entry */
    int subs_used[2];
    int blood_subs_used[2];
    int blood_sub_active[2][GAME_TEAM_SIZE];
    int sub_generation[2][GAME_TEAM_SIZE];
    int auto_subs_enabled;
    int throw_in_enforce;
    int throw_in_active;
    int throw_in_men[2][2];     /* who contests it, and who waits on the sideline */
    int extra_time_enabled;
    int shootout_active;
    int shootout_round;
    int shootout_turn;
    int shootout_score[2];
    int shootout_kicks[2];
    int shootout_winner;
    /* #601 FRC 2025 tactical AI: off (0) by default in deterministic baseline traces */
    int tactical_ai;
    int tactical_shape[2];  /* GameTacticalShape per team */
    float team_possession_time[2];
    float tick_seconds;     /* length of the tick being stepped */
    float carry_budget;     /* #1050: seconds the CPU carrier wants to run with this ball */
    int counter_on;         /* won off the other side in open play, and they are not back yet: go at them */
    int poss_team;          /* the side that last had it in open play; -1 since a restart */
    float poss_time;        /* seconds they have had it */
    int kickout_to;         /* computer kick-outs: the man it is meant for; 0 not chosen */
    float arc_time;         /* seconds this attack has been worked around the scoring arc; 0 not at it */
    float arc_drive;        /* seconds left of a run at the gap */
    float arc_look;         /* seconds left that the man out behind takes to look up, while the rest get their breath */
    float arc_looked;       /* arc_time when somebody last did; below zero if nobody has */
    int arc_had;            /* 1 + the man of arc_team who last had it in this spell */
    int arc_team;
    int arc_side;           /* +1 / -1: the way round the arc the ball is going (towards +z / -z) */
    float scramble_time;    /* seconds left of a fight for a ball on the ground; 0 none */
    int scramble_team;      /* the side that had it, or got there first */
    int scramble_held;      /* 1 + the man of scramble_team who went down with it and has it in his arms, off the grass; 0 it is on the ground */
    int ground_hand_team, ground_hand_player;       /* who last put a hand on it there */
    int scramble_shield;    /* 1 + the man of scramble_team bent over a ball on the grass, his back to them, to get his toe under it; 0 nobody yet */
    int scramble_rival;     /* 1 + the man at his back, 0 nobody */
    float scramble_roll;    /* 1 + how it is going to end, settled just before it does; 0 not yet */
    int scramble_pushed;    /* and that is with the man at his back pushing him, or both arms round him */
    int touched_by;         /* 1 + the man (team * 15 + number) who has it and has soloed or bounced it since he got it */
    int ball_bounced;       /* since somebody last had it: 1 it has bounced, 2 and come up clear of the grass */
    int scramble_winner;    /* once it is over: 1 + the side that comes up with it, 0 nobody */
    float team_tackle_time[2];
    int team_tackle_plan[2];
    int cpu_wides[2];
    /* #603 wind simulation (0 off in deterministic baseline traces) & scorer stats */
    int wind_enabled;
    float wind_x, wind_z;
    int player_goals[2][GAME_TEAM_SIZE];
    int player_points[2][GAME_TEAM_SIZE];
    int player_two_pointers[2][GAME_TEAM_SIZE];
    /* Notification only; ball flight is already authoritative in game state. */
    void (*on_release)(const struct GameState *game, int team, int player, int action, void *user);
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

/* #781 S4: loads contest parameters from the `key = value` data format. Returns
 * the number of keys applied, or -1 leaving the parameters untouched. */
int game_set_contest_params_from_text(GameState *game, const char *text);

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
int game_is_level(const GameState *game);
void game_set_action_timing(int action, float contact, float duration);
void game_apply_canonical_action_timing(void);
float game_action_duration(int action);
float game_action_contact(int action);
GaelicRoleProfile game_role_profile(int player_index);
GaelicCountyProfile game_county_profile(int county_index);
/* One man in four kicks with his left. */
int game_left_footed(int player_index);
/* Is this a free (or a mark) near enough to be kicked at the posts, and how long a computer player takes over it. */
int game_free_at_posts(const GameState *game);
float game_free_wait(const GameState *game);
int game_carrier_steps(const GameState *game);
int game_step_ring(const GameState *game);
int game_solo_rhythm_due(const GameState *game);
/* #825: apply an assist profile (player aids only - rules and physics
 * unchanged) and apply a whole GaaMatchSettings (both games read the same
 * struct: difficulty + assists). */
void game_apply_assist_profile(GameState *game, GaaAssistProfile profile);
void game_apply_match_settings(GameState *game, const GaaMatchSettings *settings);
int game_tackle_call(float cx, float cz, float fx, float fz,
                     float tx, float tz, float tfx, float tfz);
float game_distance_to_goal(int team, float x, float z);
/* A shot on its way at `team`'s goal, under the bar and between the posts: when it reaches the goalkeeper and where.
 * It only looks ahead; the drawing uses it to have him move before the ball is there. */
int game_shot_at_keeper(const GameState *game, int team, float *time, float *at_z, float *at_height);
/* The defender in the way of this man's kick, near enough to go down and block it, or -1. */
int game_kick_blocker(const GameState *game, int kicking_team, int kicker);
/* Will he get it? Settled by the kick itself, so the drawing can have his hands there in time. */
int game_kick_is_blocked(const GameState *game, int kicking_team, int kicker, int blocker);
/* A man beside the kick who has thrown himself full length at it (-1: nobody), where his hands go, and whether he gets it. */
int game_kick_stretcher(const GameState *game, int kicking_team, int kicker);
void game_stretch_point(const GameState *game, int kicking_team, int kicker, float *x, float *z);
int game_stretch_gets_it(const GameState *game, int kicking_team, int kicker, int blocker);
/* How far in front of the kicker's boot his palms meet it: at arm's length, not off his body. */
/* The opponent standing in too close at a free that is being kicked, or -1. */
int game_stands_in(const GameState *game);
/* A free at the posts: the opponent, or -1, who is in the line of it with his arms up, the full 13 m away. */
int game_in_the_line(const GameState *game);
/* A man in the air in front of the posts with the ball coming to him off one of his own: he palms it at goal rather than
 * catch it. The drawing asks too, so that one hand goes up for it and not two. */
#define GAME_PUNCH_FOLLOWS 0.55f
#define GAME_PUSH_LASTS 0.46f
#define GAME_PUSH_LANDS 0.15f
#define GAME_PALM_FOLLOWS 0.45f
int game_palms(const GameState *game, int team, int player);
/* Some men turn it in with an open palm and some punch it with a closed fist: each has his own way. */
int game_punches(int player);
/* Rule 1.2: a ball on the ground is played with anything but the hands, except by a goalkeeper in his own small rectangle.
 * (A man who falls with it may also knock it away with his hand: scramble_held.) */
int game_hand_on_ground_ball_allowed(const GameState *game, int team, int player);
float game_block_ahead(const GameState *game, int kicking_team, int kicker, int blocker);
int game_in_small_rectangle(int defending_team, float x, float z);
void game_set_teams(GameState *game, int home_team, int away_team, int starting_player);
void game_select_player(GameState *game, int player_index);
void game_select_next_player(GameState *game, int direction);
void game_select_nearest_player(GameState *game);
void game_update(GameState *game, GameInput input, float delta_time);
void game_update_two(GameState *game, const GameInput *home_in,
                     const GameInput *away_in, float delta_time);
int game_step_fixed(GameState *game, const GameInput *home_in,
                    const GameInput *away_in, float frame_dt, float *accumulator);
/* #781: the shared ball model's parameters. Gaelic ships the set that
 * reproduces its previous flight exactly; a data file can override it. */
struct SportsBallParams;
const struct SportsBallParams *game_ball_params(void);
int game_set_ball_params_from_text(const char *text);

const char *game_event_text(GameEvent event);
int game_players_on(const GameState *game, int team);
void game_force_foul(GameState *game, int off_team, int off_idx, int foul);  /* scripted scenes */
int game_goal_chance_zone(int attacking_team, float x, float z);
typedef enum GameRadarMode {
    GAME_RADAR_FULL = 0,
    GAME_RADAR_ATTACKING = 1,
    GAME_RADAR_OFF = 2
} GameRadarMode;

const char *game_team_name(int team_index);
const char *game_player_role(int player_index);
const char *game_ai_intent_name(GameAiIntent intent);
int game_radar_point(float x, float z, int attacking_team, int mode, float *u, float *v);
void game_build_render_snapshot(const GameState *sim, float alpha,
                                const GaaRenderConfig *cfg,
                                GaaWeatherMode weather,
                                float match_clock, float crowd_excite,
                                GaaRenderSnapshot *out);
typedef struct GameSpacingTelemetry {
    int players_within_5m_of_ball;
    int players_within_10m_of_ball;
    float mean_nearest_neighbour_m;
    float team_longitudinal_spread_m[2];
    float team_lateral_spread_m[2];
} GameSpacingTelemetry;

void game_set_wind(GameState *game, float wind_x, float wind_z);
void game_measure_spacing(const GameState *game, GameSpacingTelemetry *out);
/* Side taking the pending restart, also while its taker is still on his way to the ball; -1 if none. */
int game_restart_team(const GameState *game);
/* Running speed that still lets a player stop on a spot `distance` metres away. */
/* The hooter has gone: must the kick in the air or the free already given still be played out? */
int game_play_to_finish(const GameState *game);
float game_arrive_speed(const GameState *game, float speed, float distance);
uint32_t game_state_hash(const GameState *game);
/* #948 ownership guard: expose ai_handled / busy for tactical adapter single-writer checks.
 * The marker starts an adapter-owned composite; legacy planners set their own marks internally. */
int game_ai_handled(const GameState *game, int team, int player);
void game_mark_ai_handled(GameState *game, int team, int player);
int game_player_is_busy(const GamePlayer *p);

#endif
