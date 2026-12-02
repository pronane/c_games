# Sprite Forge / shared motion rebuild

> **Historical snapshot:** Superseded for current test counts (`337` Vitest tests) and `npm audit` findings by [`CURRENT_STATUS.md`](./CURRENT_STATUS.md) (the 5 baseline `npm audit` findings are now resolved to `0` vulnerabilities via `vitest@^5.1.2` and `electron@^45.6.0`).

Dependency snapshot: `origin/main` at `9495eb3` (fetched for this rebuild).
Sprite Forge and `shared/arena_motion` files were refreshed from that snapshot;
existing Aussie Rules gameplay changes were preserved. No commit/push performed.

## Changes reviewed

- Sprite Forge v11.41 adds owned Meshy motion libraries, including 17 Aussie
  Rules moves; the pack prefers available imported motions over procedural fallbacks.
- Meshy-specific skeleton recognition, motion licensing/training tags, GLTF loop
  handling and clip appending have accompanying tests.
- Shared motion adds contact-drift, direction/quaternion, guarded fade and rigid
  pose-rebasing helpers plus offline skinned-mesh diagnostics. These are optional
  presentation/diagnostic primitives, not a new gameplay simulation.

## Rebuild and tests

- `ELECTRON_SKIP_BINARY_DOWNLOAD=1 npm ci`: dependency installation succeeded.
- `npm run check`: all five checks pass, **190 tests**; production `dist/` rebuilt.
- Existing squad contract: 52 joints, 32 clips, nine looks, valid GLBs.
- `tools/build_afl_motion_clips.py`: all 11 AFL candidate clips pass QA;
  candidate GLB round-trips with 43 total clips. Candidate remains in ignored
  `tools/out/gaelic_player.afl.glb`, not installed over the shipped squad.
- `tools/build_afl_motion_features.py`: rebaked 32-clip manifest and 1,273 x 24
  feature table; no tracked asset differences after rebake.
- Portable shared C suite passes with C99, `-Wall -Wextra -Werror`.
- Sprite Forge Meshy suite: 18 passed, zero failed (76 shipped owned clips).
- Aussie pack motion QA: 21/21 pass. Foot-sliding warnings remain; a pass is
  not a claim that motion is visually natural.
- GLTF loop, append-clips and motion-tags regression suites pass.
- Seeded 60-second simulation audits pass as part of the test suite. Live seconds
  for seeds 11/42/123: 51.92/45.07/31.88; tackles zero in each. These samples
  do not establish adequate tackle frequency or complete gameplay acceptance.

## Limits / remaining verification

- The full new-sports quick suite stops at its roster/GUI import because this
  environment lacks `tkinter`; earlier checks run, but the suite is not a pass.
- Initial Electron installation failed certificate verification when downloading
  its binary. Installation was retried with only that download skipped, without
  disabling TLS verification. No fresh Electron rendering or GPU claim is made.
- `npm audit` reports five findings: one moderate, two high, two critical.
  Dependency-major upgrades were not applied as part of this rebuild.
- The 17 newly validated owned pack clips are **not automatically installed into
  Aussie Rules' runtime squad**. The existing AFL candidate builder still uses
  its established 11 clips. Adopting the owned clips requires explicit retarget,
  semantic mapping/contact metadata and rendered review; pack QA alone is not
  that integration.
- MakeHuman character regeneration was not attempted: required external library
  is not provided by the dependency refresh. Existing shipped geometry is retained.

Local detailed logs and backup of pre-refresh shared code are under ignored
`build/dependency-refresh/` (not a persistent deliverable).

## Owned-clip installation follow-up

All 17 owned Aussie clips are now retargeted and installed in the shipped
`gaelic_player.glb` (49 clips total). Reproduce with:

```
.venv/bin/python aussies_rules_3d/tools/install_owned_motions.py
.venv/bin/python aussies_rules_3d/tools/build_afl_motion_features.py
cd aussies_rules_3d && npm run check
```

The installer validates redistribution permission, finite retargeted transforms,
round-trip animation availability, unchanged nodes/materials/textures, the 52-joint
skin and preservation of existing clips. No synthetic plant/contact annotations
are added and retarget foot-plant cleanup is disabled. Source paths, original
licences and retarget reports ship in `afl_owned_motion_sources.json`.

Runtime one-shots now resolve set-shot/drop-punt, handball, tackle, mark,
celebration and fall to owned clips. Sprint is explicitly selected for fast
unpossessed movement. The legacy renderer also resolves these clips when present,
with original names retained as fallbacks. All 17 moves are individually
addressable through MotionBinding.forceOneShot, except sprint which is a loop
and must use the locomotion route. Contextual moves such as shepherd, smother,
speccy and ruck tap are available but do not create new simulation actions;
those require corresponding authoritative gameplay events before automatic use.
Running bounce is not substituted for continuous run_ball: it is a non-loop
skill and should only play on a real bounce event.

Owned clips and feature rows are dedicated, preventing unrelated action-category
searches from accidentally selecting a speccy/smother/etc. The motion database
was rebuilt with 1,707 feature rows. Gameplay release/tackle/rule clocks are not
changed; without reviewed contact annotations, visual hand/boot-ball alignment
is not signed off. Existing PlantIK remains off by default.

Verification after installation: **193 tests, all five checks pass**, production
build rebuilt. Full rendered review remains blocked as described above. No
commit or push performed.
