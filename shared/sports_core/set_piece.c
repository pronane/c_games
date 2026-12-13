#include "set_piece.h"

#include <stdio.h>
#include <string.h>

void sp_init(SpCeremony *sp)
{
    if (!sp) return;
    memset(sp, 0, sizeof *sp);
    sp->kind = SP_NONE;
    sp->team = -1;
}

void sp_begin_held(SpCeremony *sp, SpKind kind, int team, const char *taker, float holdOverride)
{
    if (!sp) return;
    if (sp_active(sp)) sp->replaced++;
    sp->kind = kind;
    sp->team = team;
    if (taker && taker[0]) snprintf(sp->taker, sizeof sp->taker, "%s", taker);
    else sp->taker[0] = '\0';
    sp->t = 0.0f;
    sp->hold = holdOverride > 0.0f ? holdOverride : sp_hold_for(kind);
    sp->shown++;
}

void sp_begin(SpCeremony *sp, SpKind kind, int team, const char *taker)
{
    sp_begin_held(sp, kind, team, taker, 0.0f);
}

void sp_update(SpCeremony *sp, float dt)
{
    if (!sp || sp->kind == SP_NONE) return;
    if (dt < 0.0f) dt = 0.0f;
    sp->t += dt;
    if (sp->t >= sp->hold) {
        sp->kind = SP_NONE;
        sp->t = 0.0f;
    }
}

void sp_end(SpCeremony *sp)
{
    if (!sp) return;
    sp->kind = SP_NONE;
    sp->t = 0.0f;
}

int sp_active(const SpCeremony *sp)
{
    return sp && sp->kind != SP_NONE;
}

float sp_progress(const SpCeremony *sp)
{
    if (!sp_active(sp) || sp->hold <= 0.0f) return 0.0f;
    float p = sp->t / sp->hold;
    return p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
}

float sp_alpha(const SpCeremony *sp)
{
    if (!sp_active(sp)) return 0.0f;
    /* In over a fifth of the hold, out over the last fifth: a caption that pops is a
       caption read twice. */
    float p = sp_progress(sp);
    const float edge = 0.2f;
    if (p < edge) return p / edge;
    if (p > 1.0f - edge) return (1.0f - p) / edge;
    return 1.0f;
}

float sp_hold_for(SpKind kind)
{
    switch (kind) {
    case SP_PUCK_OUT: return 1.6f;
    case SP_FREE:     return 2.0f;
    case SP_65:       return 2.2f;
    case SP_SIDELINE: return 2.0f;
    case SP_PENALTY:  return 3.0f;   /* the taker has to walk up to it */
    case SP_THROW_IN: return 2.4f;   /* the start of a half: worth reading */
    default:          return 0.0f;
    }
}

const char *sp_name(SpKind kind)
{
    switch (kind) {
    case SP_PUCK_OUT: return "puck-out";
    case SP_FREE:     return "free";
    case SP_65:       return "65";
    case SP_SIDELINE: return "sideline";
    case SP_PENALTY:  return "penalty";
    case SP_THROW_IN: return "throw-in";
    default:          return "none";
    }
}

const char *sp_title(SpKind kind)
{
    switch (kind) {
    case SP_PUCK_OUT: return "PUCK-OUT";
    case SP_FREE:     return "FREE";
    case SP_65:       return "65";
    case SP_SIDELINE: return "SIDELINE BALL";
    case SP_PENALTY:  return "PENALTY";
    case SP_THROW_IN: return "THROW-IN";
    default:          return "";
    }
}
