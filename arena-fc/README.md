# Arena FC — original 3D football game

Arena FC is an original football game built with C#/.NET 9 and Godot 4.7.2. The authoritative football simulation is engine-free C#; Godot supplies the desktop/mobile presentation layer. The project also generates a separate GDScript/WebGL Browser Edition because upstream Godot 4 does not export C# projects to the web.

The current player pipeline is not exclusively procedural. The desktop rig can load the Sprite Forge sculpted player GLB and animation library, with a procedural CharacterRig fallback when the GLB is unavailable. The imported player uses an 18-bone skeleton. The checked-in soccer player manifest describes 698 animation entries and 13 identity variants; these are manifest entries, not 698 independently verified, production-ready motions. See the technical audit and clip-corpus issues for quality/provenance status.

Arena FC includes a deterministic fixed-step match engine, 5/7/11-a-side rules and AI, ball actions and physics, an Arena Motion Engine (AME), optional learned locomotion, a character editor, procedural stadium presentation and private-room online multiplayer. Implemented code is not automatically equivalent to a finished or release-ready feature: see the acceptance gates and current limitations below.

**Product reference:** the latest recorded owner decision (5 December 2026, [issue #741](https://github.com/pronane/c_games/issues/741)) makes eFootball 27 the primary look-and-feel/gameplay reference and FC 25 the secondary reference. Arena FC remains independently authored; no proprietary code, assets, branding, kits, audio or likenesses are to be copied.

See [ONLINE.md](ONLINE.md) for private-room multiplayer and its security limits, [TEST_REPORT.md](TEST_REPORT.md) for historical verification evidence, and [TECHNICAL_AUDIT_2026-12-15.md](TECHNICAL_AUDIT_2026-12-15.md) for the current source-based gap assessment and automated implementation gates.

---

## 1. Run it right now

The ZIP contains two ready‑to‑run builds plus the full source and the build scripts:

| What | How |
|---|---|
| **Browser (any device)** | open `prebuilt/web/index.html` **through a local server**: `python3 Tools/build.py --serve` then visit `http://localhost:8080`. Do not open it with `file://` — browsers block WebAssembly that way. |
| **Linux x86_64** | `cd prebuilt/linux && chmod +x ArenaFC.x86_64 && ./ArenaFC.x86_64` — keep the `data_ArenaFC_linuxbsd_x86_64/` folder beside it (a Godot .NET export needs that folder of assemblies) |
| **Windows / macOS / Android / iOS** | run `build.bat --platforms all` (Windows) or `./build.sh --platforms all` (Linux/macOS). Requires Python 3.9+. |

The build script is the "script that generates the various device formats" you asked for.
It bootstraps its own toolchain if needed (Godot 4.7.2 .NET editor **and** standard editor,
.NET 9 SDK, matching export templates) into `~/.cache/arena-fc`, builds the C# assemblies,
and exports:

```
python3 Tools/build.py --platforms all              # everything your host OS supports
python3 Tools/build.py --platforms windows linux
python3 Tools/build.py --platforms web
python3 Tools/build.py --platforms android --android-sdk /path/to/Android/Sdk
python3 Tools/build.py --check                      # run all tests
python3 Tools/build.py --run                       # launch the game locally
python3 Tools/build.py --serve                     # play the web build locally
```

Outputs land in `build/<platform>/` with a `build/MANIFEST.json`. Useful env vars:
`GODOT_MONO`, `GODOT_STANDARD`, `ANDROID_HOME`/`ANDROID_SDK_ROOT`, `JAVA_HOME`,
`ARENA_FC_CACHE`, and `--godot-mono` / `--godot-standard` / `--android-keystore`.

Shortcuts: `run.sh` / `run.bat`, `selftest.sh` / `selftest.bat`, `build.sh` / `build.bat`.

---

## 2. Platform matrix (historical verification evidence)

The table below records the last documented export/host execution, not a claim that every target was rebuilt and re-tested at the current main SHA. Re-run the clean-checkout workflow and record the exact commit SHA before treating a platform as currently verified.

Tested on **Debian 13 x86_64, Godot 4.7.2.stable (commit `ed1daf0bf`), .NET SDK 9.0.320**,
with software OpenGL (Mesa llvmpipe) for the visual checks.

| Target | Result | Artifact | Notes |
|---|---|---|---|
| **Linux x86_64** | ✅ exported **and executed** — exported binary passes all 39 in‑engine self tests and renders a match | `ArenaFC.x86_64` | Headless + Xvfb/GL tested. |
| **Windows x86_64** | ✅ exported | `ArenaFC.exe` | Not executed here (no Windows/Wine host); same C# assembly + official template. |
| **macOS universal** | ✅ exported | `ArenaFC.zip` (unsigned `.app`) | Not executed here (no macOS host). `codesign/codesign=0` because signing requires macOS/Xcode. |
| **Android** | ✅ exported and inspected with `aapt` | `ArenaFC.apk` (`com.arenafc.football`, minSdk 24) | **Unsigned** (`package/signed=false`). Sign with your own keystore for a real device. C# Android export needs .NET 9 + Android SDK platform‑tools/build‑tools + a JDK. |
| **Web / HTML5** | ✅ exported and rendered | `index.html` + `.wasm` + `.pck` | **GDScript Browser Edition**, see §3. |
| **iOS** | ⚠️ **not exportable on this host** | — | Godot 4.7 refuses C#/.NET Apple‑Embedded exports outside macOS: *"requires macOS"*. Run `build.sh --platforms ios` on a Mac with Xcode. |

`TEST_REPORT.md` has the exact commands and outputs.

---

## 3. The honest Web limitation

**Upstream Godot 4 cannot export C#/.NET projects to Web.** This is an engine limitation,
not a missing setting in this project ([Godot docs](https://docs.godotengine.org/en/4.7/tutorials/export/exporting_for_web.html)).

Rather than ship a broken web target, `Tools/build.py --platforms web` generates a
**GDScript‑only "Browser Edition"** project that:

* loads the **exact same rig data** (`Data/rig_default.json`, dumped from the C#
  `RigBuilder`) and rebuilds the 18‑bone `Skeleton3D`, inverse‑bind `Skin` and
  4‑weight `ArrayMesh` in GDScript;
* runs a lighter 5‑a‑side match with AI, passing, shooting, keepers, goals, a broadcast
  camera, HUD and touch controls;
* includes a smaller in‑browser character editor (kit colours, scale, bone poses, JSON save).

So the browser build has the same rigged/skinned characters but **not** the full 11v11
engine, offside/set‑piece depth, GLB export/import, or the C# UI. That full game is the
native desktop/mobile build. The web project is in `Web/` and is regenerated (never
hand‑maintained twice) from the main project by `Tools/build.py`.

---

## 4. Current implementation and honest limits

The source has advanced beyond the original procedural-character prototype. This is a source inventory, not a claim that every feature has passed end-to-end acceptance.

**Authoritative football simulation —** Scripts/Core/Match.cs and related core files contain deterministic fixed-step match state, 5/7/11-a-side setup, teams/formations, possession, first touch, dribbling/shielding, ground and lofted passing, through balls/crosses, shooting, tackles/duels, goalkeeper actions, fouls/cards/offside/restarts, stamina, commentary and match events. Player action intent and contact timing are represented in simulation state. The core is intended to remain independent of Godot; animation must never become authoritative for ball/player outcomes.

**Arena Motion Engine —** Scripts/Core/Animation/MotionEngine.cs provides deterministic clip selection, trajectory/ball-approach conditioning, phase selection, crossfades, gait dwell/query cadence, contact metrics and footstep/foot-plant state. The Godot rig adds imported animation playback, IK/foot locking, inertial transitions and presentation effects. The implementation is real, but issues #340–#347 and #384–#386 remain the quality/coverage/performance workstream.

**Learned Motion Matching —** Scripts/Core/Animation/LearnedMotion.cs implements plain-C# inference for decompressor, stepper and projector networks. Scripts/Godot/SoccerClipRig.cs can load Data/models/lmm_v2.bin and use the learned model for locomotion while retaining authored action clips and a database fallback. The v2 report records 22,659 frames from 508 clips and a 2.66 MB model. This is an implemented optional path, not evidence that it beats conventional database matching in gameplay: the report still shows high absolute foot-slide values and a much higher jump rate than the database baseline. See #385 and the technical audit.

**Player assets —** Data/soccer_player_manifest.json declares an 18-bone rig, 13 identity variants and 698 animation entries. SoccerClipRig loads the sculpted Sprite Forge GLB/clip library when available and falls back to the procedural rig. The manifest count must not be confused with unique, provenance-complete, quality-approved clips; #340 and #384 govern that distinction. Face, kit fit, deformation, LOD and render quality remain active work.

**Presentation and platform split —** the Godot client builds stadium, pitch, crowd, lighting, cameras, HUD, controls and match rendering. The Web edition is a separate, reduced GDScript 5-a-side experience sharing rig data; it is not the full C# 11v11 game. Platform export success is not the same as signed, device-tested release readiness.

**Online play —** ONLINE.md documents local two-player and private-room authoritative WebSocket multiplayer, reconnect, host migration and rollback/prediction. The documented server still lacks built-in authentication, rate limiting and production security hardening. Do not expose it as a public ranked service until #377 passes.

**Known gaps that materially affect the target:**
- Motion quality is not yet proven at match scale: stance-foot slide, pose pops, gait stability, ball-contact timing and 22-player CPU budgets need reproducible gates.
- AI has formation/role and run foundations, but coordinated attack/defence/transition quality remains incomplete. #517 documents excessive offside outcomes from AI crossing; #520 records an unresolved possession-change recording-gate failure.
- Visual parity is materially behind the current eFootball 27 reference. Issue #741 records the 5 December baseline: smooth-edge score 0.43 vs 0.81, grass brightness 94 vs 109, player height 4.7% vs approximately 8–10%, and player-face/skin response gaps.
- Career/product modes, content database, editor/community sharing, online security, save migration, accessibility, signed builds and platform certification are not established as release-ready merely because related classes or menu routes exist.

The target is a credible, original football game inspired by the feel and product depth of eFootball/FC, not a claim of parity today. Progress is measured by repeatable automated scenario results and shipped player-visible behaviour, not file/class/menu counts.

---

## 5. Controls

| Action | Keyboard | Gamepad | Touch |
|---|---|---|---|
| Move | WASD / arrows | Left stick / D‑pad | Virtual stick (bottom left) |
| Sprint | Shift | RB / RT | SPRINT |
| Pass | E | A | PASS |
| Through ball | Q | Y | THRU |
| Lofted chip pass | R | — | — |
| Shoot (hold to charge, release) | Space | X | SHOOT |
| Tackle / press | F | B | TACKLE |
| Switch player | Tab / middle mouse | LB | SWITCH |
| Change camera | C | R3 | — |
| Pause | Esc | Start | — |

**USB / EasySMX controllers:** the bundled SDL controller database is loaded at boot (with built-in
EasySMX and generic-USB fallback mappings), every connected pad is discovered, and pads Windows/Godot
cannot map are read with the EasySMX D-input button order. **CONTROLLER SETUP** in the main menu lists
the connected pads and remaps buttons per pad. Plug the pad in and press a button once so the OS
exposes it. See `CONTROLS_AND_DEPLOY.md`, `Scripts/Core/Input/PadLayout.cs` and `Web/Controllers.gd`.

---

## 6. In‑game character editor

Open **Character Editor** from the main menu (or `--editor`). Tabs:

* **Body** — height, bulk, leg/arm length, head scale, shoulder width, skin tone. Each
  slider rebuilds the skeleton AND skinned mesh live.
* **Kit** — full/shirt name, number, role, six kit colours, long sleeves.
* **Face** — hair style/colour.
* **Skeleton** — pick any of the 18 bones and rotate X/Y/Z; show the bone overlay;
  reset a bone or the whole pose. Poses are stored in the character JSON and baked into
  the exported glTF skin.
* **Attributes** — pace, shooting, passing, defending, goalkeeping, stamina.
* **Files** — save/load character JSON, save/load whole squad JSON, **export `.glb`**
  (real glTF 2.0 with joints, inverse binds, weights, materials), **import external
  `.glb`/`.gltf`** for preview, apply the edited squad to the home team and play.

Animation preview: idle / run / kick / celebrate / keeper dive. User files live in Godot's
`user://characters/` and `user://exports/`; the editor has an "Open user data folder" button.

---

## 7. Architecture

- Scripts/Core: engine-free authoritative simulation, shared logic, AME and learned-motion inference.
- Scripts/Godot: Godot presentation and integration; SoccerClipRig loads the Sprite Forge GLB/clip library and optional LMM path; RigFactory retains the procedural rig fallback; World3D/MatchView render the match; GameApp and SelfTest provide the application shell and integration tests.
- Data: player manifest, models, motion clips and rig data.
- Web: separate GDScript Browser Edition.
- Tests: standalone .NET tests.
- Tools: build, asset validation, corpus, recording and CI tools.
- Server: authoritative private-room multiplayer server.

The architectural boundary is deliberate: MatchCore owns authoritative player/ball state; AME and the Godot rig are presentation-only. Any change to animation, rigging, LMM or rendering must prove that authoritative deterministic state hashes are unchanged when the presentation feature is enabled or disabled.

## 8. Testing and evidence

Run the repository's current build/test orchestrator from this directory:

```bash
python3 Tools/build.py --check
python3 Tools/build.py --platforms linux
python3 Tools/build.py --run
python3 Tools/build.py --serve
```

The exact test inventory and dated execution logs are in TEST_REPORT.md. Its historical test counts and platform matrix must not be represented as a current-main pass without a fresh run at the exact commit SHA. A CI job that is skipped, missing or run against another SHA is not a passing gate.

The required next quality layer is automated scenario evidence: deterministic 11v11 fixtures; match telemetry; AME foot-slide/contact/pop/query-cost metrics; replay/state-hash equivalence; AI shape/offside/turnover metrics; deterministic rendered captures and image measurements; online latency/loss/reconnect tests; and per-platform frame-time/memory budgets. Thresholds, commands, artifacts and failure rules are specified in TECHNICAL_AUDIT_2026-12-15.md, tracked by #378, and implemented through the deterministic scenario-runner issue #924.

### Play with friends

PLAY WITH FRIENDS supports local two-player and private-room WebSocket multiplayer. The server is authoritative for match state. The documented service is not production-secure: authentication, rate limiting, abuse controls and operational hardening remain open. See ONLINE.md and #377 before exposing it beyond trusted/private use.

### Cameras and presentation

The game includes multiple camera views, zoom, player-selection markers, stadium and HUD presentation. Their existence does not establish the current eFootball 27 visual target; image quality, player scale, face/kit fit and material response are measured by #734–#739 and #741.

---

## 9. Licensing / third party

* All game code, meshes, shaders, names and UI in this ZIP are original and released
  under the MIT license (`LICENSE.txt`).
* Godot Engine 4.7.2 — MIT. .NET 9 / C# — MIT. Godot export templates — MIT.
* No FIFA/PES/eFootball assets, branding, likenesses, kits, audio or proprietary code.
  Club names (Harrow United, Nordvik FC, …) are fictional.
