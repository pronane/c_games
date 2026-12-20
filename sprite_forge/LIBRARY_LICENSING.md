# Library and pack licensing

Sprite Forge Studio lets you use your own FBX/GLB characters and animations as templates, and share them as
`.sfpack` packs. This page explains what the Studio enforces and what you have to check yourself.
It is practical guidance, not legal advice.

## The licence record (every asset has one)
`library/<kind>/<name>/licence.json`. Edit it with `forge.py library licence NAME ...` or Library tab > Licence...

| field | meaning |
|---|---|
| `spdx` or `custom_text` | e.g. `CC0-1.0`, `CC-BY-4.0`, or the store's licence text / URL |
| `author` | who made it |
| `source_url` | where you got it |
| `redistribution` | `yes` / `no` / `unknown`. May it be passed on to other people as a file? |
| `attribution` | the credit line to show (required for CC-BY and similar) |
| `ml_training` | `yes` / `no` / `unknown` (v11.40). May machine-learning models be trained on it? See below. |
| `includes` | added automatically: clips retargeted from other assets, with their licences |
| `rights_override` | added only by an explicit "I own the rights" confirmation (who, when, statement) |

## What the Studio enforces
* **Local use is always allowed:** imports, builds, retargeting and exports for your own project.
* **`library pack` / Export pack refuses** any asset where:
  * the record is incomplete;
  * redistribution is `no` or `unknown`;
  * or it includes clips from such an asset.
* **The only way past the refusal** is `--i-own-the-rights NAME --by "Your Name"` (in the GUI: tick the box and
  type your name).
  * The name, the date and the statement are written into `pack.json` and shown to everyone who installs the
    pack.
  * It does not override `includes` from a non-redistributable source. Remove those clips with
    `forge.py library clips-drop NAME from:SOURCE`.
* **`library install` / Install pack:**
  * shows every asset's licence and installs nothing without `--accept-licences` (GUI: the acknowledgement
    tick box);
  * verifies a sha256 for every file;
  * refuses unsafe paths;
  * records where each asset came from.

## Ingested assets: tool, prompt and reference images (#830)

Assets made **outside** Sprite Forge (Meshy, Rodin, photogrammetry rigs,
scans) are ingested with their provenance recorded in `source.json`:

* `generator` — the external tool that made the asset (`--tool`)
* `prompt` / `prompt_file` — the prompt used to create it (AI tools; `--prompt`, `--prompt-file`)
* `reference_images` — the images it came from (`--source-images`), copied
  into the asset's `reference/` folder with sha256s — this is how reference
  images used for the games are fed back into Sprite Forge

A `generator` record without a prompt or reference images is refused at
import and flagged by `tools/check_library_provenance.py`. The same fields
are available on the Library tab's import dialog (UI parity).

## Training models on assets (`ml_training`)
Redistribution and training are separate questions. A Mixamo clip may ship inside your game but Adobe's terms
forbid using it to train models. A free pack whose terms say nothing about training is not a yes.
* Set it with `--ml-training yes|no|unknown` (`library add` / `library licence`, `motion import`) or the
  Licence dialog.
* When a record has no `ml_training`, `sforge.motiontags.training_allowed` reads it from the licence:
  * CC0, CC-BY, MIT, Apache, BSD and your own footage give `yes`;
  * NC or ND variants and Mixamo give `no`;
  * anything else (store EULAs, packs whose terms are silent) gives `unknown`.
* Learned motion matching, motion generators and the pose lifter train **only** on `yes`. `unknown` stays out
  until you have checked the terms (or asked the author) and set it.
* `python3 tools/retag_motions.py FOLDER` reports how many moves per source may be used for training.

### Models (v11.41)
A model asset has two licence questions. Its own licence record covers the weights: may they ship, and may
they be fine-tuned. Its `trained_on` list covers the data it was trained on. A model trained here must list
only data with `ml_training = yes`; otherwise packing refuses it. A pretrained model whose authors trained
it on datasets with their own terms (OpenMMLab's Human-Art and Body7) is `ml_training = unknown` until you
have checked those terms.

## Third-party stores (terms differ and change: read them)
* **Mixamo (Adobe):** characters and animations are royalty-free to use in your own projects and games, but
  the raw files may not be redistributed (for example as an asset pack).
  * Keep Mixamo downloads at `redistribution = no` and `ml_training = no`.
  * Clips retargeted from Mixamo are still Mixamo data, and the `includes` tracking keeps them out of packs.
  * Do not use the "I own the rights" confirmation for them.
  * Source: https://helpx.adobe.com/creative-cloud/faq/mixamo-faq.html
* **Unity Asset Store, Sketchfab, CGTrader, TurboSquid and others:** each has its own licence. Many allow use in
  a game but not redistributing the source files.
* **Creative Commons:** CC0 allows anything. CC-BY needs the attribution line. NC and ND variants restrict
  commercial use and changes.
* **If you are unsure,** set `redistribution = unknown`. The asset stays usable locally and stays out of packs.

* **Mixkit stock video (v11.47):**
  * Mixkit clips carry the Stock Video Free License or the Restricted License (non-commercial only). Check each
    clip's page and use only Free License clips.
  * Mixkit's User Terms include Envato's Acceptable Use Policy, which forbids using its assets to train, develop or
    enhance AI or machine-learning models, directly or indirectly. Moves captured from Mixkit therefore carry
    `ml_training = no` and stay out of every training set (`motiontags.training_set`, #385's learned motion matching).
  * Only anonymous joint angles are kept (`sforge.matchcapture`); no video, frames or faces. The clips themselves are
    never committed or redistributed.
  * `redistribution = unknown` until the owner decides whether moves derived from stock footage may be committed to
    this public repo or shipped in builds. Until then they stay local and out of packs.
  * The footage licence record is `game_packs/footage/mixkit_football.json` (`--footage-licence`).

* **Meshy:**
  * Free-plan output is owned by Meshy and licensed CC BY 4.0. Use it with the credit line (`--preset meshy-free`).
  * Paid-plan output belongs to you (`--preset meshy-paid` sets redistribution no; change it if you want to share).
  * Clips from Meshy's animation library are "Service Assets", so they stay out of packs by default.
  * v11.41: `motion_library_owned/` holds Text to Motion clips made on the project owner's paid plan. The owner
    holds the rights and allows them in this repo and its builds (`LicenseRef-Owned-Meshy`, redistribution yes).
    They are not CC0 and are kept apart from the CC0 starter in `motion_library/`.
  * v11.46: `library_owned/src/meshy/textures/` (Retexture maps on Sprite Forge's own kit and body meshes) and
    `library_owned/src/meshy/props/` (Text to 3D props: the boot) are the same: paid-plan output the owner holds
    the rights to, `LicenseRef-Owned-Meshy`, with a `provenance.json` per set (task, credits, prompt, mesh hash).
    Their prompts (`game_packs/meshy/textures_soccer.json`, `props_soccer.json`) forbid real clubs, brands, crests,
    sponsors and kit designs, and no reference image or game footage is ever sent.
  * Check the current terms: https://www.meshy.ai/terms-of-use
* **TRELLIS (open model, #758):**
  * Microsoft's TRELLIS image-to-3D is MIT-licensed; its output belongs to whoever runs it.
  * `library_owned/src/trellis/heads/` holds heads and bodies made from Sprite Forge's own synthetic people
    (`tools/trellis_heads.py`), never from a real person's photo: `LicenseRef-Owned-Synthetic`, redistribution yes,
    with a `provenance.json` (model, inputs, seeds, hashes).
  * Hunyuan3D is not used: its licence excludes the UK, the EU and South Korea.
* **MakeHuman:**
  * The assets (base mesh, skeleton, weights, targets) are CC0, so characters made from them can be packed
    (`--preset makehuman`).
  * MakeHuman's program code is AGPL. The Studio does not include or run it.
  * v10.2 also uses MakeHuman's CC0 system assets (hair, eyebrows, eyelashes, eyes, skins, all morph targets),
    downloaded by `forge.py human --setup --full`, so looks made with `forge.py look` can be packed too.
  * The built-in look template (`assets/makehuman/template_cc0.glb`, made on your machine) is the CC0 MakeHuman
    body plus Sprite Forge's own generated clips, so it and the characters built on it are CC0-clean.
  * MPFB2 (MakeHuman for Blender, GPL) is only used by the optional check `tools/mh_verify_blender.py`, run inside
    your own Blender. It is not shipped, and nothing it outputs goes into the characters.

## Motion library (v11.4)
`motion_library/` is a starter set of generic moves (punch, kick, walk, tackle, shoot, ...) baked from Sprite
Forge's own procedural motions by `sforge/motionlib.py`. The pack licence is `motion_library/licence.json`:
CC0, no Mixamo, Meshy, or other third-party clips. Clips you record or import land in `library/motions/` (or
`$SFS_MOTIONS`) and carry the licence you pass to `forge.py motion record` / `import`. An incomplete record
stays local. Do not import a clip whose licence is not clearly free for this project.

## What we ship
* v7 equip samples (`library/outfits/sample_*`, `library/props/sample_*`): generated by `tools/make_equip_samples.py`, CC0 1.0.
* MakeHuman assets are NOT in the zip; `forge.py human --setup` downloads them.
* No third-party characters or animations.
* `packs/sfs_starter_cc0.sfpack` (installed in `library/`) is synthetic content generated by
  `tools/make_starter_library.py`. It is released under CC0 1.0.
