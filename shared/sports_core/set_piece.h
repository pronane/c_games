/* Set-piece presentation (#705).
 *
 * A puck-out, a free, a 65, a sideline, a penalty, a throw-in: each is a moment the
 * broadcast names before the ball is struck. This module owns how long that moment is
 * allowed to sit on screen and what it is called. It owns nothing else, and in
 * particular it does not decide when the ball may be played - the simulation does, and
 * presentation must never turn a picture into a rule.
 *
 * The rules:
 *   - every kind has a hold; a penalty is the longest because it is the one a viewer
 *     expects to see the taker walk up to;
 *   - `sp_progress` runs 0..1 across the hold and `sp_active` goes false at the end, so
 *     the overlay leaves by itself even if nothing ends it;
 *   - a new ceremony replaces the one on screen rather than waiting for it;
 *   - `sp_end` stops it early, which is what the game calls the moment the ball is
 *     actually struck - the ceremony is allowed to be shorter than its hold but never
 *     longer.
 */
#ifndef SET_PIECE_H
#define SET_PIECE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SP_NONE = 0,
    SP_PUCK_OUT,   /* hurling's puck-out; the gaelic games' kick-out */
    SP_FREE,
    SP_65,
    SP_SIDELINE,
    SP_PENALTY,
    SP_THROW_IN,
    SP_COUNT
} SpKind;

#define SP_TAKER_MAX 32

typedef struct {
    SpKind kind;
    int team;                 /* who takes it, -1 when unknown */
    char taker[SP_TAKER_MAX]; /* "#9 Murphy", empty when unknown */
    float t;                  /* seconds on screen */
    float hold;
    unsigned shown;           /* ceremonies presented */
    unsigned replaced;        /* ceremonies that took the screen over */
} SpCeremony;

void sp_init(SpCeremony *sp);

/* Begin a ceremony. The hold comes from the kind unless holdOverride > 0. */
void sp_begin(SpCeremony *sp, SpKind kind, int team, const char *taker);
void sp_begin_held(SpCeremony *sp, SpKind kind, int team, const char *taker, float holdOverride);

void sp_update(SpCeremony *sp, float dt);

/* The ball has been struck: the overlay leaves at once. */
void sp_end(SpCeremony *sp);

int sp_active(const SpCeremony *sp);
float sp_progress(const SpCeremony *sp);  /* 0..1 */
float sp_alpha(const SpCeremony *sp);     /* fade in and out, 0..1 */

float sp_hold_for(SpKind kind);
const char *sp_name(SpKind kind);         /* "free", "65", ... for logs */
const char *sp_title(SpKind kind);        /* "FREE", "65", ... for the screen */

#ifdef __cplusplus
}
#endif

#endif /* SET_PIECE_H */
