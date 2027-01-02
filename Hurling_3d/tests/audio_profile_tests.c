#include "audio_profile.h"

#include <assert.h>

int main(void)
{
    assert(hurling_audio_cue_for_event(GAME_EVENT_PICKUP) == HURLING_AUDIO_LIFT);
    assert(hurling_audio_cue_for_event(GAME_EVENT_SOLOED) == HURLING_AUDIO_SOLO);
    assert(hurling_audio_cue_for_event(GAME_EVENT_KICKED) == HURLING_AUDIO_NONE);
    assert(hurling_audio_cue_for_event(GAME_EVENT_GOAL) == HURLING_AUDIO_NONE);
    return 0;
}
