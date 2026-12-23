# Hurling asset detail and pose update

> The notes below describe the earlier code-built figures. Since #830 the squad is built from generated players by `tools/build_meshy_squad.py`; see `ASSET_PROVENANCE.md`.

## What changed

- Added procedural close-up details to the squad model: helmet ear cups, chin straps and rear vents; boot laces and molded studs; a ridged hurley grip; subtle wood-grain vertex variation; and low-amplitude fabric weave, seam and stitch detail in the kit maps.
- Increased the generated sliotar mesh from a coarse sphere to a denser surface and modeled a subtle raised equatorial seam with deterministic leather color variation.
- Changed the `solo_run` clip to use a one-handed hurley hold while the free arm counter-swings. It no longer forces the free hand onto the stick through two-hand IK. The game's sliotar remains attached to the hurley bas during the solo state.
- Regenerated the checked-in derived assets and clip contact sheets from the versioned generator scripts; refreshed the existing asset hashes.

These are authored procedural improvements, not photogrammetry. The current generator contains no scanned person, captured movement corpus, or licensed source scan. No identifiable real player, club mark, or sponsor was added.

## Evidence and limits

- The squad asset now has 84 meshes (12 looks x 7 roles) and includes a dedicated `skin` material with 12 non-overlapping per-look UV cells (`hurling-skin-4x3-v1`) for future scan-to-target baking. This is only a UV/material target; it contains no scan texture or photogrammetry data. The current game keeps the procedural vertex-color fallback.
- The headless motion gate measured the solo sliotar's nearest hurley-bas distance at 0.0237 m and zero attachment error. This checks code-space alignment, not movement authenticity or appearance.
- `python3 tools/asset_provenance_audit.py` passed for 32 inventoried visual assets; rights status remains independently reviewable.
- `python3 ../shared/arena_motion/budget_audit.py` passed; the revised Hurling model measures 6,016 triangles for the audited player fixture and approximately 2.93 MB for the GLB/animation accounting, within the current 15,000-triangle and 4.0 MB targets.
- Updated contact sheets (including `assets/clip_solo_run.png`, `assets/clip_strike_overhead.png`, and `assets/clip_pickup_flick.png`) are still previews of the procedural base rig; they are not renderer screenshots of the final 12-look squad model.

## Human review still required

Review the rebuilt squad GLB in the actual game renderer. Check helmet/faceguard clipping, boot studs and laces at match scale, hurley grip/hand contact through the complete strike and solo cycles, sliotar seam visibility, and fabric detail under broadcast and close cameras. Validate the solo carry and each strike/catch/pickup/puck-out/hook pose against rights-cleared coaching references or human motion capture before calling them technically authentic. Record reviewer, build, hardware, view, and frame-level defects in `FULL_MATCH_VISUAL_REVIEW.md` or a separate signed review artifact.

A genuine photogrammetry pass is blocked until rights-cleared multi-view captures or an authorized scan asset and its provenance are supplied. Do not infer that level of detail or authenticity from higher triangle counts, contact sheets, or passing simulation tests.
