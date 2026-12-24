# Where Sprite Forge fits

Checked: **23 December 2026**. Parent epic: [#430](https://github.com/pronane/c_games/issues/430). This page: [#434](https://github.com/pronane/c_games/issues/434).

A fair comparison so you can pick a tool, or combine them. Claims about Sprite Forge cite files in this repository. Claims about other tools come from that tool's official site or docs, listed under [Sources](#sources). If a fact could not be checked on those pages, it is marked **unverified** or left out. Prices and plan limits change; treat the linked pages as the current source.

Sprite Forge is a sports and fighting-game character pipeline. It is not a general text-to-3D generator, and it is not only a video-mocap service.

## What Sprite Forge is

Sprite Forge is one local pipeline, run on your own machine from the command line (`forge.py`) or from Sprite Forge Studio (a Tkinter desktop app). You start from your own photos, frame folders, or sprite sheets, or from a text spec / mannequin, and the build writes cut-out sprites, sprite sheets, and `sprites.cfg`. The same tree also fits and rigs 3D characters, stores animation clips that are checked by motion quality gates, and writes engine-ready game packs: a raylib C loader, Godot and Unity loaders, and `game_character.json`. Studio has a control for every CLI command. No Sprite Forge server or hosted account is required to use the desktop tools, or to open the output in an engine or in Blender. First-time setup downloads Python packages and optional models. Optional online steps (Meshy generation, and a mesh you export yourself from Meshy or Rodin) need the internet; Meshy generation also needs an API key.

## Runs on your machine

The CLI and Studio are local programs. `python forge.py` with no arguments opens the Studio; `run_studio.sh` / `run_studio.bat` do the same. Builds, cut-outs, capture, mocap, motion checks, and engine-project export write files under the folder you choose. Loaders are source files you copy into a game (`spriteforge/include/spriteforge.h`, `loaders/raylib/game_character.h`, `loaders/godot/game_character.gd`, `loaders/unity/GameCharacter.cs`). GLB and FBX open in Blender and in engines that import those formats.

What still uses the network:

- **Install.** `setup.sh` / `setup.bat` install into a private `.venv` with pip. Pose setup may download Python 3.12 and the MediaPipe pose model. `forge.py human --setup` downloads the CC0 MakeHuman assets. `forge.py capture --setup` downloads pose and segmentation models.
- **Meshy generation.** `forge.py meshy` talks to `https://api.meshy.ai` and needs `MESHY_API_KEY` or `~/.config/meshy/key`. Ingest of a pack you already generated (`forge.py meshy ingest-pack`) does not call Meshy.
- **Rodin.** Sprite Forge has no Rodin client. You generate or export a mesh in Rodin yourself, then fit or ingest it here, with provenance recorded.
- **Web preview of an exported project.** Browsers will not load the web demo from `file://`, so that export includes a local `python serve.py`. That is a static file server on your machine, not a Sprite Forge service.

Optional extras that are not required for the core build: a CUDA GPU for synthetic-person image generation (`tools/gen_synthpeople.py`), and Blender for optional checks.

## Comparison

Tools people actually open for the same jobs. "—" means the official pages checked on 23 December 2026 do not describe that capability.

| | Sprite Forge | Mixamo | Meshy | Hyper3D Rodin | Aseprite | TexturePacker | Spine | DragonBones / LoongBones | Cascadeur | AccuRIG / ActorCore |
|---|---|---|---|---|---|---|---|---|---|---|
| **Input** | Photos, frames, per-move strips, sprite sheets, text spec, mannequin, video, orbit video, FBX/GLB library rigs. Optional Meshy API or a mesh exported from Meshy/Rodin. | Upload a humanoid mesh, or pick a Mixamo character. | Text or image (photo, sketch, concept art). | Text prompts or reference images; optional multi-view. | Hand-drawn or imported pixel art, layers, frames. | A folder of sprite images. | Images attached to bones. | Character parts / images on an armature. LoongBones also takes prompts for AI assist. | A rigged character (FBX, DAE, GLB/glTF, USD) and keyframes or mocap. | A humanoid mesh in A- or T-pose (AccuRIG). ActorCore is a character and motion store. |
| **Output** | Cut-out frames, `atlas.png`, `atlas.json`, `sprites.cfg`, `game_character.json`, GLB/FBX/OBJ, engine projects. | Rigged characters and animations; download in multiple formats. | 3D models; FBX, GLB, OBJ, USDZ (and print formats). | 3D models; STL, FBX, OBJ, GLB, glTF, USDZ. | PNG sequences, GIF, sprite sheets (PNG + JSON), texture atlas. | Packed sprite sheets plus engine data files. | Spine JSON or binary, image sequences, GIF, video, texture atlas or spritesheet. | DragonBones / JSON, texture atlas, HTML5. LoongBones exports for its runtimes. | Animation on the character; FBX/DAE export on paid plans. Free plan exports `.casc` only. | Rigged character as FBX and USD (AccuRIG). ActorCore characters and motions. |
| **Rigging** | Procedural mannequin; capture fits a MakeHuman body to a 26-bone game skeleton; library rigs and `gaelic-fit` for an imported mesh. | Automatic humanoid rig on upload. Bipedal humanoids only. | Auto-rig for humanoid and quadruped characters. | Homepage describes textured 3D export. Auto-rig: **unverified**. | None (2D frames). | None. | You build a 2D skeleton and bind images. | 2D skeletal bind, IK, mesh skinning. LoongBones advertises automatic rigging. | Auto-rig for humanoids and quadrupeds. | AccuRIG auto-rig with joint guides, fingers, skin weights. |
| **Animation** | Game-pack moves from a CC0 procedural starter, recorded or imported clips, video mocap, optional Meshy Text to Motion. | Thousands of motion-captured clips, retargeted onto the character. | 600+ motion presets; animation library size depends on plan. | Short preview video is advertised. Character animation library: **unverified**. | Frame-by-frame (and tags, onion skin). | Preview only. | 2D skeletal animation, IK, meshes, mixing. | 2D skeletal timeline, IK, mesh/FFD. LoongBones adds AI motion generation. | Keyframe animation, AI inbetweening, mocap cleanup, text-to-motion. | ActorCore motion library (subscription). AccuRIG itself is a rigger. |
| **Sprite sheets** | Yes: atlas, strips, `sprites.cfg`, console targets. | — | — | — | Yes. | Yes; this is the product. | Atlas or spritesheet export. | Texture atlas packing. | — | — |
| **Engine loaders** | Header-only raylib C loaders; Godot and Unity loaders for `game_character.json`; `forge.py engine` projects for Godot, Unity, Unreal, raylib, web, pygame. Godot 4.3 and raylib 5.5 are run in this repo. Unity is checked for consistency only. Unreal is checked against an API stand-in. Real Unity/Unreal editor verification is planned ([#445](https://github.com/pronane/c_games/issues/445)). Packaged Godot/Unity add-ons are planned ([#429](https://github.com/pronane/c_games/issues/429)). | Files for games; Mixamo is a web service, not an engine loader. | Export compatible with Unity, Unreal, Godot, Blender, Maya. Blender and Unity plugins. | Plugins for Blender, Unity, Unreal. | CLI for pipelines. No game runtime. | Data exporters for 48+ engines, including Godot, Unity, Unreal, Phaser. | Official runtimes for major toolkits. | Runtimes for several engines. LoongBones lists PixiJS, Cocos, Unity, Unreal, Godot. | Live Link to Unreal. Files for other tools. | Export to Unreal, Unity, Blender, and other 3D tools. Character Creator has Auto Setup add-ons for Unreal and Unity. |
| **Runs locally / offline** | Yes. CLI and Studio on your machine. No Sprite Forge server. Setup downloads packages. Meshy generation needs internet and an API key. Rodin is an external tool. | Web service; Adobe ID required. | Cloud / web (and API). | Cloud / web. Enterprise lists private on-premise deployment. | Desktop app (Windows, macOS, Linux packages). | Desktop app (Windows, macOS, Linux) plus a CLI. | Desktop editor (Windows, Mac, Linux). | Classic DragonBones: Windows and Mac download. LoongBones: browser, sign-in. | Desktop app (Windows, Mac, Linux). Teams plan lists offline installation. | AccuRIG is a stand-alone program. ActorCore is an online store. |
| **Cost model** | No subscription or credit meter in the tool. A published code licence for `sprite_forge/` is still open ([#437](https://github.com/pronane/c_games/issues/437)). `pip install sprite-forge` is planned ([#428](https://github.com/pronane/c_games/issues/428)). | Free with an Adobe ID. | Free plan (100 credits/month) and paid plans. Pro listed at $20/month on the pricing page. | Free previews; Creator $30/month; Business $120/month; Enterprise custom. Direct credits $1.50 each. | $19.99 minimum for official 1.x installers. Source can be compiled for personal use. | Paid perpetual licence. Single-user TexturePacker listed at $49.99. | Paid. Professional listed at $379 (sale price shown beside $449). Enterprise for larger revenue. | Classic site: free 2D skeletal solution. LoongBones: 7-day trial, then VIP / coins / enterprise. | Free (non-commercial, `.casc` only) and paid Indie / Pro / Teams. | AccuRIG: free download. ActorCore motions: subscription from $29/month. Character Creator 5 listed at $299. |
| **Licence / provenance** | Every library asset has `licence.json`. Packing refuses incomplete or non-redistributable records. Ingested Meshy/Rodin assets record generator, prompt or reference images. Starter motions are CC0. | Royalty-free use in games. Mixamo Additional Terms forbid using the service or its output to train ML models. Raw-file redistribution rules: read Adobe's current terms; the FAQ text retrieved on this date did not restate them. | Free plan: CC BY 4.0. Paid plans: customer-owned, per the pricing FAQ. | Commercial use depends on plan; paid plans include broader export and usage rights. | You may sell art made with Aseprite. You may not redistribute Aseprite itself. | Commercial use of packed sheets is the product's purpose. Licence terms: see the buy page. | A paid licence is required to save, export, and use the runtimes. | LoongBones: runtimes described as open source and free for commercial use. Classic DragonBones licence text: **unverified** on the pages fetched. | Free plan: non-commercial. Indie: commercial use under $100k yearly revenue. Pro: no revenue limit. | ActorCore advertises royalty-free motions. Read Reallusion's current EULA for the asset you download. |
| **Quality checks** | Sprite QA (`forge.py qa`): clipped, empty, ground, pops, loop seam, fringe. Motion gate (`tools/check_motion.py`): size, floor, pops, length, loop, facing, and whether the clip does what its name says. Capture reports held-out silhouette / colour / SSIM. Recording sessions report reshoot reasons. | Preview and edit in Mixamo. Automated game-readiness gates: **unverified**. | Printability check advertised on the homepage. Game-clip gates like Sprite Forge's: **unverified**. | Preview before confirm on many tiers. Game-clip gates: **unverified**. | Artist preview, onion skin. No game-clip gate. | Packing, trim, identical-sprite detection. | Editor preview of runtime behaviour. | Preview in the editor. | Physics, AutoPosing, mocap cleanup tools. | Rig preview and joint refinement. |

### Other peers named in #434

These are close neighbours for one step of the pipeline. They are not a second full comparison table.

**Generative 3D**

- **Tripo** ([tripo3d.ai](https://www.tripo3d.ai/), [pricing](https://www.tripo3d.ai/pricing)): browser text- or image-to-3D, auto-rig, PBR textures, GLB/FBX/OBJ/USD. Free plan: 200 monthly credits, public models, non-commercial use. Pro: $20/month billed annually, private models, commercial use. Like Meshy and Rodin, a generated mesh can be an input to Sprite Forge after you export it.
- **TRELLIS** ([github.com/microsoft/TRELLIS](https://github.com/microsoft/TRELLIS)): open-source text- or image-to-3D. Official README: Linux tested, NVIDIA GPU with at least 16 GB, MIT for the models and most of the code. Outputs radiance fields, Gaussians, and meshes. No sprite sheets or game packs.
- **TripoSR** ([github.com/VAST-AI-Research/TripoSR](https://github.com/VAST-AI-Research/TripoSR)): open-source single-image 3D reconstruction, MIT, local Python. Default run about 6 GB VRAM. Fast mesh from one image; no rig, animation, or sprite pipeline.

**Video mocap**

- **Rokoko Vision** ([rokoko.com/products/vision](https://www.rokoko.com/products/vision)): upload a video to Rokoko Create, edit in Studio, export FBX or BVH. Free Starter: 30 seconds of Vision processing per month. Runs as a web platform plus Studio, not as a local Sprite Forge-style pipeline.
- **DeepMotion Animate 3D** ([deepmotion.com/animate-3d](https://www.deepmotion.com/animate-3d)): browser mocap from video, custom FBX/GLB/VRM, export FBX, BVH, GLB, MP4. Face and hand tracking advertised. Plan prices on the pricing page did not render in this check (**unverified**).
- **Move.ai**: [Move One](https://docs.move.ai/knowledge/move-one) is a single-camera iPhone mocap app with a Move Platform account. Pricing: free 30 credits once; paid plans from $18/month + VAT. [Genesis](https://www.move.ai/products) is an on-premise multi-camera studio system (6–12 cameras, NVIDIA GPU).
- **Plask** ([plask.ai](https://www.plask.ai/)): video to 3D motion, export FBX, BVH, or GLB. Freemium, Standard, and Pro plans. Live capture notes an internet connection and API credits.
- **QuickMagic** ([quickmagic.ai](https://www.quickmagic.ai/), [pricing](https://www.quickmagic.ai/pricing)): video or text to 3D motion, including hand and face options. Free plan: 50 V Coins, 30 s max, FBX only, no commercial licence. Paid plans add formats and commercial use.

Sprite Forge's own mocap (`forge.py mocap`, `forge.py motion record`) runs locally with MediaPipe on the CPU. The help text states measured limits: fingers, face, and foot roll are not captured; side-on clips work best. A dedicated mocap service is the better pick when you need hands, face, multi-person capture, or studio-grade data.

**Character creators**

- **MakeHuman** ([static.makehumancommunity.org](https://static.makehumancommunity.org/makehuman.html)): local GUI for virtual humans, export to other software. Core assets CC0; MakeHuman source AGPL ([licence](https://static.makehumancommunity.org/about/license.html)). Sprite Forge uses the CC0 MakeHuman body and assets; it does not ship or run MakeHuman's AGPL program (`LIBRARY_LICENSING.md`).
- **MPFB** ([MPFB](https://static.makehumancommunity.org/mpfb.html)): free, open-source human generator for Blender. Source GPL.
- **Reallusion Character Creator** ([character-creator](https://www.reallusion.com/character-creator/)): desktop character design, AccuRIG, photo-based Headshot as a paid plugin, export FBX/OBJ/USD. Perpetual licence. Stronger look-dev and facial systems than Sprite Forge's capture path.

**2D sprite tools**

- AI pixel-art generators as a class produce drawn frames from prompts. This page does not name a specific generator: none was checked against an official site on this date. Sprite Forge does not generate new images of people. Photo mode cuts out and transforms the pixels you supply; real new poses need frames or video you provide (`HELP.md`, input modes).

## Where Sprite Forge fits

Use Sprite Forge when you want one local pass from your own art or capture to a game pack: cut-outs, sheets, `sprites.cfg`, a rigged character, checked clips, and loaders you can drop into a project. The CLI and Studio run on your machine. You do not stand up a Sprite Forge server to build, or to load the result in raylib, Godot, Unity, or Blender.

It is a good fit when:

- You already have photos, frames, or sheets and need consistent cells, a ground line, and a cfg/atlas a loader can read.
- You want sport- or fighter-specific move lists (`game_packs/*.json`) and a single `game_character.json` manifest.
- You need licence records on library assets before anything is packed for sharing.
- You want motion clips rejected when they fail size, floor, pop, loop, or "does what the name says" checks.
- You want to stay offline after setup, except for optional Meshy generation.

The starter motion library is procedural keys, not motion-capture quality (`HELP.md`). Photo mode cannot invent real new poses from one still (`HELP.md`). Hit boxes are a silhouette estimate (`README.md`, v11.5 limits).

## When to use something else

Use the other tool when that tool's job is the one you actually have. Sprite Forge can still sit downstream.

- **Mixamo** when you need a large library of humanoid mocap clips and a web auto-rigger, and you can work inside Adobe's terms. Import allowed clips into Sprite Forge with a licence record; packing still refuses non-redistributable sources.
- **Meshy, Rodin, or Tripo** when you need a generated 3D mesh or texture from text or images. Those services are optional inputs to Sprite Forge, not products Sprite Forge replaces. Export the mesh, then fit, rig, pack, and check it here. Meshy generation from inside Sprite Forge needs the API key and the network. Rodin is used outside this repo.
- **TRELLIS or TripoSR** when you want a local open-source image-to-3D model and you have the GPU the official README requires. Bring the mesh back for rigging and packs.
- **Aseprite** when you are drawing and timing pixel-art frames by hand. Export sheets or frames, then let Sprite Forge cut, align, pack, and write `sprites.cfg`.
- **TexturePacker** when you already have finished sprites and need tight packing, trim, multipack, and engine-specific data files. Sprite Forge writes its own atlas and a TexturePacker-style hash `atlas.json` (`HELP.md`); TexturePacker's packer and engine exporters are broader.
- **Spine**, or **DragonBones / LoongBones**, when the game plays 2D skeletal animation at runtime. Sprite Forge's usual 2D output is frame sheets, not a Spine skeleton.
- **Cascadeur** when an animator is keyframing or cleaning mocap with physics and inbetweening. Export FBX (paid plans) and import the clip.
- **AccuRIG / Character Creator / ActorCore** when you need production humanoid rigging, facial systems, or a commercial motion store. Sprite Forge can take a library FBX/GLB as a template.
- **MakeHuman or MPFB** when you want to sculpt a CC0 human in MakeHuman or Blender and export it. Sprite Forge already builds on the CC0 MakeHuman body for capture and looks.
- **Rokoko Vision, DeepMotion, Move.ai, Plask, or QuickMagic** when video mocap quality, hands, face, or multi-person capture matters more than a local CPU tracker.
- **A pixel-art generator** when you want new drawn frames from a prompt. Bring the frames in as a frames folder or sheet.

## Combining tools

A typical combined path:

1. Draw frames in Aseprite, or generate a mesh in Meshy, Rodin, or Tripo, or capture video for mocap.
2. Import into Sprite Forge with a licence record (`LIBRARY_LICENSING.md`).
3. Build the game pack, run `forge.py qa` and `tools/check_motion.py`, then export loaders or an engine project.

Meshy and Rodin stay optional inputs. The core photo, frames, sheet, mannequin, capture, and local mocap paths do not call those services.

## Planned, not shipped

Do not treat these as current product features:

- `pip install sprite-forge` and a `sprite-forge` entry point ([#428](https://github.com/pronane/c_games/issues/428)). Today you clone or copy `sprite_forge/` and run `setup.sh` / `setup.bat`.
- Godot Asset Library and Unity UPM packages for the loaders ([#429](https://github.com/pronane/c_games/issues/429)). Loader scripts and in-repo plugin folders already exist; the packaged add-ons are the open task.
- Opening Unity and Unreal exports in the real editors ([#445](https://github.com/pronane/c_games/issues/445)).
- A chosen code licence file for `sprite_forge/` ([#437](https://github.com/pronane/c_games/issues/437)). The header-only loader `spriteforge/include/spriteforge.h` states the MIT licence.

## Sprite Forge evidence

| Claim | Where it is in the repo |
|---|---|
| CLI and Studio, local Tkinter, no Sprite Forge server | `forge.py`, `run_studio.sh`, `run_studio.bat`, `sforge/gui.py` |
| Setup on the user's machine | `setup.sh`, `setup.bat`, `HELP.md` (Install) |
| Photos, frames, sheets, spec, mannequin | `HELP.md` (Input modes), `spriteforge/README_spriteforge.md` |
| Cut-out, atlas, `sprites.cfg` | `sforge/cutout_cli.py`, `HELP.md` (What each output file is) |
| Capture to a rigged 3D character, CPU | `README.md` (v11, `forge.py capture`) |
| MakeHuman body, 26-bone skeleton | `README.md` (v10.3, v11), `LIBRARY_LICENSING.md` |
| Motion library, recording, game packs, `game_character.json` | `README.md` (v11.4, v11.5), `game_packs/*.json` |
| Motion quality gate | `tools/check_motion.py` |
| Sprite QA | `sforge/qa.py` |
| Licence and provenance | `LIBRARY_LICENSING.md`, `tools/check_library_provenance.py` |
| Starter motions CC0 | `motion_library/licence.json` |
| Raylib, Godot, Unity loaders | `spriteforge/include/spriteforge.h` (MIT), `loaders/raylib/game_character.h`, `loaders/godot/game_character.gd`, `loaders/unity/GameCharacter.cs` |
| Engine projects and what CI actually runs | `README.md` (v11.23), `sforge/engines.py`, `.github/workflows/sprite-forge-tests.yml` |
| Studio control for every command | `UI_PARITY.md`, `tools/check_ui_parity.py` |
| Meshy needs a key and the API | `sforge/meshy.py`, `sforge/meshy_cli.py` |
| Rodin/Meshy mesh is imported, not generated here on the gaelic-fit path | `tools/GAELIC_FIT.md`, `HELP.md` (gaelic-fit) |
| First-time model and asset downloads | `HELP.md`, `tools/setup_pose.py`, `sforge/human.py`, `sforge/mhlib.py` |

## Sources

All external pages checked **23 December 2026**.

### Sprite Forge

Repository files listed in [Sprite Forge evidence](#sprite-forge-evidence). Programme and issues: [#412](https://github.com/pronane/c_games/issues/412), [#428](https://github.com/pronane/c_games/issues/428), [#429](https://github.com/pronane/c_games/issues/429), [#430](https://github.com/pronane/c_games/issues/430), [#433](https://github.com/pronane/c_games/issues/433), [#434](https://github.com/pronane/c_games/issues/434), [#437](https://github.com/pronane/c_games/issues/437), [#445](https://github.com/pronane/c_games/issues/445).

### Other tools

- Mixamo: [mixamo.com](https://www.mixamo.com/), [Mixamo FAQ](https://helpx.adobe.com/creative-cloud/faq/mixamo-faq.html), [Mixamo Additional Terms (23 June 2021)](https://wwwimages2.adobe.com/content/dam/cc/en/legal/servicetou/Mixamo-Addl-Terms-en_US-20210623.pdf)
- Meshy: [meshy.ai](https://www.meshy.ai/), [pricing](https://www.meshy.ai/pricing)
- Hyper3D Rodin: [hyper3d.ai](https://hyper3d.ai/), [pricing](https://hyper3d.ai/pricing)
- Tripo: [tripo3d.ai](https://www.tripo3d.ai/), [pricing](https://www.tripo3d.ai/pricing)
- TRELLIS: [github.com/microsoft/TRELLIS](https://github.com/microsoft/TRELLIS) (README)
- TripoSR: [github.com/VAST-AI-Research/TripoSR](https://github.com/VAST-AI-Research/TripoSR) (README)
- Aseprite: [aseprite.org](https://www.aseprite.org/), [FAQ](https://www.aseprite.org/faq/)
- TexturePacker: [codeandweb.com/texturepacker](https://www.codeandweb.com/texturepacker), [buy](https://www.codeandweb.com/texturepacker/buy), [documentation](https://www.codeandweb.com/texturepacker/documentation)
- Spine: [esotericsoftware.com](https://esotericsoftware.com/), [in depth](https://esotericsoftware.com/spine-in-depth), [purchase](https://esotericsoftware.com/spine-purchase)
- DragonBones: [animation solution](https://dragonbones.github.io/en/animation.html), [download](https://dragonbones.github.io/en/download.html)
- LoongBones (formerly DragonBones): [loongbones.com](https://www.loongbones.com/en/)
- Cascadeur: [cascadeur.com](https://cascadeur.com/), [plans](https://cascadeur.com/plans), [download](https://cascadeur.com/download/)
- AccuRIG: [actorcore.reallusion.com/auto-rig](https://actorcore.reallusion.com/auto-rig), [reallusion.com/auto-rig/accurig](https://www.reallusion.com/auto-rig/accurig/)
- ActorCore: [actorcore.reallusion.com](https://actorcore.reallusion.com/)
- Character Creator: [reallusion.com/character-creator](https://www.reallusion.com/character-creator/)
- MakeHuman / MPFB: [MakeHuman](https://static.makehumancommunity.org/makehuman.html), [MPFB](https://static.makehumancommunity.org/mpfb.html), [licence](https://static.makehumancommunity.org/about/license.html)
- Rokoko Vision: [rokoko.com/products/vision](https://www.rokoko.com/products/vision)
- DeepMotion: [animate-3d](https://www.deepmotion.com/animate-3d)
- Move.ai: [move.ai](https://www.move.ai/), [products](https://www.move.ai/products), [Move One](https://docs.move.ai/knowledge/move-one), [Move One pricing](https://docs.move.ai/knowledge/move-one-pricing)
- Plask: [plask.ai](https://www.plask.ai/)
- QuickMagic: [quickmagic.ai](https://www.quickmagic.ai/), [pricing](https://www.quickmagic.ai/pricing)
