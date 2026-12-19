# Sidecar conformance fixtures (sforge.motion_sidecar/1)

Redistributable, no GLB, no Meshy creds — same JSON corpus consumed by Sprite Forge, Gaelic C, Hurling C and Aussie TS.

## Positive (must validate + load on all consumers)

| fixture | sport | clips | actions | notes |
|---|---|---|---|---|
| `gaelic_minimal.motion.json` | gaelic | idle, jog, kick_run, hand_pass | kick→kick_run foot 20, handpass→hand_pass hand 12 | ball 0.11/0.012, stride 1.75/1.0/6.0, fingers 22/23/25/24/26 +10/+20 |
| `hurling_minimal.motion.json` | hurling | idle, strike_overhead | kick→strike_overhead hurley_bas 18 hurley | sliotar 0.0365/0.012, no stride, no fingers, sockets helmet/hurley_grip/hurley/ball_carry |
| `aussie_minimal.motion.json` | aussie | idle, kick_run | kick→kick_run foot 20 foot_r | ball 0.11/0.012, stride, fingers, socket oval_ball_carry |
| `locomotion.motion.json` | gaelic | idle, walk, jog, sprint, turn, stop | sprint→sprint foot 7, stop→stop foot 14, **turn→turn contact none / frame −1** (explicit missing-contact) | full locomotion set from the corpus brief |
| `alias_hurley.motion.json` | hurling | idle, strike_overhead, handpass | kick→strike_overhead **contact `hurley` (alias of `hurley_bas`)**, handball→handpass (alias of `handpass`) | #922 alias resolution — all readers accept |
| `deprecated_contact.motion.json` | hurling | idle, strike_overhead | kick→strike_overhead contact **`hurley_speed` (deprecated)** | #922 negative: exporter + C reject with migration hint; vocabulary validator names `hurley_bas` |
| `invalid_socket.motion.json` | hurling | idle, strike_overhead | as hurling_minimal | sockets `[{rocket_pack, tail_fin}]` — vocabulary rejects the unknown role; readers are deterministic (tolerant) |
| `missing_socket.motion.json` | hurling | idle, strike_overhead | as hurling_minimal | `sockets: []` — required sockets absent **by declaration**; absence is data, never fabricated |
| `unknown_optional.json` | gaelic | same as gaelic_minimal | same | + `future_optional_feature`, `future_action_flag`, `future_clip_hint` — additive keys are ignored, must still validate |

All carry `schema sforge.motion_sidecar/1`, `provenance.{tool,source_glb,source_sha256,profile}`, `content_sha256` over canonical JSON (field excluded), and pass `sforge/motion_sidecar.validate()` + `motion_sidecar_load()`.

## Negative (must reject / fallback deterministically)

| fixture | failure | Python `validate()` | C `motion_sidecar_load()` | TS |
|---|---|---|---|---|
| `malformed.json` | truncated JSON | `json.loads` throws | `load` returns 0 | `JSON.parse` throws |
| `bad_hash.json` | `content_sha256` != `content_hash(payload without field)` — hash is 0…0 | `validate` ok but hash mismatch → rejected by `load` | `load` rejects (hash mismatch) | hash check fails |
| `bad_version.json` | `schema` = `sforge.motion_sidecar/2` (unsupported required version) | `schema must be sforge.motion_sidecar/1` | `load` rejects (schema) | schema check fails |
| `missing_clip.json` | action `phantom_kick` → `clip: not_a_clip` not in `clips` | `action phantom_kick references unknown clip not_a_clip` | **loads** (C does not parse `clips`; documents AC4 delta — C only validates what it consumes) | Python-equivalent check would reject |
| `bad_range.json` | `ball.radius_m` 0.5 >0.20, `contact_frame` 999 ≥ frames, `foot_contacts` [0,99] ≥ frames | `ball.radius_m out of range`, `contact_frame out of range`, `clip jog foot contact range invalid` | `load` rejects via `ball_radius` bounds (0.02..0.20) | range checks fail |
| `rig_mismatch.json` | `fingers_named.left.thumb` missing, `fingers_indexes` incomplete | `fingers_missing left.thumb`, `finger_indexes_incomplete …` | `load` rejects (has_fingers check) | same |

All negatives produce deterministic errors regardless of load order; unknown_optional proves additive tolerance. Layer split (#922): `deprecated_contact` is rejected by exporter + C reader AND the vocabulary validator; `invalid_socket` is rejected by the vocabulary validator while readers stay deterministic (tolerant — sockets are opaque to them), and `missing_socket` shows explicit absence accepted everywhere.

## Tolerances

* **Exact-match:** `schema`, `provenance.profile`, clip/action IDs, bone names (`contact_bone`, socket `name`/`bone`), `contact` kind (`foot`/`hand`/`hurley_bas`/`none`), `provenance.source_glb` basename, `tracked` bone keys.
* **Numeric tolerances:** `ball.radius_m` ±0.0001, `clearance_m` ±0.0001, `stride_m` ±0.001, `cadence_spm` ±0.5, `contact_time_s` ±0.01, `scale_max` ±0.001.
* **Ranges:** `ball.radius_m` 0.03..0.20, `clearance_m` 0.012..0.06, `contact_frame` 0..`frames`-1 (exactly `-1` when `contact` is `none` — the explicit missing-contact case; `none` with any other frame is rejected), foot contacts `[a,b]` with `0<=a<=b<frames`.

No private stills, no rig images, no external URLs.
