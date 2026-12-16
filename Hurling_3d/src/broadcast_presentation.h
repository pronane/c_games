#ifndef HURLING_BROADCAST_PRESENTATION_H
#define HURLING_BROADCAST_PRESENTATION_H

#include "game.h"

#define HURLING_BROADCAST_REPLAY_MIN_FRAMES 30

/* Pure policy for editorial automatic replays; this does not alter simulation state. */
int hurling_broadcast_auto_replay_eligible(GameEvent event, int training,
                                            int replay_allowed, int replay_active,
                                            int online_match, int buffered_frames);

#endif
