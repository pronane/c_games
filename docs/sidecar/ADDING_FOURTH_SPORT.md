# Adding a Fourth Sport to the Motion Sidecar (#923 AC8)

This doc explains how to add another sport (e.g. rugby, camogie) **without
changing shared readers** (`shared/gaa/motion_sidecar.{h,c}`, `sprite_forge/sforge/motion_sidecar.py`
core, or existing sport consumers). The contract is additive — see
`sprite_forge/MOTION_SIDECAR_SCHEMA.md` (`sforge.motion_sidecar/1`).

## 1. Define the sport profile

1. **Add `ACTION_SEED_<sport>`** in `sprite_forge/sforge/motion_sidecar.py` following
   `ACTION_SEED` (gaelic) / `ACTION_SEED_HURLING` shape:

   ```python
   ACTION_SEED_RUGBY = {
       "kick":      {"clip": "kick_run", "start_s": 0.10, "end_s": 1.15, "rate": 1.12, "contact": "foot"},
       "handpass":  {"clip": "hand_pass", "start_s": 0.15, "end_s": 1.05, "rate": 1.15, "contact": "hand"},
       # … sport-specific actions, contact is foot|hand|hand_reach|head_reach|hurley_bas|none
   }
   ACTION_SEED_BY_PROFILE["rugby"] = ACTION_SEED_RUGBY
   ```

2. **Register ball + sockets** in `sprite_forge/sforge/sport_profiles.py`:

   ```python
   PROFILES["rugby"] = {
       "ball": {"radius_m": 0.13, "clearance_m": 0.012},
       "sockets": [{"name": "ball_carry", "bone": "R_hand"}],
   }
   BALL["rugby"] = {"radius_m": 0.13, "clearance_m": 0.012}
   # stride curve optional: add to STRIDE_PROFILES if sport uses presentation stride scaling
   ```

3. Keep `schema` at `sforge.motion_sidecar/1` — additive keys (`sockets`, new
   actions, new clip names) are ignored by older readers. Bump schema only for
   breaking required-field changes.

## 2. Generate sidecars and fixtures

```bash
# analyse an existing rig + clips GLB (52-joint shared rig, any new mesh)
python sprite_forge/forge.py motion-sidecar path/to/rugby_player.glb --profile rugby
# writes rugby_player.motion.json with provenance (source_glb + source_sha256) + content_sha256

# validate
python sprite_forge/forge.py motion-sidecar path/to/rugby_player.glb --check rugby_player.motion.json

# add a conformance fixture (redistributable, no GLB): copy the generated sidecar,
# trim to 2-3 clips + 1-2 actions, keep provenance + content_sha256, put in
# tests/fixtures/sidecar_conformance/rugby_minimal.motion.json
python3 -c "import json,sys; sys.path.insert(0,'sprite_forge'); from sforge.motion_sidecar import with_hash, validate; d=json.load(open('rugby_player.motion.json')); print(validate(d))"
```

Fixture must pass `sforge.motion_sidecar.validate()` and carry valid
`content_sha256`. Keep it small (<5 KB) so CI stays fast and no Meshy creds
are needed.

## 3. Consume without changing shared readers

### C (Gaelic/Hurling style)

```c
// Hurling_3d/src/main.c pattern — no shared code change
#include "motion_sidecar.h" // shared/gaa/motion_sidecar.h
MotionSidecar ms;
if (!motion_sidecar_load("assets/models/rugby_player.motion.json", &ms) ||
    !motion_sidecar_source_matches(&ms, glbPath)) {
    // fallback to compiled-in constants — existing behaviour
    return;
}
// use only presentation fields your sport needs:
// ms.ball_radius / ms.ball_clearance (presentation offset, not sim physics)
// ms.action_contact_frame[i], ms.action_contact_bone[i]
// ms.has_fingers / ms.fingers, ms.socket_* if rig has them
// ignore unknown sport's actions/clips — additive safety
```

Add sport-specific negatives to `shared/gaa/tests/sidecar_conformance_tests.c`
if desired, but the shared test already covers the corpus generically.

### TypeScript (Aussie style)

```ts
// aussies_rules_3d/tests/sidecarConformance.spec.ts pattern
const d = JSON.parse(readFileSync(`tests/fixtures/sidecar_conformance/rugby_minimal.motion.json`, 'utf8'));
expect(d.schema).toBe('sforge.motion_sidecar/1');
expect(d.provenance.profile).toBe('rugby');
// compare clip/action IDs, stride/cadence, contacts within tolerances in README.md
```

No `shared/arena_motion/` change is needed — that layer owns feature
extraction, not sidecar parsing.

## 4. Negative fixtures

Add one file per failure mode to `tests/fixtures/sidecar_conformance/`
(see `README.md` table — malformed, bad_hash, bad_version, missing_clip,
bad_range, rig_mismatch). Each must have a valid `content_sha256` over its
payload so failure is via `validate()` semantics, not hash mismatch (except
`bad_hash.json` which intentionally mismatches). New sport can reuse the same
templates: copy `bad_version.json` and set `provenance.profile: rugby` + new
`source_glb`.

## 5. Prove determinism (AC5)

Run the existing harness — it already covers new fixtures generically:

```bash
python3 tests/test_sidecar_conformance.py
python3 tests/test_sidecar_determinism.py   # AUTH invariant, sim_hash identical
cc -std=c99 shared/gaa/tests/sidecar_conformance_tests.c -o /tmp/c && /tmp/c tests/fixtures/sidecar_conformance
npm --prefix aussies_rules_3d exec -- vitest run tests/sidecarConformance.spec.ts
```

Add your sport's `rugby_minimal.motion.json` to `POSITIVE` lists if you want
it in the same CI gate — or keep it in a separate optional job. Do **not**
let presentation metadata change sim events: show `build/determinism-proof.json`
`sim_hash` unchanged after loading your sidecar (see `tests/test_sidecar_determinism.py`).

## 6. Visual recipes + CI

* Add a section to `docs/sidecar/VISUAL_CAPTURE_RECIPES.md` for your sport's
  core actions (kick, pass, catch equivalents) with `--sidecar` + `--seed`
  + `--frames` commands and contact-frame checks.
* Update `.github/workflows/sidecar-conformance.yml` `paths` to include your
  model path if you check it in; otherwise no workflow change is needed — the
  fixture-based job already runs without GPU/creds.
* Machine report `build/conformance-report.json` will automatically list your
  fixture if added to `POSITIVE`; keep `schema: sidecar-conformance-v1`.

## 7. Checklist for the PR that adds a sport

- [ ] `sport_profiles.py` + `motion_sidecar.py` profile entry, ball/sockets,
      no shared reader edits
- [ ] `*.motion.json` checked in or fixture added to `tests/fixtures/sidecar_conformance/`
- [ ] `validate()` passes, `content_sha256` reproducible
- [ ] C and TS conformance tests pass on same corpus (or sport-specific job)
- [ ] `test_sidecar_determinism.py` still proves no sim drift
- [ ] Visual recipe documented, human review logged separately
- [ ] `ADDING_FOURTH_SPORT.md` updated if new pattern emerges

## Why this is safe

* **Additive keys are ignored** — old Gaelic/Hurling binaries load a rugby
  sidecar and simply ignore unknown actions/sockets (`MOTION_SIDECAR_SCHEMA.md`).
* **Missing keys fallback** — rig without finger joints omits `fingers_*`
  (hurling); C checks `has_fingers` before using them.
* **Hash is over canonical JSON** — any tamper is caught by `content_sha256`
  before values are used.
* **No sim coupling** — `loadMotionSidecar()` only writes presentation state;
  `game.ball`, possession and scoring remain on `GAME_BALL_REST` / `ballClear`
  compiled defaults unless the sport explicitly opts in (and then only for
  presentation offset).

Contact `sprite_forge/` owners for a profile review before bumping `schema`.
