# Studio UI parity (#830)

Every scriptable Sprite Forge capability (CLI / Python / batch) has an
equivalent control in the Sprite Forge Studio UI, and the UI and scripts
produce the same output. Enforced by `tools/check_ui_parity.py` (exit 1 on
any gap) and pinned by `tools/test_ui_parity.py`.

Two kinds of parity:

- **control** — a native Studio widget drives the same code path as the
  script.
- **through-cli** — the widget runs `forge.py` itself, so the UI output is
  the script output by construction (the strongest parity).
- **implicit** — the Studio performs the capability inside a larger flow.

`tools/check_ui_parity.py --md` regenerates the table below; the CLI surface
is enumerated from `forge.py`'s dispatch + `v9_cli.COMMANDS`, so a new
command cannot appear without a row.

<!-- parity-table -->

| capability | parity | Studio control |
|---|---|---|
| `build` | control | Build (advanced) tab (spec editor + rows) |
| `video` | through-cli | Start tab mode: Video -> sprites |
| `mocap` | through-cli | Start tab mode: Video -> mocap (3D) |
| `scan` | through-cli | Start tab mode: Orbit video -> 3D mesh |
| `gui` | control | the Studio itself (run_studio / forge.py gui) |
| `library` | control | Library tab + Start tab mode: Library rig |
| `roster` | control | Games tab: roster build/export |
| `engine` | control | Games tab: engine project export |
| `portrait` | control | Games tab: portrait render |
| `cache` | control | Start tab: cache stats / clear / prune |
| `capture` | through-cli | Capture tab (turnaround video -> 3D character) |
| `human` | control | Build tab: MakeHuman body row |
| `look` | control | Appearance tab (appearance keys -> character) |
| `autoskin` | through-cli | Tools tab: Run autoskin |
| `retarget` | through-cli | Motion tab: Retarget onto... |
| `motion` | control | Motion tab (list/record/import/clean) |
| `meshy` | through-cli | Tools tab: Run meshy + Gaelic/Meshy tab: Ingest Meshy pack |
| `game` | control | Games tab (game packs: apply/validate/shotlist) |
| `anim-export` | control | Start/Build: separate animation files + manifest |
| `cutout` | through-cli | Start tab: Cutout row (auto/alpha/rembg/threshold) |
| `package` | through-cli | Tools tab: Run package |
| `summary` | through-cli | Tools tab: Run summary |
| `turn` | control | Start tab: Turn rows (yaw presets) |
| `fighter` | control | Games tab: Egyptian Fighter / Padel Wars export |
| `export-ef` | through-cli | Start tab: export-ef button |
| `gaelic-clip` | through-cli | Gaelic / Meshy tab: clip merge |
| `gaelic-fit` | through-cli | Gaelic / Meshy tab: mesh fit |
| `motion-sidecar` | through-cli | Gaelic / Meshy tab: motion sidecar bake |
| `doctor` | through-cli | Help menu: Doctor |
| `fbx` | control | Build tab: FBX export checkbox |
| `list` | implicit | combos fed by presets/motions/kits (refresh) |
| `example-spec` | control | Build tab: spec editor / example spec |
| `help` | control | Help tab (same text as HELP.md / forge.py help) |
| `consoles` | control | Build tab: console preset info |
| `profile` | control | Build tab: output profile rows |
| `atlas` | control | Style tab: atlas tools |
| `batch` | control | Style tab: batch tools |
| `expressions` | control | Style tab: expressions tools |
| `framedata` | control | Style tab: framedata tools |
| `npc` | control | Style tab: NPC tools |
| `qa` | control | Style/appearance tabs: QA checks |
| `recolor` | control | Style tab: recolour variants |
| `sets` | control | Style tab: set tools |
| `variants` | control | Style tab: variant tools |


<!-- /parity-table -->
