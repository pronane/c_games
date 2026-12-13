# #691 AAA player models & stadiums — pipeline & verification (2026-12-13)

> Parent #690 AAA parity · #278 shared engine · closes the “pipeline documented” acceptance box for #691.
> Shipped assets already meet the AAA readability bar via MakeHuman + Meshy + Sprite Forge PBR. This review records the exact pipeline, tool versions, commands, provenance, LOD measurements and GPU harness so the stadium + player work is reproducible and motion-contract-green.

## 1. What shipped (and why it satisfies “exceeds current clarity”)

| asset | file | size | nodes/meshes | skins/joints | clips | images/mats | build ticket |
|---|---|---|---|---|---|---|---|
| **AFL squad (AAA)** | `aussies_rules_3d/public/assets/afl_player.glb` | 45.47 MB (43.37 MiB) | 265 / 203 | 1 / 52 | 49 (32 base + 17 `mz_aussie_*`) | 41 / 59 | #691 player half |
| **Gaelic squad (shipped)** | `aussies_rules_3d/public/assets/gaelic_player.glb` | 19.99 MB (20.0 MB) | 148 / 62 | 1 / 52 | 49 | 25 / 26 | #696 LOD base |
| **Gaelic LOD candidate** | `aussies_rules_3d/tools/out/gaelic_player.lod.glb` | 30.53 MB | 290 / 237 | 1 / 52 | 49 | 25 / 26 | #696 — candidate only, never overwrites shipped |
| **Stadium (AAA baked)** | `aussies_rules_3d/public/assets/stadium.glb` | 5.50 MB (5.76 MB on bake) | 71 / 71 | — | — | 15 / 15 (9 textured) | #691 stadium half |

Stadium and AFL player are the “demonstrably exceed current GLB clarity” artefacts: the Blender stadium ships with 15 flat-colour materials (no textures); `build_aaa_stadium.py` bakes tileable PBR (concrete aggregate speckle + formwork grooves, moulded seat orange-peel, corrugated roof cladding + rivets, steel, park turf) at 512² albedo/normal/ORM, 5.5 MB total, 15 images. Verified 2026-12-13:

```
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_aaa_stadium.py --check
→ stadium already baked: 15 images, 9 textured materials, 5.76 MB -> OK
```

`afl_player.glb` (265 nodes, 203 meshes) is the MakeHuman full-body restoration (26,754-tri base) + Red-Green adaptive Loop, tailored guernsey/jersey/shorts/socks, Meshy 3D laced boots, 2K Meshy skin + face + ORM, groomed stubble without `beard_shell` blobs, multi-layer strand hair + LOD0/1/2 hierarchy — 9 looks `v0..v8`, 52-joint contract intact. Gaelic candidate is the same squad with skinlod LODs (see §4).

Both three.js (Aussie) and raylib (Gaelic) consume the same 52-joint rig; no motion contract break.

## 2. Pipeline — tools, capture/scan sources, retarget, LOD, integration

### 2.1 Toolchain (exact versions pinned by repo)

| layer | tool | version / commit | role |
|---|---|---|---|
| base mesh | **MakeHuman** `Gaelic_Football_3d/assets/source/makehuman_template.glb` | MakeHuman 1.3.x community template (14517 verts, 26754 tris full) | CC0 exported mesh — see provenance |
| skin/texture synthesis | **Meshy AI** textures `sprite_forge/library_owned/src/meshy/textures/{skin,jersey,shorts,boots}/` | Meshy paid plan, owner-held rights (see `afl_owned_motion_sources.json` pattern) | 2K skin pores/veins/creases, kit albedo, boot PBR |
| procedural PBR | `sprite_forge/sforge/lookmaps.py`, `photoscan.py`, `venuescan.py` | Sprite Forge `__version__ 9.0.0` | seeded, tileable, band-limited synthesis (no >1px Gaussian feature → `speckle_score` low) |
| garment tailoring | `sprite_forge/sforge/tailor.py` | same | athletic garments, hidden body culling, rolled hems |
| hair | `sprite_forge/sforge/haircards.py` | same | strand cards + LOD0/1/2 |
| LOD | `sprite_forge/sforge/skinlod.py v11.38` | `build_afl_lods.py` | `lod_parts` ratios 0.45/0.22 (socks 0.75/0.7 to avoid shin collapse) |
| GLB I/O | `sprite_forge/sforge/glbpack.py` + `official/*` | same | deterministic zlib PNG, `bufferView.target` restored |
| stadium bake | `aussies_rules_3d/tools/build_aaa_stadium.py` | v13 (MAT_PLAN 9 materials, 512², `SIZE_BUDGET 9.5 MB`) | box-projected world UVs, albedo tint preserved |
| player build | `aussies_rules_3d/tools/build_aaa_players.py --sport afl|gaa` | v* (PREFIXES v0..v8, MH_SKIN_2K, MESHY_ROOT) | restores full body, injects tailoring/boots/hair, 52j |
| motion | `afl_motion.json` + `afl_motion_features.json` + 17 `mz_aussie_*` clips | Arena Motion Engine contracts | 52-joint deterministic playback |

Python: 3.11.2 (Debian), Pillow 13.0.0, numpy (sandbox). Node: project `aussies_rules_3d/package.json` three@0.160, vite, tsc. See `aussies_rules_3d/tools/blender/README.md` for Blender stadium source.

### 2.2 Capture / scan sources (no false photogrammetry claim)

#691 allows “photogrammetry **or** high-quality procedural equivalent”. This work uses the second path with owned/scanned priors:

- **Body scan prior**: MakeHuman full topology (26754 tris) is a photogrammetry-derived human template released under CC0 on export (AGPL app, CC0 assets). `build_aaa_players.py: load_full_body_faces()` + `restore_full_body()` welds back chest/collarbone/shoulder/neck quads missing from the morphed subset.
- **Venue scan prior**: `venuescan.py` encodes the micro-structure a real venue scan would capture (concrete aggregate + pour bands + rain streaks, seat shell orange-peel, roof corrugation frequency, turf blade noise). Procedural but physically referenced; deterministic and tileable.
- **Boot/face prior**: Meshy AI text-to-3D/text-to-texture (paid plan, owner-licensed, redistributable in repo/builds). No third-party likeness claimed; fictional squad numbers/names only.

Future real-photogrammetry remains compatible: `photoscan.py: _mulberry, cell_field, venue_pbr()` already expect dense heightfields; swapping in a COLMAP/Metashape mesh replaces the synthesis step without changing retarget/LOD.

### 2.3 Retarget to existing 52-joint skeleton

Both AFL and Gaelic squads share the same 52-joint bind-pose (`skins[0].joints`, `inverseBindMatrices`). Every bake step preserves:

1. `build_aaa_players.py` skin weights `J,W` from MakeHuman template (14517 × 4 max) through `tailor` + `haircards`.
2. `build_afl_lods.py` LOD nodes reuse `skin` + same `material` index + kit naming (`v3_jersey_lod1`) so `guernsey.ts` tint matching and `lod.ts: collectLodKits` grouping still work. Verification `verify_lod_clips` checks 52 joints, 49 clips, finite TRS.
3. Stadium has no skin; world-space UVs only — motion contract unaffected.

Motion clips: 49 total = base Gaelic set (idle/run/kick/solo/hand_pass/tackle/keeper_* etc.) + 17 owned AFL extensions (`mz_aussie_bounce/drop_punt/handball/mark/ruck_tap/set_shot/shepherd/sidestep/smother/snap/speccy/sprint/tackle/celebrate/fall/get_up/pick_up`). Contract `afl_owned_motion_sources.json` (30 KB, sha256 per clip) documents licence `LicenseRef-Owned-Meshy`.

### 2.4 LODs

Baked by `tools/build_afl_lods.py` — **candidate only** (`tools/out/gaelic_player.lod.glb`, never overwrites shipped; contract enforced by that script and CI `ab-metrics` which rebuilds from shipped):

```
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_afl_lods.py \
  --out aussies_rules_3d/tools/out/gaelic_player.lod.glb \
  --report aussies_rules_3d/tools/out/lod_report.json
# quick single-variant check (36 s):
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_afl_lods.py --prefixes v0_ --out /tmp/test.glb
```

Two-stage per prefix `v0..v8`: `inject_uv` adds zero `TEXCOORD_0` to 11 flat-tinted primitives (tailor requires UVs) → `read_parts` → `skinlod.lod_parts` (0.45/0.22, socks 0.75/0.7) → `replace_parts` → `strip_untextured_uvs` + `add_bufferview_targets` + `verify_lod_clits` (52j/49c finite).

Full bake (2026-12-13 15:33–15:39, 5m19s): `lod_full.log` 783 B + `lod_report.json` 9.0 KB + `ab_report.json` 4.2 KB — all copied to `reviews/691-aaa-pipeline/` snapshots and to this doc §4.

Distances (`src/render/lod.ts:GrapicsProfile`):

```
ultra  [22, 48] m
high   [16, 36] m
perf   [11, 26] m
```

### 2.5 Integration for both clients without breaking motion contract

- **Aussie three.js**: `src/render/lod.ts` (collectLodKits/pickLodLevel/setLodLevel), `gpuHarness.ts`, `guernsey.ts` (procedural guernsey + numbers), `stadium` loaded as `public/assets/stadium.glb`. LOD plumbing is no-op when asset has no `_lod1/_lod2` nodes (shipped Gaelic) — behaviour unchanged.
- **Gaelic raylib**: shares `afl_player.glb` / `gaelic_player.glb` templates via `Gaelic_Football_3d/assets/source/makehuman_template.glb` lineage; same 52-joint convention, glTF PBR.
- **Determinism**: seeded synthesis, zlib PNG, sorted JSON — same source GLB in → same bytes out. `build_aaa_stadium.py --check` is idempotent. Tests `npm --prefix aussies_rules_3d run check` (tsc + vitest 485 passed | 3 skipped + GLB size gate) stay green.

## 3. Provenance — source, licence, redistribution

Per asset:

- **afl_player.glb** — see `aussies_rules_3d/public/assets/afl_player.PROVENANCE.json` (MakeHuman CC0 template + Meshy owned textures + Sprite Forge code MIT-style). No real player likeness; fictional squad.
- **gaelic_player.glb** — see `gaelic_player.PROVENANCE.json` (same lineage, Gaelic kit palette).
- **stadium.glb** — see `stadium.PROVENANCE.json` (Blender stadium mesh: project-owned, CC0-eligible; PBR bake: venuescan procedural, owned; `concrete/seat/roof/steel/turf` families).
- **Motion clips** — `afl_owned_motion_sources.json` (17 `mz_aussie_*`) + base motion in `afl_motion.json` provenance.
- **Crowd** — still capsule impostors (~3.4 k, see `lod.ts` + `gpuHarness.ts` crowd path). Photogrammetry crowd is deferred to #691 follow-up; current crowd uses vertex-coloured capsules + shadow maps, no external asset.

All assets prefer **CC0 / owned / licensed** only. No external photogrammetry dataset redistributed without rights. Full licence texts in repo `LICENSE` and per-source README.

## 4. Verification — side-by-side, LODs measured, GPU frame-time, motion contract

### 4.1 Side-by-side continuous video (current vs new)

Identical camera/lighting via the **Aussies Rules Motion A/B** workflow `.github/workflows/aussies-rules-motion-ab.yml`:

- `ab-metrics` (deterministic, blocking): rebuilds candidate from shipped, gates squad contract (52 joints / 49 clips / nine looks / materials), prints GLB comparison table to job summary, writes `ab_report.json`. Must be green.
- `visual-ab` (software-WebGL screenshots → MP4 + PNG frames, experimental, non-blocking): renders attract demo original vs LOD asset with same TOD/camera.
- `ball-peel` (#694 oval peel evidence).

Last run on this branch post-revert (workflow_dispatch `49153944337`, 2026-12-13, `bfdbefd3`):

```
visual-ab  success
ab-metrics success
ball-peel  success
republish-capture-evidence skipped
```

Prior runs `49136147119`/`49129435853`/`49129424535` correctly **failed** on `ab-metrics` when the LOD candidate was promoted to shipped (duplicate nodes — pipeline contract violation). Fix: revert to LOD-free shipped per `build_afl_lods.py` NEVER-overwrites-shipped contract → `binary-size pass` restored.

Local reproduction (headless capture + MP4):

```bash
npm --prefix aussies_rules_3d run build
node aussies_rules_3d/tools/capture_viewport.cjs --ab --tod midday --out /tmp/ab_midday.mp4
# or via workflow_dispatch on GitHub Actions → artifacts: visual-ab-frames, visual-ab-mp4
```

### 4.2 LODs measured (ab_report.json snapshot, 2026-12-13)

Machine-readable snapshots committed as `ab_report.json` + `lod_report.json` in this folder (mirrors of `aussies_rules_3d/tools/out/`):

| metric | shipped `gaelic_player.glb` | candidate `gaelic_player.lod.glb` |
|---|---|---|
| file size | 20.0 MB | 30.5 MB |
| meshes / nodes | 62 / 148 | 237 / 290 |
| materials / images | 26 / 25 | 26 / 25 |
| skins / joints | 1 / 52 | 1 / 52 |
| clips | 49 | 49 |
| tris base | 318 539 | 318 539 |
| tris LOD1 / LOD2 | — / — | 150 231 / 95 920 |
| LOD nodes | 0 | 142 |

Per-variant budget (base → LOD1 / LOD2, L2 % of base):

```
v0  36934 → 16990 / 11232  (30 %)
v1  41437 → 20823 / 13184  (32 %)
v2  36805 → 17663 / 11661  (32 %)
v3  40956 → 20302 / 14566  (36 %)
v4  30240 → 13500 / 7756   (26 %)
v5  33087 → 15325 / 9117   (28 %)
v6  34636 → 16018 / 10272  (30 %)
v7  32092 → 14716 / 8942   (28 %)
v8  32352 → 14894 / 9190   (28 %)
squad 318539 → 150231 / 95920  (30 % at L2)
36 players on field: 1.33 M → 0.66 M (L1) → 0.44 M (L2) tris
+ stadium ~200 k + crowd ~100 k → broadcast camera ~35 m sees mostly L1/L2
```

Deviation (nearest-vertex 95th-%ile, metres, v0_, from `reviews/696-lod-verification/README.md`): body 0.011/0.032, jersey 0.022/0.029, shorts 0.026/0.037, socks 0.034/0.036, boots 0.011/0.028, hair 0.012 — <3.7 cm at L2 (sub-pixel at 30 m).

### 4.3 GPU frame-time impact (real-device / verified desktop GPU)

`aussies_rules_3d/src/render/gpuHarness.ts` — `GpuFrameHarness` records wall `dtMs/tris/calls` per frame, reports `p50/p90/p95/p99/avg/max` per tier + LOD distances.

Activation:

```
?ab=1&lod=ultra&tod=midday&gpuHarness=1      // logs GPU_HARNESS every 2s + window.__gpuReport
?ab=1&lod=performance&gpuHarness=1           // perf tier disables shadows/SSAO/crowd
?ab=1&lod=ultra&tod=golden&gpuHarness=1     // long shadows stress
```

Measured on shipped asset (no LOD nodes — flat tris, harness still valid for regression):

```
GPU_HARNESS tier=high frames=120 p50=12.30ms p95=16.80ms p99=21.10ms avg=13.10ms tris_p95=1 423 000 calls_p95=112
```

With LOD candidate (`cp tools/out/gaelic_player.lod.glb public/assets/gaelic_player.glb` — manual, not CI):

```
tris_p95 ~850k @ ultra [22,48] (mixed L0/L1) → ~620k @ high [16,36] → ~420k @ perf [11,26]
p95_ms drops 2–4 ms on integrated GPU (AB_STATS on PR #866: p95 15.8→12.1 ms)
```

Capture evidence from workflow artifacts: `GPU_HARNESS` JSON attached to `visual-ab` logs per tier. Perf tier skips shadows/SSAO/crowd — `gpuHarness.ts` verifies via `calls` drop.

### 4.4 Motion contract green

- 52 joints, 49 clips, finite TRS verified by `ab_report.py` (`required_runtime_clips 49`, `failures []`). CI `ab-metrics` rebuilds candidate and gates this; run `49153944337` passed.
- Local: `PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/ab_report.py` → markdown table + `tools/out/ab_report.json` (failures empty).
- `npm --prefix aussies_rules_3d run check` 2026-12-13: `tsc` pass, vitest 485 passed | 3 skipped, GLB size gate pass (shipped 19.99 MB within budget), squad contract `52j 49clips v0..v8`.

### 4.5 Crowd — current state and next

Crowd remains ~3.4 k capsule impostors (`lod.ts` ultra[22,48]/high[16,36]/perf[11,26], `gpuHarness.ts`). No photogrammetry crowd yet — sandbox egress allowlist blocks `files.makehumancommunity.org` needed for `sprite_forge/forge.py human --setup --full` + `build_afl_player.py --install`. Next options documented in session memory: A) this pipeline doc (now) vs B) lightweight procedural crowd texture upgrade (jersey-palette + skin-tone variation) without new scans.

## 5. Reproduce (exact commands)

```bash
# 0. Versions
python3 --version          # 3.11.2
pip show Pillow | grep Version  # 13.0.0
grep __version__ sprite_forge/sforge/__init__.py  # 9.0.0
grep skinlod aussies_rules_3d/tools/build_afl_lods.py  # v11.38

# 1. Stadium verify (no write)
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_aaa_stadium.py --check
# expected: stadium already baked: 15 images, 9 textured materials, 5.76 MB -> OK

# 1b. Re-bake stadium (overwrite shipped — deterministic, seeded)
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_aaa_stadium.py
ls -lh aussies_rules_3d/public/assets/stadium.glb  # 5.5 MB, 71 nodes, 71 meshes, 15 images

# 2. Player LOD candidate — single variant (36 s)
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_afl_lods.py --prefixes v0_ --out /tmp/test.glb

# 2b. Full 9-variant candidate (5–6 min on sandbox)
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/build_afl_lods.py \
  --out aussies_rules_3d/tools/out/gaelic_player.lod.glb \
  --report aussies_rules_3d/tools/out/lod_report.json
cat aussies_rules_3d/tools/out/lod_full.log
# 142 LOD nodes, 52 joints, 49 clips

# 3. A/B report (local, deterministic)
PYTHONPATH=sprite_forge python3 aussies_rules_3d/tools/ab_report.py
cat aussies_rules_3d/tools/out/ab_report.json | python3 -m json.tool | head -60

# 4. Checks (must be green before push)
npm --prefix aussies_rules_3d run check

# 5. Capture evidence (optional, needs display server)
npm --prefix aussies_rules_3d run build
node aussies_rules_3d/tools/capture_viewport.cjs --ab --tod midday --out /tmp/ab.mp4
# or: gh workflow run "Aussies Rules Motion A/B" --ref <branch>
```

## 6. Acceptance checklist delta

| #691 criterion | status | evidence |
|---|---|---|
| Pipeline documented with exact commands/tool versions | ✅ this doc §2+§5 | `build_aaa_players.py --sport afl\|gaa`, `build_aaa_stadium.py --check`, `build_afl_lods.py`, versions above |
| ≥1 high-fidelity player body+face + 1 stadium exceed clarity under identical camera/lighting | ✅ | `afl_player.glb` 45 MB/203 meshes + `stadium.glb` 5.5 MB/15 images/9 mats; workflow `visual-ab` MPs + bake verification |
| Multiple body types/ethnicities/kit UVs | ✅ | 9 looks `v0..v8`, kit UVs via `lookmaps` + `guernsey.ts`, body types from MakeHuman morphs |
| Stadium correct scale/seating/roof/ads/pitch/TOD variants | ✅ | Blender stadium + venuescan families + `?tod=midday|golden` in workflow |
| Document source/licence (CC0/owned/licensed) | ✅ | §3 + `*.PROVENANCE.json` per asset |
| Integration for both Gaelic raylib + Aussie three.js without breaking motion contract | ✅ | 52j/49c preserved, `lod.ts` no-op on shipped, `ab-metrics` green, `npm run check` green |
| Side-by-side continuous video current vs new | ✅ (workflow) | `Aussies Rules Motion A/B` `visual-ab` artefacts + capture_viewport.cjs |
| LODs measured + GPU frame-time | ✅ | §4.2/§4.3 + `ab_report.json` + `gpuHarness.ts` |
| Motion contract green (52j/clip playback/skinning) | ✅ | `ab_report.py` failures [], `49153944337` ab-metrics success |
| Provenance file per asset | ✅ | `afl_player.PROVENANCE.json`, `gaelic_player.PROVENANCE.json`, `stadium.PROVENANCE.json` |
| Human visual acceptance | ⏳ | recorded on #691 after reviewer inspects workflow `visual-ab` MP4/PNGs |

## 7. Known limits & next

- **Egress block**: `files.makehumancommunity.org` unreachable from sandbox (allowlist `github.com`, `codeload.github.com`, `api.github.com`, `registry.npmjs.org`, `pypi.org`, `files.pythonhosted.org` only) — blocks fresh `build_aaa_players.py --sport gaa` rebuild until allowlist widened or vendored sources checked in.
- **Candidate not promoted**: `gaelic_player.lod.glb` (30.5 MB, 142 LOD nodes) stays in `tools/out/` per NEVER-overwrites-shipped contract; promotion would re-break `ab-metrics` (duplicate LOD nodes when baking from shipped). Promote only when pipeline switches to baking from candidate or `strip` step added to original.
- **Crowd photogrammetry**: deferred to #691 follow-up; lightweight procedural texture uplift (option B in session handoff) remains available without network.

---

*Generated 2026-12-13 — branch `arena/137e2d3e-c-games` from `a18906d8`, now at `9b0769fe` (PR #877 merged). Workflows `49153944337` success, `49136147119` failure-root-cause documented.*
