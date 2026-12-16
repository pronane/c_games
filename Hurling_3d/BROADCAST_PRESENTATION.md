# Broadcast presentation notes

The HUD already carries the live hurling score, half/match clock, team identity, restart/mark prompts, shootout state, and event commentary. Instant replay is available manually. Automatic replay selection is a frontend/editorial policy only; it does not affect authoritative match simulation.

Automatic replay is eligible for a point, goal, penalty save, goalkeeper save, or post hit when all of the following are true: at least 30 replay-buffer frames exist, automatic replay is enabled, play is not in training, no replay is already active, and the match is offline. The 30-frame minimum is a readiness guard, not a quality score. Normal wides, frees, and hooks do not trigger an automatic replay under this policy. The shared pure policy is covered by `tests/broadcast_presentation_tests.c` and runs with `make test`.

This change only expands deterministic replay eligibility. It is not a human-approved broadcast director, does not certify lower-third/score/set-piece overlay readability, and does not replace a full-match visual review of recorded footage. Automated policy tests are not an editorial or visual acceptance verdict.
