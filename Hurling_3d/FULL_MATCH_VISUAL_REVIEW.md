# Hurling 3D full-match visual review

This checklist is for a human review of a capture created with `--record-match`. A passing simulation gate or a complete MP4 manifest is **not** a visual pass. Review the whole match, not a montage or selected frames.

## Capture under review

- Video: `build/sim/hurling_full_match.mp4`
- Sidecar: `build/sim/hurling_full_match.mp4.trace.jsonl`
- Machine manifest: `build/sim/hurling_full_match.mp4.manifest.json`
- Record the binary revision, operating system/GPU/driver, render tier, weather, resolution, and seed alongside the review.

## Review procedure

1. Confirm the manifest says `capture_complete_visual_review_pending`, reports 18,000 frames, 70 checkpoints, and `human_visual_approval: false`.
2. Play the MP4 from beginning to end at normal speed. Do not skip dead-ball moments, puck-outs, stoppages, or the half-time changeover.
3. Use each `minute_checkpoint.capture_frame` in the JSONL sidecar to spot-check the displayed score and match progression at least once per match minute. Confirm no missing/out-of-order footage or trace checkpoint.
4. Review representative close, midfield, goalmouth, restart, and replay moments at normal playback and frame-by-frame where needed.
5. Inspect player pose transitions, hurley/sliotar attachment and strike contact, the moving sliotar seam, ball flight/bounce, stadium/crowd, lighting, HUD/score presentation, and camera cuts. Note defects with the match minute and MP4 frame index.
6. Check that visible terminology is hurling-specific and that assets do not depict identifiable real GAA/county players or teams without authorization.

## Human review record (complete separately)

- Reviewer / date / build revision:
- Hardware / driver / resolution / render tier / weather / seed:
- Video and sidecar checksums:
- Full video watched end-to-end: PASS / FAIL
- 70 minute checkpoints present and score-aligned: PASS / FAIL
- Player and hurley motion/contact: PASS / FAIL
- Sliotar seam, flight and bounce readability: PASS / FAIL
- Stadium, lighting, crowd and level-of-detail presentation: PASS / FAIL
- Broadcast camera, score and set-piece presentation: PASS / FAIL
- Hurling terminology and asset-provenance review: PASS / FAIL
- Defects (minute + frame index; attach evidence):
- Overall human verdict: PASS / FAIL / INCONCLUSIVE

The machine-generated manifest intentionally remains `human_visual_approval: false`; keep the signed human verdict as a separate review artifact. Do not change the manifest or close #708 based on automated checks alone.
