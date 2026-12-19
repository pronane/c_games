/* formations_gaelic.h - Gaelic football intent data pack (#782).
 *
 * Tuning data only: 15 slots (1 goalkeeper, 6 backs, 2 midfield, 6 forwards)
 * on a nominal 88 x 140 m pitch (world frame: x in [-44, 44], y in [-70, 70];
 * team 0 defends -y and attacks +y).  Anchors are formation stations, not
 * rules-law positions.  A thin Gaelic adapter maps slots onto the engine's
 * own positions.
 */
#ifndef ARENA_INTENT_FORMATIONS_GAELIC_H
#define ARENA_INTENT_FORMATIONS_GAELIC_H

#include "intent_core.h"

static const double ai_gaelic_anchors[15 * 2] = {
    /* GK  */   0.0, -64.0,
    /* FB line */ -26.0, -45.0,   0.0, -47.0,  26.0, -45.0,
    /* HB line */ -30.0, -22.0,   0.0, -24.0,  30.0, -22.0,
    /* midfield */ -10.0, 0.0,  10.0, 0.0,
    /* HF line */ -30.0, 22.0,    0.0, 24.0,  30.0, 22.0,
    /* FF line */ -26.0, 45.0,    0.0, 47.0,  26.0, 45.0
};

static const ai_role ai_gaelic_roles[15] = {
    AI_ROLE_GK,
    AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF, AI_ROLE_DEF,
    AI_ROLE_MID, AI_ROLE_MID,
    AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD, AI_ROLE_FWD
};

static const ai_sport_profile ai_profile_gaelic = {
    "gaelic_football",
    15,
    ai_gaelic_anchors,
    ai_gaelic_roles,
    88.0, 140.0,
    1,                  /* team 0 attacks +y */
    8.0,                /* press_radius */
    12.0,               /* support_radius */
    3,                  /* support_count */
    6.0,                /* spacing_radius (anti-swarm) */
    0.45,               /* ball_follow */
    8.5                 /* vmax (informational) */
};

#endif /* ARENA_INTENT_FORMATIONS_GAELIC_H */
