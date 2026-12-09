#ifndef SHARED_SPORTS_CORE_CONTEST_IMPULSE_H
#define SHARED_SPORTS_CORE_CONTEST_IMPULSE_H

/*
 * Contest impulses for the games that share sports_core (#781 S4).
 *
 * The ball model says where the ball goes. This says what happens when two
 * bodies arrive at it together, or when one arrives at the other. It is not a
 * rigid-body solver and it does not replace one: no contact manifold, no
 * constraint iteration, no ragdoll. It answers one question, for one pair, for
 * one instant — given two bodies that are already touching and how fast they are
 * closing, what velocity change does each take away, and how badly is the loser
 * disturbed?
 *
 * THE RULE THIS KEEPS
 *
 * The solver never decides whether a contest is legal. It has no notion of a
 * foul, a card, shielding as a rule, or possession. The rules engine decides
 * *whether* contact happens and *whether* it is an offence; this turns "it
 * happened" into "this is how hard". The engine reads the suggestion, applies
 * what it wants, and ignores the rest — which is also why nothing here can put
 * the rules engine out of authority.
 *
 * Pure C99: no engine types, no allocation, no globals, no randomness. Given the
 * same inputs it returns bit-identical outputs, so a replay is a function of the
 * inputs alone.
 *
 * Units: metres, seconds, m/s, kg, newtons. Y is up, but a contest is solved on
 * the ground plane: the normal is horizontal and any vertical component of the
 * approach is dropped, because both games resolve players in 2D.
 *
 * THE MODEL - order of operations. This is the specification; a second
 * implementation must follow it in this order.
 *
 *   1. Closing speed along the contact normal. `normal` points from the other
 *      body to this one, so this body moving toward the other has a negative
 *      normal velocity:
 *          vn      = (self.vx - other.vx)*nx + (self.vz - other.vz)*nz
 *          closing = -vn
 *      If closing <= params.min_closing_speed there is no impulse: bodies that
 *      are merely leaning on each other are not a contest.
 *
 *   2. Apparent mass. Bracing does not add force, it changes how much of the
 *      contact a body takes: a braced player is harder to move, and the cost is
 *      paid by whoever ran into them. So bracing multiplies mass, it does not
 *      scale the impulse, and the apparent mass is used on both sides of the
 *      exchange - in j below and in the velocity change in step 5:
 *          m_eff = clamp(mass, 1, 500) * (1 + clamp(brace, 0, 1) * brace_mass_gain)
 *
 *   3. Normal impulse, equal and opposite, along +normal on this body:
 *          j = (1 + restitution) * closing / (1/m_eff_self + 1/m_eff_other)
 *          j = min(j, max_impulse)
 *      With restitution 0 the pair leaves with zero relative normal velocity;
 *      with restitution 1 it separates exactly as fast as it closed. The clamp
 *      exists because an unclamped impulse on two 80 kg bodies closing at 10 m/s
 *      is a 900 kg*m/s hit, which is a car crash, not a shoulder.
 *
 *   4. Tangential impulse, capped by Coulomb friction. The tangential slip that
 *      would be cancelled outright is
 *          vt      = relative velocity minus its normal component
 *          j_t_need= |vt| / (1/m_eff_self + 1/m_eff_other)
 *          j_t     = min(j_t_need, friction * j)
 *      If the cap bites, the contact slides and `slipped` is set - that is the
 *      "foot gave way" case the animation layer wants to tell apart from a hit
 *      that was taken cleanly.
 *
 *   5. Velocity change, against the apparent masses:
 *          dv_self  = (j*n + j_t*t_hat) / m_eff_self
 *          dv_other = -(j*n + j_t*t_hat) / m_eff_other
 *      With brace 0, m_eff is the real mass and the pair's momentum is conserved
 *      exactly. With bracing it is not, and that is the point: the missing share
 *      is the ground reaction a braced player leans into. Dividing by the true
 *      mass instead would conserve momentum and make bracing *increase* the knock
 *      on the braced player, which is backwards.
 *      `t_hat` is the unit vector along the tangential relative velocity; if it
 *      is degenerate (no tangential motion) the tangential term is zero.
 *
 *   6. Disturbance. How much this body should be knocked about, 0..1:
 *          stumble = clamp(|dv_self| / params.stumble_speed_ref, 0, 1)
 *      A caller multiplies its own window of consequence by this - a stumble
 *      timer, a slow-down, a lost step - rather than inventing a constant.
 *
 * The result is a suggestion: velocity deltas in m/s, the impulse magnitude in
 * kg*m/s for audio and animation, and the stumbled/slipped flags. Applying them
 * is the caller's business, and so is the decay.
 */

#include <stddef.h>
#include <stdint.h>

#define SPORTS_CONTEST_MODEL_VERSION 1u

typedef enum SportsContestKind {
    SPORTS_CONTEST_HIGH_BALL = 0, /* two players arriving under a dropping ball */
    SPORTS_CONTEST_SHOULDER = 1,  /* shoulder-to-shoulder on the ground          */
    SPORTS_CONTEST_TACKLE = 2     /* a closing tackle, front or side             */
} SportsContestKind;

typedef struct SportsContestParams {
    float restitution;      /* separation speed as a fraction of closing speed */
    float friction;         /* tangential impulse cap, as a fraction of j      */
    float brace_mass_gain;  /* apparent-mass multiplier at full brace          */
    float min_closing_speed;/* below this the pair is touching, not contesting */
    float max_impulse;      /* kg*m/s cap                                      */
    float stumble_speed_ref;/* m/s of velocity change that counts as a full stumble */
    float default_mass_kg;  /* used when a body reports mass_kg = 0            */
} SportsContestParams;

/* One body in the contest. `brace` is 0 for a player caught open and 1 for one
 * shielding the ball or braced for the hit; `mass_kg` is 0 for "use the
 * parameters' default", which is how a caller that has no per-player mass gets
 * the shipped behaviour. */
typedef struct SportsContestBody {
    float vx, vz;
    float mass_kg;
    float brace;
} SportsContestBody;

typedef struct SportsContestState {
    SportsContestKind kind;
    SportsContestBody self;   /* the body the deltas are reported for          */
    SportsContestBody other;
    float normal_x, normal_z; /* unit normal from `other` toward `self`        */
} SportsContestState;

typedef struct SportsContestResult {
    int contacted;        /* 1 when an impulse was applied                 */
    int slipped;          /* 1 when the friction cap bit (feet gave way)    */
    float dv_self_x, dv_self_z;   /* velocity change for `self`, m/s      */
    float dv_other_x, dv_other_z; /* velocity change for `other`, m/s     */
    float normal_impulse; /* kg*m/s along the normal, for audio/animation   */
    float closing_speed;  /* m/s the pair closed at, before the exchange    */
    float stumble;        /* 0..1 disturbance for `self`                    */
} SportsContestResult;

/* Shipped parameters per kind, tuned so that a shoulder at a normal closing
 * speed (~4 m/s) moves each player about 1.5 m/s and a full sprint shoulder
 * (~7 m/s) is near the top of the stumble range. A caller overrides any field
 * it likes; nothing here is compiled into the maths. */
SportsContestParams sports_contest_params(SportsContestKind kind);

/* The one call. Writes a zeroed result and returns 0 when the pair is not
 * closing fast enough, when either mass is unusable, or when the normal is not
 * a usable unit vector; returns 1 when an impulse was applied. Never writes NaN. */
int sports_contest_solve(const SportsContestParams *params, const SportsContestState *state,
                         SportsContestResult *out);

/* Data-driven parameters (issue #781 requirement 6), same `key = value` format
 * and the same strictness as the ball loader: unknown keys are an error so a
 * typo cannot silently leave a default in place. One file per game, with a
 * section per kind:
 *   [high_ball] / [shoulder] / [tackle]
 *   restitution friction brace_mass_gain min_closing_speed max_impulse
 *   stumble_speed_ref default_mass_kg
 * `out` is indexed by SportsContestKind and must hold three entries; a kind with
 * no section keeps whatever was there, so start from the shipped defaults.
 * Returns the number of keys applied, or -1 on a malformed line, unknown key,
 * unknown section or non-finite value. Only written on success. */
int sports_contest_params_parse(SportsContestParams out[3], const char *text);

#endif
