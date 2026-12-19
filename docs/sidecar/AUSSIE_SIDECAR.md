# Aussie motion sidecar consumption (#921)

Aussie Rules 3D's TypeScript runtime consumes the canonical Sprite Forge
sidecar (`sforge.motion_sidecar/1`) through a typed strict reader and applies
its values to presentation clip metadata. TypeScript stays the browser
runtime — no C/WASM rewrite.

## Canonical flow

```
sprite_forge (forge.py motion-sidecar --profile aussie <model>.glb)
        │  writes  <model>.motion.json   (content_sha256 = integrity digest)
        ▼
public/assets/afl_player.motion.json    (shipped, generated through Sprite Forge)
        ▼
src/motion/sidecar.ts   parseMotionSidecar(json, rawText)   ← strict, fail closed
        ▼
applySidecarToClipMeta(clips, sidecar)  ← atomic, gradual per-clip overlay
        ▼
MotionEngine / ClipMeta (presentation)  ← afl_motion.json remains the fallback
```

`src/render/motionBinding.ts` fetches the sidecar **optionally**: absent →
the `afl_motion.json` manifest stands; invalid → the sidecar is rejected
wholesale (one console warning) and the manifest stands. Invalid data can
never partially populate the runtime database.

## TS / C boundary

| Concern | TypeScript reader | C reader (`shared/gaa/motion_sidecar.c`) |
|---|---|---|
| schema/version | fail closed on anything but v1 | same |
| content hash | recomputed over the compacted raw text (byte-compatible) | same |
| unknown optional fields | preserved in `extras` | tolerated (skipped) |
| unknown clip/action refs | **rejected** (strict runtime consumer) | raw reader loads (consumers gate) — AC4 delta, documented in `reviews/923-conformance/FEATURE_PARITY.md` |
| bone/socket names | validated vs vocabulary + rig tracked joints | consumers validate at their boundary (Hurling `motion_meta`) |
| deprecated contact kinds | rejected with replacement named | rejected (unknown kind) |
| contact alias `hurley` | resolves to `hurley_bas` | same |
| `contact_frame == -1` iff `contact == none` | enforced | enforced at consumer level |

Intentional semantic differences are pinned in
`aussies_rules_3d/tests/sidecarReader.spec.ts` ("declared semantic
differences" block). Documented tolerances for shared-fixture parity:
times ±0.01 s, ball radius ±0.0001 m, contact fractions exact
(`contact_time_s / duration_s`).

## Migration mapping

Engine actions map to sidecar action rows **where available**
(`AUSSIE_ACTION_TO_SIDECAR` in `src/motion/sidecar.ts`): `kick→kick`,
`handball→handpass` (vocabulary alias), `mark/spoil/ruck→` their own
vocabulary names (rows appear as the corpus grows); `run/turn` are locomotion
clips (no action rows) and `fend-off/recovery` have no sidecar vocabulary
entry — mapped as `null`, never invented.

Per-clip overlay (only fields the sidecar carries change):
- `duration` ← `clips[].duration_s`
- `contactFraction` ← `contact_time_s / duration_s` from the clip's
  contact-bearing action row; **clips without contact data keep `-1`** — the
  17 owned `mz_aussie_*` clips' missing contact stays missing; contact frames
  are never fabricated
- `footPlantFrames`/`footPlantSides` ← `clips[].foot_contacts` (phase = range
  midpoint / (frames − 1), `foot_l→Left`, `foot_r→Right`)

Everything else (category, ballState, root velocities, preferred speeds,
tags, boneCount, loop) is untouched — gradual per-field migration.

## Boundary: rules and outcomes

The sidecar is **shared authored data** only. Sport rules, contest policy,
ball outcomes and simulation timing stay in Aussie game code; the reader's
validation denies law/scoring/outcome keys. The overlay writes only ClipMeta
presentation fields; the 24-dim feature database and match sim are untouched
(existing determinism suites — `aiMatchAb`, `aiOutcomeCollect` — stay green).

## Evidence

`tests/sidecarReader.spec.ts` (26 checks): shipped `afl_player.motion.json`
end-to-end (generated through Sprite Forge: 49 clips / 15 actions / sockets /
stride), digest vectors, shared-fixture parity, absent/invalid/version/hash/
clip/contact/socket negatives, alias + deprecated handling, no-fabricated-
contact, atomic overlay, action mapping, and the rules/outcome key scan.
Run with `npm test` and `node scripts/check.mjs`.
