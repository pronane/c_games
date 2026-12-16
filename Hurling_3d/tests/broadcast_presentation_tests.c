#include "broadcast_presentation.h"
#include <assert.h>
#include <stdio.h>

static int eligible(GameEvent event, int training, int allowed, int active,
                    int online, int frames)
{
    return hurling_broadcast_auto_replay_eligible(event, training, allowed,
                                                  active, online, frames);
}

int main(void)
{
    static const GameEvent highlights[] = {
        GAME_EVENT_POINT, GAME_EVENT_GOAL, GAME_EVENT_PENALTY_SAVED,
        GAME_EVENT_KEEPER_SAVE, GAME_EVENT_POST_HIT
    };
    unsigned int i;

    for (i = 0; i < sizeof highlights / sizeof highlights[0]; i++) {
        assert(eligible(highlights[i], 0, 1, 0, 0,
                        HURLING_BROADCAST_REPLAY_MIN_FRAMES));
        assert(!eligible(highlights[i], 0, 1, 0, 0,
                         HURLING_BROADCAST_REPLAY_MIN_FRAMES - 1));
        assert(!eligible(highlights[i], 1, 1, 0, 0,
                         HURLING_BROADCAST_REPLAY_MIN_FRAMES));
        assert(!eligible(highlights[i], 0, 0, 0, 0,
                         HURLING_BROADCAST_REPLAY_MIN_FRAMES));
        assert(!eligible(highlights[i], 0, 1, 1, 0,
                         HURLING_BROADCAST_REPLAY_MIN_FRAMES));
        assert(!eligible(highlights[i], 0, 1, 0, 1,
                         HURLING_BROADCAST_REPLAY_MIN_FRAMES));
    }

    assert(!eligible(GAME_EVENT_WIDE, 0, 1, 0, 0, 300));
    assert(!eligible(GAME_EVENT_FREE, 0, 1, 0, 0, 300));
    assert(!eligible(GAME_EVENT_HOOK, 0, 1, 0, 0, 300));

    puts("Broadcast auto-replay policy tests passed.");
    return 0;
}
