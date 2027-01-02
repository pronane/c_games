#include "audio_profile.h"

HurlingAudioCue hurling_audio_cue_for_event(GameEvent event)
{
    switch (event) {
    case GAME_EVENT_PICKUP: return HURLING_AUDIO_LIFT;
    case GAME_EVENT_SOLOED: return HURLING_AUDIO_SOLO;
    default: return HURLING_AUDIO_NONE;
    }
}
