# Sidecar conformance fixtures (sforge.motion_sidecar/1)

Redistributable, no GLB, no Meshy creds — same 5 JSON consumed by Sprite Forge, Gaelic C, Hurling C and Aussie TS.

## Positive (must validate + load)

| fixture | sport | clips | actions | notes |
|---|---|---|---|---|
| `gaelic_minimal.motion.json` | gaelic | idle, jog, kick_run, hand_pass | kick→kick_run foot 20, handpass→hand_pass hand 12 | ball 0.11/0.012, stride 1.75/1.0/6.0, fingers 22/23/25/24/26 +10/+20 |
| `hurling_minimal.motion.json` | hurling | idle, strike_overhead | kick→strike_overhead hurley_bas 18 hurley | sliotar 0.0365/0.012, no stride, no fingers, sockets helmet/hurley_grip/hurley/ball_carry |
| `aussie_minimal.motion.json` | aussie | idle, kick_run | kick→kick_run foot 20 foot_r | ball 0.11/0.012, stride, fingers, socket oval_ball_carry |

All three carry `schema sforge.motion_sidecar/1`, `provenance.{tool,source_glb,source_sha256,profile}`, `content_sha256` over payload (without the field), and pass `sforge/motion_sidecar.validate()`.

## Negative (must reject / fallback)

| fixture | failure |
|---|---|
| `malformed.json` | truncated JSON — exporter and both C readers report `ok:false` / fallback to compiled-in constants |
| `bad_hash.json` | `content_sha256` != `content_hash(payload without field)` — same rejection |

## Tolerances

* **Exact-match:** `schema`, `provenance.profile`, clip/action IDs, bone names (`contact_bone`, socket `name`/`bone`), `contact` kind (`foot`/`hand`/`hurley_bas`/`none`), `provenance.source_glb` basename, `tracked` bone keys.
* **Numeric tolerances:** `ball.radius_m` ±0.0001, `clearance_m` ±0.0001, `stride_m` ±0.001, `cadence_spm` ±0.5, `contact_time_s` ±0.01, `scale_max` ±0.001.
* **Ranges:** `ball.radius_m` 0.03..0.20, `clearance_m` 0.012..0.06, `contact_frame` 0..`frames`-1, foot contacts `[a,b]` with `0<=a<=b<frames`.

No private stills, no rig images, no external URLs.
