# AFL stadium — AAA venue surface pass (#691 stadium half, v13)

## What shipped

`public/assets/stadium.glb` (the `tools/blender/gen_stadium.py` Blender model) now carries
photogrammetry-grade PBR surfaces baked by `tools/build_aaa_stadium.py`:

| surface family | materials | venuescan kind | tile |
| -------------- | --------- | -------------- | ---- |
| precast concrete | `concrete`, `concrete_dark`, `pad`, `dark` | `concrete` (aggregate speckle, formwork joint grooves, pour bands, rain-streak weathering) | 1.6–2.5 m |
| moulded seat shell | `seat`, `seat_alt` | `seat` (orange-peel grain, mould-flow lines, UV sun fade) | 1.2 m |
| corrugated roof | `roof` | `cladding/corrugated` (0.12 m ridge pitch, panel seams, rivets, rain streaks) | 2.4 m |
| painted box steel | `metal` | `cladding/painted` | 2.0 m |
| park turf | `grass_park` | `turf` (blade noise, dry patches) | 3.0 m |

Each family shares one 512² albedo / normal / ORM set (15 images); albedo sheets are neutral
tint multipliers, so every material keeps its authored `baseColorFactor` colour.  UVs are
box-projected in world metres over the node transforms, samplers REPEAT, and three.js picks
everything up through GLTFLoader with no runtime changes.  File: 2.69 MB → 5.76 MB (budget
9.5 MB).  Geometry, node names and transforms are untouched — the canopy/menu geometry
contracts still read the same model (Node-side specs load it texture-stripped through
`tests/stadiumGeometry.ts`, since Node has no browser image decode).

## Exact commands

    # synthesise + bake (deterministic; refuses to run on an already-baked GLB)
    python aussies_rules_3d/tools/build_aaa_stadium.py
    # verify without writing
    python aussies_rules_3d/tools/build_aaa_stadium.py --check
    # library gate (synthesis properties + the shipped bake)
    cd sprite_forge && python tools/test_venuescan.py

Requires numpy + pillow (same venv as the other sforge tools).

## Provenance & licensing

- Geometry: `tools/blender/gen_stadium.py`, authored in-repo (no external capture).
- Textures: 100 % procedural synthesis in `sprite_forge/sforge/venuescan.py` — seeded hash
  noise, no photographs, no scanned or third-party material libraries, no club/sponsor marks.
  Ad boards and screens were left untextured on purpose (fictional LED content is applied at
  runtime).
- Redistribution: owned outright; no AFL, club, stadium or sponsor rights implicated.

## Gates

- `sprite_forge/tools/test_venuescan.py` (CI: sprite-forge-tests) — determinism, tileability,
  band-limited detail, per-family feature checks, and the shipped GLB bake (textured
  materials, REPEAT samplers, size budget).
- `aussies_rules_3d/scripts/check.mjs` — GLB validity + full vitest suite stays green.
- `shared/arena_motion/runtime_inventory.json` — pinned SHA-256 for the baked file.

The Gaelic client received the same surface language in-shader (triplanar micro-detail for
concrete / seat shells / roof cladding in `Gaelic_Football_3d/src/stadium.c`, vertex-alpha
tags 252/251/250), so both games read the same venuescan material model.
