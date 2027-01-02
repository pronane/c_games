# Owner-leg runbooks (#829 / #830 / #831)

Every remaining leg on the campaign is owner-gated (hardware, private
footage, or the owner's eye). Each runbook below is turnkey: run the
commands top to bottom, record the outputs where it says. Nothing here
claims acceptance on its own — the recorded human verdict is the
acceptance.

Conventions: commands run from the repo root unless indented otherwise.
`sprite_forge/` tools run with `python3 sprite_forge/tools/<tool>.py`.
Fresh clone needs: `pip install --break-system-packages numpy pyyaml pillow
scipy`, `npm ci` in `aussies_rules_3d/`, `make -C Gaelic_Football_3d CC=gcc
build/libgaelic_sim.a` and the same for Hurling.

---

## 1. #830 capture session + owner visual review

Covers the acceptance items: close-up and broadcast captures at the agreed
bar, squad identity review (varied synthetic faces, no real likeness,
per-face provenance), per-shot provenance.

1. **Prepare the shotlist** (one folder, e.g. `captures/`):

   `python3 sprite_forge/tools/check_review_shotlist.py --emit captures/`

   This writes `captures/README.md` (the checklist) and one
   `<sport>/<shot_id>.meta.json` sidecar per required shot (gaelic, aussie,
   hurling × closeup, broadcast, action, identity_sheet, face_grid,
   performance).

2. **Regenerate the synthetic squad** (needs GPU access for the full
   photogrammetry-quality pass; the CPU fallback is fine for identity
   sheets):

   `python3 sprite_forge/forge.py roster aussie_rules --out captures/roster_aussie`
   (repeat per game pack; the roster writes `roster.json` with
   `players[].face_provenance` + `face_notice`).

3. **Capture** each shot into `captures/<sport>/<shot_id>.<ext>` (png/jpg/
   webp/mp4; performance accepts json/txt/csv). Fill the sidecar next to
   each shot: `captured` (date), `device`, `build`, `settings`, `notes`,
   `provenance` (library manifest entry / prompts_manifest.json link /
   roster face_provenance reference).

4. **Audit completeness** (fails while anything is missing):

   `python3 sprite_forge/tools/check_review_shotlist.py --audit captures/ --require-all`

5. **Generate the review packet**:

   `python3 sprite_forge/tools/check_review_shotlist.py --packet captures/`

   → `captures/review_packet.md`. Every row starts with an empty verdict.

6. **Owner reviews** the packet against the attached captures and fills
   `verdict` (accept / reject / rework), `reviewer`, `date`, `notes` per
   row. A shot counts as reviewed only when this is filled. Record the
   completed packet on the issue.

## 2. #830 performance leg (graphics tiers + Shield 30+ fps)

1. Run the match scene on each target tier (see `graphics tiers` in the
   sport's console profile: `python3 sprite_forge/forge.py consoles`) on
   the target device and on NVIDIA Shield.
2. Log frame times (the scene's frame-time log or an external capture) into
   `captures/<sport>/performance.json` (or .csv/.txt) + a screenshot of the
   measured scene as `performance.png`.
3. Record device + build + settings in the `performance.meta.json` sidecar.
4. The review packet's `performance` row is the acceptance record; the
   acceptance text is "within graphics-tier budgets; Shield 30+ fps floor
   held".

## 3. #831 footage review (ML AI vs AFL 25 bar)

1. Run CPU-vs-CPU matches in each tactical mode (rule / learned / hybrid
   with the accepted model) and record footage:

   - C sports: `Gaelic_Football_3d/gaelic_football` (or Hurling) with
     `--ai-mode learned|hybrid` (the accepted model loads automatically per
     `shared/sports_core/models/acceptance.json`; override with
     `--ai-model <path>`).
   - Aussie: `configureAiMl(loadAai(bytes), mode)` per
     `aussies_rules_3d/src/sim/ai_intent_ml.ts` (hybrid-only for aussie).

2. The measured metrics basis is already recorded in
   `tests/data/ai_match_ab_outcome_multifam_*.json` (16 seed families).
   Footage review answers the questions numbers cannot: does the movement
   and decision-making read like the AFL 25 bar? Are there visible
   artefacts (teleports, frozen players, ball glitches)?

3. Record the verdict per sport on #831 (accept / reject / rework + notes).
   Remember the decision already wired in `acceptance.json`:
   gaelic accept (learned+hybrid), hurling reject (rule only), aussie
   accept-conservative (hybrid only).

## 4. #831 cross-platform hash identity (Windows + Shield)

The Linux leg is pinned in-repo (same-mode run-to-run identity +
NULL-model mode-flip identity in `tests/ai_sim_tests.c`). The owner legs
repeat the identity check on the other platforms:

1. Build the test harness on the target platform (Windows: MSVC or MinGW
   with the same Makefile targets; Shield: the Android/Shield build).
2. Run the fixed-seed harness (`tests/ai_sim_tests.c`, and
   `tests/ai_match_ab.c` default mode) and capture the per-tick
   `game_state_hash` streams.
3. Compare across platforms: the hashes must be **identical** to the Linux
   reference for the same seeds and mode. Any divergence is a bit-stability
   failure — record it on #831 with the first divergent tick.
4. Record pass/fail per platform on #831.

## 5. #829 solved-pose baker visual review + reference-pose QA

1. Bake the reference transition (carry → high-catch) and read the
   comparison report:

   `python3 sprite_forge/forge.py bake-pose --out sprite_forge/motion_candidates/carry_to_high_catch --report sprite_forge/motion_candidates/carry_to_high_catch/bake_report.json`

   (writes the baked clip record as a **candidate** under
   `motion_candidates/`, plus `bake_report.json` comparing it to the
   plain crossfade "original": per-channel deltas + hand-path error.
   Games and packs do not consume that folder. Owner visual review on
   2026-12-30 did not pass; do not promote the clip.)

2. **Owner visual review** of the baked transition (GLB via
   `python3 sprite_forge/forge.py anim-export …`, or the Studio preview):
   does the two-bone reach + grip read correctly? Verdict recorded on #829.

3. **Reference-pose QA** (scope 4): point the pose QA at a private stills
   folder (NEVER committed — the images stay on the owner's machine):

   `python3 sprite_forge/forge.py motion pose-qa --stills /private/stills/ --report qa_report.json`

   The checker compares silhouette, bend and visible-gap targets only
   (stills give no timing) and writes a pass/fail report. The stills
   themselves are never copied into the repo.

---

*When a leg is done: record its verdict + evidence link on the issue and
tick the matching acceptance box. Never mark an acceptance item without the
human verdict recorded.*
