# Test fixtures

## `gaelic_squad_skintight.glb`

Frozen skin-tight tailor **source** squad used by `tools/test_tailor.py`.

- Derived from `Gaelic_Football_3d/assets/models/gaelic_player.glb` as it stood before the
  AAA Meshy rebuild (#690), i.e. commit `aff158c8` — the MakeHuman-based game skeleton with
  skin-tight painted clothes and bare-foot "boots" that the tailor pipeline cuts garments from.
- Slimmed with `sforge.tailor.replace_parts`: only the `v0_` / `v3_` `body`, `jersey`, `shorts`,
  `socks` and `boots` parts are kept, every embedded image is replaced by a 1x1 grey PNG, and the
  buffers are pruned. All 97 animation clips and the 52-joint skin are kept for the
  `replace_parts` / `clips_from` round-trip checks.
- Why frozen: since #690 the shipped Gaelic GLB carries tailor *output* (stood-off cloth, ribbed
  collars, real laced Meshy boots — closed meshes with no hem to cut), so it no longer satisfies
  the skin-tight source contract this test exercises.
- Provenance/licence: same as the source asset it was cut from — MakeHuman-derived body and kit
  (see `Gaelic_Football_3d/assets/models/MODEL_PROVENANCE.md`); no third-party textures remain
  (all images are stripped to 1x1 placeholders).
