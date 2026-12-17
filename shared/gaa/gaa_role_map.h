#ifndef SHARED_GAA_ROLE_MAP_H
#define SHARED_GAA_ROLE_MAP_H

#include "gaa_common.h"
#include "../sports_core/ai_intent.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Corrected GAA → AI role mapping for retraining (#959).

   Legacy (inverted) maps:
     Gaelic 1-3 FORWARD (should be BACK), 12+ BACK (should be FORWARD)
     Hurling 1-4 FORWARD, 11+ BACK (same inversion)

   Corrected aligns with gaa_player_role() / gaa_formation_position():
     0 Keeper → KEEPER
     1-3 Full back → BACK
     4-6 Half back → BACK
     7-8 Midfield → RUCK (primary contesters for kickouts; MID also viable)
     9-11 Half forward → FORWARD
     12-14 Full forward → FORWARD

   Hurling uses same indices (shared gaa_common.c) but its legacy has 1-4 FORWARD
   (4 full backs) and 11+ BACK (4 full forwards). Corrected mirrors Gaelic with
   the extra full-back:

     Gaelic: 1-3 BACK, 4-6 BACK, 7-8 RUCK, 9-14 FORWARD
     Hurling: 1-4 BACK, 5-6 RUCK, 7-10 MID/FORWARD blend, 11-14 FORWARD

   For retraining, both sports use the same corrected function; the outcome
   collector and ai_adapter/ai_bridge must be switched together with the model.
   Legacy remains default until models are retrained and requalified.
*/

static inline AiRole gaa_corrected_role_gaelic(int idx) {
    if (idx == 0) return AI_ROLE_KEEPER;
    if (idx >= 1 && idx <= 6) return AI_ROLE_BACK;
    if (idx == 7 || idx == 8) return AI_ROLE_RUCK;
    if (idx >= 9) return AI_ROLE_FORWARD;
    return AI_ROLE_MID;
}

static inline AiRole gaa_corrected_role_hurling(int idx) {
    if (idx == 0) return AI_ROLE_KEEPER;
    if (idx >= 1 && idx <= 4) return AI_ROLE_BACK;
    if (idx == 5 || idx == 6) return AI_ROLE_RUCK;
    if (idx >= 7 && idx <= 10) return AI_ROLE_MID;
    if (idx >= 11) return AI_ROLE_FORWARD;
    return AI_ROLE_MID;
}

/* Sport selector: 0 Gaelic, 1 Hurling, others fallback to Gaelic */
static inline AiRole gaa_corrected_role(int sport, int idx) {
    if (sport == 1) return gaa_corrected_role_hurling(idx);
    return gaa_corrected_role_gaelic(idx);
}

#ifdef __cplusplus
}
#endif

#endif
