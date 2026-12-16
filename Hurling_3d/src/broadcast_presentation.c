#include "broadcast_presentation.h"

int hurling_broadcast_auto_replay_eligible(GameEvent event, int training,
                                            int replay_allowed, int replay_active,
                                            int online_match, int buffered_frames)
{
    int highlight_event;
    switch (event) {
    case GAME_EVENT_POINT:
    case GAME_EVENT_GOAL:
    case GAME_EVENT_PENALTY_SAVED:
    case GAME_EVENT_KEEPER_SAVE:
    case GAME_EVENT_POST_HIT:
        highlight_event = 1;
        break;
    default:
        highlight_event = 0;
        break;
    }
    return highlight_event && !training && replay_allowed && !replay_active &&
           !online_match && buffered_frames >= HURLING_BROADCAST_REPLAY_MIN_FRAMES;
}
