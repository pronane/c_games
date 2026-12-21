# #1007 measurement approval record

- **Programme gate:** #329 (`AGENTS.md`: gate-measurement changes need the owner).
- **Request:** #1007, three-sport deterministic telemetry and team-shape milestone.
- **Owner decision:** approved the **measurement framework only** on 2026-12-18 through the Arena owner-approval prompt (`approve-measurement-only`).
- **Owner reaffirmation:** on 2026-12-19 through Arena clarification, the owner reaffirmed **measurement-framework-only acceptance** and explicitly confirmed that **no outstanding evidence requirements are waived**. The requested record is this file plus a comment on #329; this does not close #329 or grant gameplay authenticity or overall acceptance.
- **Approved scope:** authoritative observation instrumentation, per-tick ownership/decision accounting, fail-closed missing-data handling, before/after report comparison, and the repeatable matrix.
- **Not approved by this decision:** gameplay authenticity or overall acceptance; calibration of the numerical thresholds; promotion of dirty/diagnostic/synthetic evidence to a baseline; automatic issue closure; or substitution of automated layers for human/video/device review. The motion/contact capture and analyzer additions remain diagnostic measurement work: no new motion threshold or required acceptance gate is approved or promoted by this record.
- **Threshold state:** `thresholds.json` version `2026-12-18.6` and its scenario overrides remain provisional until calibrated against reviewed positive/negative examples and separately approved. A failing gate must not be weakened merely to make a build green.
- **Evidence state:** generated reports, not this approval record, are authoritative for current measurements. Diagnostic or dirty-worktree evidence cannot be promoted to a baseline. Synthetic fixtures test analyzer contracts only.
- **Restart-change constraint:** movement-preserving arbitration requires normalized whole-state A/B equality, including scalar `movement`; the legacy `game_state_hash` alone is insufficient. A composite kickout receiver may own arc-clear and receiver waypoints only when formation is genuinely skipped and an explicit composite reason is recorded. Annotation filtering or invented holds for planner skips are not acceptable evidence.

This record does not assert that the implementation is complete or that any sport has passed final acceptance.
