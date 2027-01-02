# Motion candidates

Unpromoted clips that Sprite Forge can regenerate and review. **Games do not consume this folder.**

The motion library search order is: your folder (`library/motions` or `$SFS_MOTIONS`), then `motion_library_owned/`, then the CC0 starter `motion_library/`. `motion_candidates/` is not on that list. Game packs, `CLIP_NAMES`, and shipped models do not reference these clips.

## Live captures

A live webcam take (`forge.py mocap live`) lands here first. Promote is explicit:

```
python3 forge.py mocap promote CLIP --pack soccer --move idle
```

or the Studio **Live capture** tab → **Promote to pack**.

Live captures store skeleton keys only. Webcam video and images are not saved.
Do not commit a recording of a real person.

## Baked candidates

To retarget a candidate on purpose, point `$SFS_MOTIONS` at that candidate's folder. Write the retargeted GLB to a scratch path. Do not copy the result over a shipped model.

Current candidate: [`carry_to_high_catch/`](carry_to_high_catch/) — the #829 solved-pose baker's carry-to-high-catch transition. Status `candidate`, `not_for_game`. Owner visual review has not passed (2026-12-30).
