#include "broadcast_director.h"

#include <string.h>

typedef struct {
    BcShot shot;
    float hold;
    int priority;
} BcShotPolicy;

/* The shot list, once. Order here is the priority order used by the interrupt rule:
 * a score outranks a card, a card outranks a wide - the cut a viewer would want if
 * two events landed close together. */
static const BcShotPolicy BC_POLICY[BC_SHOT_COUNT] = {
    { BC_SHOT_PLAY,        0.0f, 0 },
    { BC_SHOT_WIDE,        2.5f, 1 },
    { BC_SHOT_CLOSE,       2.0f, 2 },
    { BC_SHOT_GOAL_LINE,   3.0f, 3 },
    { BC_SHOT_BEHIND_GOAL, 4.0f, 5 },
    { BC_SHOT_REFEREE,     3.5f, 4 },
};

BcShot bc_shot_for_event(BcEventKind event)
{
    switch (event) {
    case BC_EVENT_GOAL:      return BC_SHOT_BEHIND_GOAL;
    case BC_EVENT_SCORE:     return BC_SHOT_GOAL_LINE;
    case BC_EVENT_WIDE:      return BC_SHOT_GOAL_LINE;
    case BC_EVENT_SAVE:      return BC_SHOT_GOAL_LINE;
    case BC_EVENT_CARD:      return BC_SHOT_REFEREE;
    case BC_EVENT_SET_PIECE: return BC_SHOT_WIDE;
    case BC_EVENT_CONTEST:   return BC_SHOT_CLOSE;
    case BC_EVENT_NONE:
    default:                 return BC_SHOT_PLAY;
    }
}

float bc_hold_for_shot(BcShot shot)
{
    if (shot < 0 || shot >= BC_SHOT_COUNT) return 0.0f;
    return BC_POLICY[shot].hold;
}

int bc_shot_priority(BcShot shot)
{
    if (shot < 0 || shot >= BC_SHOT_COUNT) return 0;
    return BC_POLICY[shot].priority;
}

const char *bc_shot_name(BcShot shot)
{
    switch (shot) {
    case BC_SHOT_PLAY:        return "play";
    case BC_SHOT_WIDE:        return "wide";
    case BC_SHOT_CLOSE:       return "close";
    case BC_SHOT_GOAL_LINE:   return "goal-line";
    case BC_SHOT_BEHIND_GOAL: return "behind-goal";
    case BC_SHOT_REFEREE:     return "referee";
    default:                  return "?";
    }
}

const char *bc_event_name(BcEventKind event)
{
    switch (event) {
    case BC_EVENT_NONE:      return "none";
    case BC_EVENT_GOAL:      return "goal";
    case BC_EVENT_SCORE:     return "score";
    case BC_EVENT_WIDE:      return "wide";
    case BC_EVENT_SAVE:      return "save";
    case BC_EVENT_CARD:      return "card";
    case BC_EVENT_SET_PIECE: return "set-piece";
    case BC_EVENT_CONTEST:   return "contest";
    default:                 return "?";
    }
}

void bc_director_init(BcDirector *director)
{
    if (!director) return;
    memset(director, 0, sizeof *director);
    director->shot = BC_SHOT_PLAY;
    director->previous = BC_SHOT_PLAY;
    /* Start able to cut: a match's first goal should be seen from behind the posts,
     * not refused because the director has only been awake for half a second. */
    director->sinceCut = BC_MIN_GAP;
    director->lastEvent = BC_EVENT_NONE;
}

static void bc_cut(BcDirector *director, BcShot shot, BcEventKind event)
{
    director->previous = director->shot;
    director->shot = shot;
    director->holdGiven = bc_hold_for_shot(shot);
    director->hold = director->holdGiven;
    director->sinceCut = 0.0f;
    director->cuts++;
    director->lastEvent = event;
}

BcShot bc_director_update(BcDirector *director, BcEventKind event, float dt, int allowCut)
{
    if (!director) return BC_SHOT_PLAY;

    if (dt < 0.0f) dt = 0.0f;
    director->sinceCut += dt;
    if (director->hold > 0.0f) {
        director->hold -= dt;
        if (director->hold <= 0.0f) {
            /* The cut is over: the game's own camera takes the picture back. */
            director->hold = 0.0f;
            director->previous = director->shot;
            director->shot = BC_SHOT_PLAY;
        }
    }

    if (!allowCut || event == BC_EVENT_NONE || event == BC_EVENT_COUNT) return director->shot;

    BcShot wanted = bc_shot_for_event(event);
    if (wanted == BC_SHOT_PLAY) return director->shot;

    /* Asking for the shot already on screen is not a cut: it would pin the camera. */
    if (wanted == director->shot) {
        director->refused++;
        return director->shot;
    }

    if (director->sinceCut < BC_INTERRUPT_GAP) {
        director->refused++;
        return director->shot;
    }

    if (director->shot == BC_SHOT_PLAY) {
        if (director->sinceCut >= BC_MIN_GAP) bc_cut(director, wanted, event);
        else director->refused++;
        return director->shot;
    }

    /* A cut is already on screen. Only something a viewer would rather see may take
     * it away, and only once the interrupt gap has passed. */
    if (bc_shot_priority(wanted) > bc_shot_priority(director->shot)) bc_cut(director, wanted, event);
    else director->refused++;

    return director->shot;
}
