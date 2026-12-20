/* intent_core.h - shared, portable team decision / intent layer (#782).
 *
 * A deterministic, engine-free intent generator for field-sport team play:
 * role/formation awareness, support runs, pressing triggers, defensive
 * cover, transition responses and anti-swarm spacing.  The core outputs
 * high-level per-player intents (move-to / support / press / mark-space /
 * cover / chase-loose / hold) that a motion system or player controller
 * consumes; it never touches rendering or game-engine types.
 *
 * Sport-specific tuning (formations, roles, pitch shape, thresholds) lives
 * in plain data packs - see formations_gaelic.h and formations_aussie.h -
 * as an ai_sport_profile struct.  The core itself contains no GAA or AFL
 * law knowledge.
 *
 * Determinism: fixed-step, stable iteration order (team 0 then team 1,
 * index order), no randomness inside the generator (seeded jitter only via
 * ai_state.rng for optional symmetric tie-breaks, drawn in stable order),
 * and ai_hash() quantises to 1e-3 before hashing so intent streams compare
 * byte-exact across platforms and compilers (same scheme as the #788
 * family hash hardening, PR #956).
 *
 * Testable in isolation: include this header, fill an ai_state, call
 * ai_step().  The bundled test harness simulates the resulting intents.
 */
#ifndef ARENA_INTENT_CORE_H
#define ARENA_INTENT_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AI_MAX_TEAMS 2
#define AI_MAX_PLAYERS 24 /* per team: covers AFL 18 + interchange headroom */

/* ---- roles (sport-neutral classes; packs map slots onto these) ---- */
typedef enum {
    AI_ROLE_GK = 0,   /* goalkeeper / last line */
    AI_ROLE_DEF = 1,
    AI_ROLE_MID = 2,
    AI_ROLE_FWD = 3
} ai_role;

/* ---- intent kinds ---- */
typedef enum {
    AI_INTENT_HOLD = 0,      /* keep station near the formation anchor */
    AI_INTENT_MOVE_TO = 1,   /* move to a specific target */
    AI_INTENT_SUPPORT = 2,   /* offer a support option near the ball */
    AI_INTENT_PRESS = 3,     /* close down the ball carrier */
    AI_INTENT_MARK_SPACE = 4, /* occupy open space away from congestion */
    AI_INTENT_COVER = 5,     /* defensive cover between ball and own goal */
    AI_INTENT_CHASE_LOOSE = 6 /* contest a loose ball */
} ai_intent_kind;

typedef struct {
    ai_intent_kind kind;
    double tx, ty;   /* world target (same frame as positions) */
    double urgency;  /* 0..1 hint for the motion layer */
} ai_intent;

typedef struct {
    double x, y;
    double vx, vy;
    ai_role role;
    int slot;          /* formation slot index (0..n_slots-1) */
} ai_player;

typedef struct {
    double x, y;
    double vx, vy;
    int owner_team;    /* -1 = loose */
    int owner_player;  /* slot index of the carrier, -1 if loose */
} ai_ball;

/* ---- sport data pack ---- */
typedef struct {
    const char *name;
    int n_slots;                 /* players per team on the field */
    const double *anchors;       /* n_slots*2: x,y anchor per slot, world frame */
    const ai_role *roles;        /* n_slots role classes */
    double pitch_w, pitch_l;     /* world frame: x in [-w/2, w/2], y in [-l/2, l/2];
                                    own goal defends -y, attacks +y after ai_flip() */
    int goals_at_positive_y;     /* team 0 attacks +y when 1 (flipped per team) */
    double press_radius;         /* defenders this close to the carrier press */
    double support_radius;       /* ball distance within which a teammate supports */
    int support_count;           /* designated supporters when in possession */
    double spacing_radius;       /* anti-swarm: teammates closer than this spread */
    double ball_follow;          /* 0..1: how far the shape shifts toward the ball */
    double vmax;                 /* informational: intent targets stay reachable */
} ai_sport_profile;

typedef struct {
    const ai_sport_profile *profile;
    ai_ball ball;
    ai_player teams[AI_MAX_TEAMS][AI_MAX_PLAYERS];
    int n_teams;
    uint64_t tick;
    uint64_t rng;                /* seeded jitter state (stable draw order) */
} ai_state;

typedef struct {
    ai_intent intents[AI_MAX_TEAMS][AI_MAX_PLAYERS];
} ai_intent_frame;

/* ---- deterministic helpers ---- */
static inline uint64_t ai_sfmt64(uint64_t x) { /* splitmix64: stable across compilers */
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

static inline long ai_q(double v) { return (long)(v * 1000.0 + (v < 0 ? -0.5 : 0.5)); }

static inline uint64_t ai_hash_update(uint64_t h, long v) {
    return ai_sfmt64(h ^ (uint64_t)(v + 0x100000000LL));
}

/* Hash one intent frame (quantised 1e-3).  Stable team/player order. */
static inline uint64_t ai_hash_frame(uint64_t h, const ai_intent_frame *f,
                                     const ai_state *st) {
    int t, i;
    h = ai_hash_update(h, (long)st->tick);
    for (t = 0; t < st->n_teams; t++) {
        for (i = 0; i < st->profile->n_slots; i++) {
            const ai_intent *in = &f->intents[t][i];
            h = ai_hash_update(h, (long)in->kind);
            h = ai_hash_update(h, ai_q(in->tx));
            h = ai_hash_update(h, ai_q(in->ty));
            h = ai_hash_update(h, ai_q(in->urgency));
        }
    }
    return h;
}

/* ---- geometry ---- */
#if defined(_MSC_VER) && !defined(__clang__)
#include <math.h>
#define ai_sqrt sqrt
#else
#define ai_sqrt __builtin_sqrt
#endif
static inline double ai_dist2(double ax, double ay, double bx, double by) {
    double dx = ax - bx, dy = ay - by;
    return ai_sqrt(dx * dx + dy * dy);
}

/* Attack direction on +y for team 0 per pack; team 1 mirrored. */
static inline double ai_attack_dir(const ai_state *st, int team) {
    int p = st->profile->goals_at_positive_y;
    return (team == 0) ? (p ? 1.0 : -1.0) : (p ? -1.0 : 1.0);
}

static inline void ai_anchor(const ai_state *st, int team, int slot,
                             double *ax, double *ay) {
    const ai_sport_profile *p = st->profile;
    double x = p->anchors[slot * 2], y = p->anchors[slot * 2 + 1];
    /* team 1 mirrors across the pitch centre */
    if (team != 0) { x = -x; y = -y; }
    *ax = x; *ay = y;
}

/* Small deterministic jitter in [-1, 1] (stable draw order per call site). */
static inline double ai_jitter(ai_state *st) {
    st->rng = ai_sfmt64(st->rng);
    return ((double)(st->rng >> 11) / 9007199254740992.0) * 2.0 - 1.0;
}

/* ---- the generator ----
 * Fills one intent frame from the current state.  Pure function of the
 * state (the rng state advances deterministically in stable order).
 */
static inline void ai_step(ai_state *st, ai_intent_frame *out) {
    const ai_sport_profile *p = st->profile;
    int n = p->n_slots;
    int t, i;
    double bx = st->ball.x, by = st->ball.y;
    int poss = st->ball.owner_team;

    for (t = 0; t < st->n_teams; t++) {
        double dir = ai_attack_dir(st, t);
        int defending = (poss != -1 && poss != t);
        int attacking = (poss == t);
        /* ball influence on the shape: shift anchors toward the ball */
        double follow = p->ball_follow;

        for (i = 0; i < n; i++) {
            ai_player *pl = &st->teams[t][i];
            ai_intent *in = &out->intents[t][i];
            double ax, ay, dxb;
            int is_carrier = (poss == t && st->ball.owner_player == i);
            ai_anchor(st, t, i, &ax, &ay);
            ax += (bx - ax) * follow;
            ay += (by - ay) * follow;
            dxb = ai_dist2(pl->x, pl->y, bx, by);

            if (poss == -1) {
                /* loose ball: the nearest few per team contest it */
                int nearest = 0; int j;
                for (j = 0; j < n; j++) {
                    if (ai_dist2(st->teams[t][j].x, st->teams[t][j].y, bx, by) < dxb)
                        nearest++;
                }
                if (nearest < 2) {
                    in->kind = AI_INTENT_CHASE_LOOSE;
                    in->tx = bx; in->ty = by;
                    in->urgency = 1.0;
                    continue;
                }
                in->kind = AI_INTENT_HOLD;
                in->tx = ax; in->ty = ay;
                in->urgency = 0.3;
                continue;
            }

            if (attacking && is_carrier) {
                /* carrier: advance toward the opponent goal */
                in->kind = AI_INTENT_MOVE_TO;
                in->tx = bx * 0.5;
                in->ty = dir * p->pitch_l * 0.45;
                in->urgency = 0.8;
                continue;
            }

            if (attacking) {
                /* support runs: the support_count teammates nearest the
                 * ball offer options; the rest hold shape with spacing */
                int rank = 0; int j;
                for (j = 0; j < n; j++) {
                    if (j != i &&
                        ai_dist2(st->teams[t][j].x, st->teams[t][j].y, bx, by) < dxb)
                        rank++;
                }
                if (rank < p->support_count && dxb < p->support_radius * 2.5) {
                    /* spread the support options: ahead and lateral of ball */
                    double side = (i & 1) ? 1.0 : -1.0;
                    double jt = ai_jitter(st) * 1.5;
                    in->kind = AI_INTENT_SUPPORT;
                    in->tx = bx + side * (6.0 + jt);
                    in->ty = by + dir * (7.0 + (i % 3) * 3.0);
                    in->urgency = 0.7;
                    continue;
                }
                /* anti-swarm: never idle-pack on the ball */
                if (dxb < p->spacing_radius) {
                    in->kind = AI_INTENT_MARK_SPACE;
                    in->tx = ax + (ax - bx) * 0.15;
                    in->ty = ay + (ay - by) * 0.15;
                    in->urgency = 0.5;
                    continue;
                }
                in->kind = AI_INTENT_HOLD;
                in->tx = ax; in->ty = ay;
                in->urgency = 0.3;
                continue;
            }

            /* defending (or opponents of the carrier) */
            if (defending && pl->role != AI_ROLE_GK) {
                int rank = 0; int j;
                for (j = 0; j < n; j++) {
                    if (st->teams[t][j].role == AI_ROLE_GK) continue;
                    if (j != i &&
                        ai_dist2(st->teams[t][j].x, st->teams[t][j].y, bx, by) < dxb)
                        rank++;
                }
                if (rank < 1 && dxb < p->press_radius * 2.0) {
                    in->kind = AI_INTENT_PRESS;
                    in->tx = bx; in->ty = by;
                    in->urgency = 1.0;
                    continue;
                }
                if (rank < 3 && dxb < p->press_radius * 4.0) {
                    /* cover: between the ball and our own goal */
                    in->kind = AI_INTENT_COVER;
                    in->tx = (bx + st->teams[t][i].x) * 0.5;
                    in->ty = (by + (-dir) * p->pitch_l * 0.4) * 0.5;
                    in->urgency = 0.8;
                    continue;
                }
            }
            if (defending && pl->role == AI_ROLE_GK) {
                in->kind = AI_INTENT_HOLD;
                in->tx = bx * 0.1;
                in->ty = (-dir) * p->pitch_l * 0.46;
                in->urgency = 0.4;
                continue;
            }
            /* shape: hold the shifted anchor with spacing */
            if (dxb < p->spacing_radius * 0.8) {
                in->kind = AI_INTENT_MARK_SPACE;
                in->tx = ax; in->ty = ay;
                in->urgency = 0.5;
                continue;
            }
            in->kind = AI_INTENT_HOLD;
            in->tx = ax; in->ty = ay;
            in->urgency = 0.3;
        }
    }
}

#ifdef __cplusplus
}
#endif
#endif /* ARENA_INTENT_CORE_H */
