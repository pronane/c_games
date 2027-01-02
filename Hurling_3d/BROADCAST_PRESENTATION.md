# Broadcast presentation notes

The HUD already carries the live hurling score, half/match clock, team identity, restart/mark prompts, shootout state, and event commentary. Instant replay is available manually. Automatic replay selection is a frontend/editorial policy only; it does not affect authoritative match simulation.

Automatic replay is eligible for a point, goal, penalty save, goalkeeper save, or post hit when all of the following are true: at least 30 replay-buffer frames exist, automatic replay is enabled, play is not in training, no replay is already active, and the match is offline. The 30-frame minimum is a readiness guard, not a quality score. Normal wides, frees, and hooks do not trigger an automatic replay under this policy. The shared pure policy is covered by `tests/broadcast_presentation_tests.c` and runs with `make test`.

This change only expands deterministic replay eligibility. It is not a human-approved broadcast director, does not certify lower-third/score/set-piece overlay readability, and does not replace a full-match visual review of recorded footage. Automated policy tests are not an editorial or visual acceptance verdict.

## Hurling audio event cues

The presentation adapter maps `GAME_EVENT_PICKUP` to a short synthesized lift cue and `GAME_EVENT_SOLOED` to a lighter solo touch. These are presentation-only cues; the simulation event remains authoritative. Puck-out and strike sounds are emitted on the action/contact path, hook and block-down use the hurley-clash sound, and scores use the ash strike plus crowd/net reactions. The pure lift/solo mapping is covered by `make -C Hurling_3d audio-profile-tests`.

This slice does not complete #325: stable structured commentary metadata, replay deduplication, user mix controls and manual audio/timing review remain open.
