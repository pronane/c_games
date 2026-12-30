# Motion candidates

Unpromoted clips that Sprite Forge can regenerate and review. **Games do not consume this folder.**

The motion library search order is: your folder (`library/motions` or `$SFS_MOTIONS`), then `motion_library_owned/`, then the CC0 starter `motion_library/`. `motion_candidates/` is not on that list. Game packs, `CLIP_NAMES`, and shipped models do not reference these clips.

To retarget a candidate on purpose, point `$SFS_MOTIONS` at that candidate's folder. Write the retargeted GLB to a scratch path. Do not copy the result over a shipped model.

Current candidate: [`carry_to_high_catch/`](carry_to_high_catch/) — the #829 solved-pose baker's carry-to-high-catch transition. Status `candidate`, `not_for_game`. Owner visual review has not passed (2026-12-30).
