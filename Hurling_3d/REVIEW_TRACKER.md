# Hurling quality review tracker

Updated 25 December 2026. This is the active checklist for review and acceptance items. Automated checks are recorded separately; they do not mark human review as complete. Keep unresolved entries open and do not close issues from counters or test results alone.

## Items for the user / human reviewer

| ID | Review item | State | What to inspect / evidence needed |
|---|---|---|---|
| R1 | Kit and player appearance in the browser preview | **Pending user review** | Open the Arena live preview **Hurling kit review preview** (port 5173). Inspect outfield looks, keeper and official looks; close/front/side/back views; helmet/faceguard, boots, hurley grip, fabric detail, skin/body material boundaries, and readability across representative clips. The tool is a Three.js PBR approximation, not the game renderer. Record defects with look, clip, camera and approximate time. |
| R2 | Kit and player appearance in the actual Raylib game renderer | **Pending user review** (no longer blocked) | The game builds with the bundled raylib 5.5 and renders under Xvfb and Mesa, with its shaders. `--record-match` films it: see `docs/MATCH_RECORDING.md`. Review the kits at broadcast and close camera, match scale and match lighting. No approval of the game's own picture exists yet. |
| R3 | Scan provenance, rights, consent and likeness | **Blocked: no scan package supplied** | Provide a rights-cleared package privately. Have a human verify the source, license/permission, subject consent and likeness scope. Keep sensitive documents out of the repository; use anonymized references and hashes. The preflight only checks declarations and file integrity; it does not verify legal truth. |
| R4 | Scan-to-player target/material mapping | **Bake target prepared; source/bake review pending** | Squad GLB has 12 dedicated `skin` primitives with per-look non-overlapping cells in the `hurling-skin-4x3-v1` UV atlas; all are marked in the `.parts` file and preserve current vertex-color fallback (the umpire has no exposed-shin geometry). This is not a scan bake and the game does not load a scan automatically. With a real package, verify retopology/projection, UV seams, color space and runtime fallback before using any texture. Never apply skin data to the combined `body` material. |
| R5 | Motion fidelity and authenticity | **Pending source and human review** | Shared AME locomotion entry matching is integrated from loaded keyframes; headless database has 102 in-place rows and zero authored-planar rows. Review poses/transitions in the browser preview, then compare Hurling-specific movement and contact against rights-cleared coaching references or authorized capture. Passing code checks is not motion-capture validation. |
| R6 | Full rendered-match acceptance | **Pending: no full-length film yet** | Short match films can now be made (30 s takes a few minutes, software rendering), but nobody has filmed or watched a whole match. Watch a full match end to end, check the timestamped scores, and complete `FULL_MATCH_VISUAL_REVIEW.md`. |
| R7 | Asset provenance and venue/likeness rights | **Human review pending** | Provenance inventory/hash audit covers 32 files, but this is not a rights clearance. In particular, resolve origin/rights questions documented in `ASSET_PROVENANCE.md`; confirm no unauthorized likenesses or real team identity are present. |
| R8 | Aussie rules guernsey appearance | **Pending human review** | Open the Arena live preview **Aussie rules guernsey review preview** (port 5174). Review fictional home/away guernsey profiles, vertical/horizontal stripes, sash, collar lacing and number visibility across player poses and stadium distance. `aussies_rules_3d/docs/KIT_PROFILES.md` and browser tests cover implementation/UV math, not shipped-model visual authenticity. |

## Automated evidence already collected

- `make test` passed after the latest UV assertions, including the five read-only photogrammetry preflight tests, all 12 skin UV cells and documented islands (with the umpire's unused shin slots), the procedural vertex-color fallback, and existing rules, presentation, profile, asset-provenance and budget checks.
- `make test-motion-model` passed for the checked-in Hurling squad/home GLBs. The shared AME in-place query returned an idle-to-jog sample at 0.400 seconds; no planar trajectory rows were found in those clips.
- `make test-full-match` passed twice deterministically at seed `20261204`: 252,000 fixed 60 Hz ticks, 70 checkpoints, final state hash `dbcabcfb`. The v2 trace is `evidence/full_match_simulation_seed_20261204.jsonl`; it includes per-minute score snapshots and explicitly records `footage: not_captured` and `human_visual_gate: pending`. `tools/validate_full_match_trace.py` verifies its 70-checkpoint sequence and final hash/score consistency.
- `python3 tools/photogrammetry_preflight.py` reports `BLOCKED_NO_SCAN_PACKAGE`; it confirms the 12 dedicated target UV regions without modifying assets. The bake source and rights clearance remain absent.
- The browser preview builds and serves the checked-in model and textures. This verifies delivery plumbing, not a visual verdict.
- Aussie rules cross-sport check: `cd aussies_rules_3d && npm test` passed 495 tests (3 skipped), and `npm run build` passed. The guernsey-specific tests validate canvas/UV contracts, not human visual authenticity; R8 remains pending.

## Continue-work rule

Keep R1, R2, R3, R4, R5, R6 and R7 open until their human/source/environment gates are satisfied. Do not replace pending review with a passed automated test. When the user later reviews the browser preview, append the reviewer/date and findings here or in a linked review record; do not rewrite a pending item to pass without that evidence.
