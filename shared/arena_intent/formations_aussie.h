/* formations_aussie.h - Aussie rules intent data pack (#782).
 *
 * Tuning data only: 18 slots (6 defenders, 6 midfield, 6 forwards) on a
 * nominal 135 x 160 m rectangular approximation (world frame: x in
 * [-67.5, 67.5], y in [-80, 80]; team 0 defends -y and attacks +y).  The
 * AFL laws have no goalkeeper; the deepest defenders use the DEF class and
 * the cover logic.  Anchors are formation stations, not rules-law
 * positions.  A thin Aussie adapter maps slots onto the engine's roles
 * (the game's6 defensive / 6 mid / 6 forward rotation).
 */
#ifndef ARENA_INTENT_FORMATIONS_AUSSIE_H
#define ARENA_INTENT_FORMATIONS_AUSSIE_H

#include "intent_core.h"

static const double ai_aussie_anchors[18 * 2] = {
    /* deep defence */ -35.0, -52.0,   0.0, -56.0,  35.0, -52.0,
    /* half back    */ -45.0, -30.0,   0.0, -33.0,  45.0, -30.0,
    /* midfield     */ -14.0, -8.0,   14.0, -8.0,
    /* wings        */ -50.0,  4.0,   50.0,  4.0,
    /* centre band  */ -12.0, 18.0,   12.0, 18.0,
    /* half forward */ -45.0,  30.0,   0.0,  33.0,  45.0,  30.0,
    /* deep forward */ -20.0,  52.0,   0.0,  55.0,  20.0,  52.0
};

static const ai_role ai_aussie_roles[18] = {
    AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF,
    AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID,
    AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD
};

static const ai_sport_profile ai_profile_aussie = {
    "aussie_rules",
    18,
    ai_aussie_anchors,
    ai_aussie_roles,
    135.0, 160.0,
    1,                  /* team 0 attacks +y */
    9.0,                /* press_radius */
    14.0,               /* support_radius */
    3,                  /* support_count */
    7.5,                /* spacing_radius (anti-swarm) */
    0.5,                /* ball_follow */
    9.0                 /* vmax (informational) */
};

#endif /* ARENA_INTENT_FORMATIONS_AUSSIE_H */
