# Gaelic squad model provenance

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
