# Gaelic squad model provenance

## Current players

`gaelic_player.glb` is written by `tools/build_sforge_players.py` from the fifteen footballers in
`sprite_forge/library_owned/src/meshy/fitted/squad52` (`index.json` there lists each source, triangle count and hash). They
come from the generated heroes `meshy/hero/gaelic/v0-v8` and `meshy/hero/hurling/v0-v5`: AI-generated, fictional, no real
likeness, crest, sponsor or brand, `LicenseRef-Owned-Meshy`. `gaelic/v5-v8` were generated on 28 Dec 2026 (160 credits); sports-brand marks Meshy had put on two of the kits were painted out, and the fitted players wear the game's own kit. On 29 Dec 2026 the fifteen were refitted so that the chest and neck go with the spine and the shoulder with the collar bone when an arm goes up; shapes, faces and clips are unchanged. Later that day they were refitted again so that the skin beside the collar goes with the shirt.

The skeleton (CC0 MakeHuman, 52 joints) and all 97 clips are copied unchanged from the previous file, so contact times,
motion sidecar and simulation are the same. Kit sheets are painted by `tools/paint_kit_sheets.py`.

Everything below describes the earlier MakeHuman squad, kept for the history of the skeleton and clips.

# History

The squad GLB here was imported from the Gaelic Football 3D asset in
[Sprite Forge integration PR #398](https://github.com/pronane/c_games/pull/398),
at commit `f289c1b9dff93d5081e32218ba9c4ee87373e5cd` (an open PR at the
time of import). Its SHA-256 is
`522e9008aedfa09f3d889054cbebbadc818171db295ca42ea7a20441be9028e4`.

Compared with the previously shipped squad, this is the same 95 meshes,
nine `.parts` variants, 52-joint skin, and original 32 animation definitions;
the original binary buffer is unchanged as a prefix. It appends 65 animation
clips generated from Sprite Forge's Meshy motion catalogue. The producer's
per-clip source paths, hashes, prompts and ownership/licence statement are in
`meshy_clips.json` from the same commit. Some source records exist only at that
upstream commit, not yet in this branch's Sprite Forge checkout.

Nine appended clips are now mapped to game actions by default via
`src/meshy_clips.h` (kick, free kick, kickout, ground kick, pickup, tackle,
bounce, catch and fall). `--no-meshy` keeps the original action clips, and a
missing optional clip falls back to its original action. These mappings were
added after the initial import. They need further contact, transition,
performance and rendered gameplay review. Startup detects contact and sets
rules-engine action timings from the selected animation, so changing a mapping
can affect action timing; the simulation still owns possession and ball flight.
The action motion matcher currently supports handpass and solo only.

Rebuilding just `gaelic_squad.py` uses the source template and will not
reproduce the 65 appended clips. `tools/add_meshy_clips.py` and the Sprite Forge
catalogues generate them; consult the source records and licence statement
before redistributing.

## AAA High-Poly & PBR Rebuild (`#690`)

`gaelic_player.glb` and `gaelic_player.parts` were rebuilt using
`aussies_rules_3d/tools/build_aaa_players.py --sport gaa` while preserving the
exact 52-joint MakeHuman skeleton, all 97 animation clips (32 original + 65
`LicenseRef-Owned-Meshy` clips), `v0_`..`v8_` identities, and MakeHuman kit UV
layout (`kit_home.png`..`kit_umpire.png`, `kit_normal.png`, `kit_rough_ao.png`):

- **Geometry**: Full 26,754-tri MakeHuman body topology restored from
  `assets/source/makehuman_template.glb`, hidden torso/pelvis/foot triangles
  culled, Red-Green adaptive curved Loop subdivision applied to coarse limbs
  and garments (`~42k` tris per look, within `45k` LOD0 budget), tailored
  short-sleeve athletic jersey + clean level shorts hem (`< 5 mm` L/R symmetry),
  and real 3D `LicenseRef-Owned-Meshy` laced studded boots
  (`sprite_forge/library_owned/src/meshy/props/boot/model.glb`).
- **Surface & Hair/Skin**: 2K `LicenseRef-Owned-Meshy` skin pores/veins/creases
  (`sprite_forge/library_owned/src/meshy/textures/skin/v0/`) transferred across
  `v0`..`v8` with 3D-projected groomed stubble/beards, alpha-bled lashes/brows,
  and dense sculpted strand hair cards (`88` meshes total in `gaelic_player.parts`).

## Photogrammetry-Grade Micro-Structure (#690 follow-up, sforge.photoscan v12)

- **Skin**: polygonal micro-plate relief with pores at plate junctions, oriented
  micro-wrinkle runs, cavity AO baked into the shared ORM, sebum-aware roughness
  (crevices glossier, crests matte), per-identity hemoglobin mottle and faint
  lentigines in every 2K albedo. Deterministic seeds; regenerate with
  `aussies_rules_3d/tools/build_aaa_players.py --sport gaa`.
- **Cloth**: the kit parts now carry their skin-tight source's MakeHuman-layout
  UVs again, so the raylib shader's `kit_*.png` + `kit_normal.png` +
  `kit_rough_ao.png` sampling works per-texel (it collapsed to a single texel
  while the UVs were lost). Thread-level scanned weave (knit jersey, twill
  shorts, ribbed socks) is blended into those runtime maps by
  `Gaelic_Football_3d/tools/kit_scan_maps.py` (2.84 MB of 4 MB budget).

## Team kit template repaint (owner-supplied white & red kit)

The owner's Meshy reference stills show a white jersey with red trim, red shorts and
white socks with a red band. The runtime never samples the GLB's own `kit` atlas: the
character shader swaps in `assets/textures/kit_home.png`, and `applyCountyKit()` in
`src/main.c` recolours just two regions of that template (blue-dominant texels take the
county primary, yellow-dominant texels take the county trim). The shorts UV islands sat
on plain white texels, so every county wore white shorts regardless of its palette, and
the template's primary region was dark enough that a white primary rendered mid-grey.

`tools/repaint_kit_template.py` fixes both in the template, with no shader or mesh change:

- the `v*_shorts` UV islands (76,910 texels, no overlap with the jersey islands) are
  repainted with the template's own trim yellow, so shorts follow the county trim:
  white shirt with red shorts for a white-and-red palette, navy with gold shorts for
  North Coast, and so on;
- the primary region is rebalanced so its median luminance is 1.0 instead of 0.52,
  which keeps the baked shading but lets a bright palette entry render as itself.

North Coast (the default home county) is now white & red, and the default away county
is River County (royal & white) so the two kits stay distinct. The county crest for
county 0 is red on white to match. Run `python3 tools/repaint_kit_template.py --check`
to verify coverage; it is idempotent.

## Skin textures stored as PNG

The nine `skin_v*` albedo textures were 2048 px JPEG. raylib 6.x is built without JPEG
support by default, so on those builds every player had plain white skin. They are now
1536 px indexed PNG, written by `tools/glb_skin_png.py` from the JPEG versions; texels no
mesh samples (hidden under the kit) are flat colour. Meshes, skin weights, animation clips
and the other textures are byte-identical to the previous file. Re-run the tool after any
rebuild with `build_aaa_players.py`, which writes JPEG skins.
