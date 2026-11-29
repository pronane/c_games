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

The newly appended clips are **not yet wired into game actions**. This import
does not adopt the other PR's Arena FC changes or enable its action mappings.
Existing animation behavior and simulation authority remain unchanged; the new
clips need separate contact, transition, performance and rendered review before
being selected in gameplay. Rebuilding just `gaelic_squad.py` uses the source
template and will not reproduce the 65 appended clips; their generator and
full Sprite Forge catalogue are in the upstream commit.
