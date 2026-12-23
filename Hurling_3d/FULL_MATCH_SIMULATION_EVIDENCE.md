# Hurling full-match simulation evidence

See [`REVIEW_TRACKER.md`](REVIEW_TRACKER.md) for open human and environment gates.

## Automated simulation run

- Command: `make test-full-match`
- Seed: `20261204`
- Simulation: 252,000 fixed 60 Hz ticks, 70 regulation-minute checkpoints, two repeated runs compared for deterministic equality
- Result: simulation gate passed twice with byte-identical traces; final state hash `1ad0e625`
- Final score in this simulation: 3-58 to 3-111 over 70 minutes of unbroken play. A match in the game is two five-minute halves on a sped-up clock. 40 of those average 2.0 goals and 14.9 points between both sides. Re-pinned with support play (#1050).
- Raw 72-record JSONL trace: `evidence/full_match_simulation_seed_20261204.jsonl`
- Trace consistency check: 70 checkpoints with per-minute score snapshots; final checkpoint hash and score equal the final result record. `tools/validate_full_match_trace.py` checks ordering, monotonic scores, hashes, and that the human visual gate remains pending.

This is deterministic **simulation** evidence only. The runner labels footage `not_captured` and `human_visual_gate` `pending`. It does not exercise the renderer or establish match presentation, kit readability, motion authenticity, legal correctness, or acceptance. The visual-review preview is still awaiting the user's inspection, and the actual in-game full-match video review still requires a graphics-capable environment.

## Remaining acceptance gates

- Human review of the kit/pose browser preview remains pending; this is not the Raylib renderer.
- Rights-cleared scan intake remains blocked: no scan package was supplied. The current target GLB has 12 dedicated skin-only primitives with UVs prepared for a future bake, but no scan texture has been applied; source rights and consent still require human review.
- Render and watch the complete 70-minute capture in the game renderer, verify all frame-aligned score checkpoints, and complete the human review record in `FULL_MATCH_VISUAL_REVIEW.md`.

Do not close issues or claim full acceptance from this simulation result or counters alone.
