#ifndef HURLING_AUDIO_PROFILE_H
#define HURLING_AUDIO_PROFILE_H

#include "game.h"

typedef enum HurlingAudioCue {
    HURLING_AUDIO_NONE = 0,
    HURLING_AUDIO_LIFT,
    HURLING_AUDIO_SOLO
} HurlingAudioCue;

HurlingAudioCue hurling_audio_cue_for_event(GameEvent event);

#endif
