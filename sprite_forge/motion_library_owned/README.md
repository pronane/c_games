# motion_library_owned

Moves the project owner holds the rights to: Meshy Text to Motion clips made on the owner's paid plan (v11.41).
Licensed `LicenseRef-Owned-Meshy`, redistributable with this project; not CC0. The CC0 starter is `../motion_library/`.

* `mz_<pack>_<move>.json`: the clip on the shared skeleton (the record keeps the prompt).
* `prompts_manifest.json`: the first-class prompt + provenance record for every clip here (generator, prompt text, prompt file, licence) — audited by `tools/check_library_provenance.py`.
* `src/meshy/<pack>/<move>.bvh` + `.task.json`: the file Meshy returned, for `forge.py meshy import --pack <pack>`.

Made with `forge.py meshy motion --pack gaelic` from the prompts in `../game_packs/meshy/`.

`gf_*.json` are not Meshy takes: they are the Gaelic game's own moves (v11.54), with their BVH in `src/gaelic_game/`.
Refresh them with `../tools/import_gaelic_moves.py`.

`hg_*.json` are the hurling game's own moves (v11.56), with their BVH in `src/hurling_game/`. Refresh them with
`../tools/import_hurling_moves.py`. All but the hand pass stand on clips fitted to Carnegie Mellon motion capture; the credit is
in each clip's licence, and the takes themselves are not here.
