# SHIELD_DELIVERY: NVIDIA Shield delivery route and render budget (#828)

**Status: accepted (pending owner confirmation on hardware).** Scope: how the
Gaelic Football and Hurling builds reach an NVIDIA Shield at >= 30 fps, what the
GL surface requires, and what stands in the way. Parent: #317, #696. Related:
#503 (real-device numbers stay separate from SwiftShader), #303, #822.

## Decision

**Deliver as a native raylib `PLATFORM_ANDROID` build (APK, GLES 3.0 preferred,
GLES 2.0 + `OES_depth_texture` as the floor), using raylib's official Android
backend in the vendored raylib 5.5 tree.** The Shield runs Android TV; the
gamepad arrives as a standard HID/SDL-mapped joystick, which raylib already
consumes through `gamecontrollerdb.txt`.

Rejected alternatives:

| Route | Why not |
|---|---|
| Streamed from a PC (Moonlight / GameStream) | Satisfies "30 fps on the Shield" only by measuring the PC. The per-stage budget work would never be validated on the device class that needs it. Keep as an owner fallback, not the delivery route. |
| RetroArch / libretro core | raylib owns the window/input loop; a core would rewrite the platform layer. No libretro path exists in the codebase. |
| GL4ES / translation layers on Android TV | Unmeasured per-frame overhead on top of an already tight 33.3 ms budget; adds a dependency we cannot test here. |

## Measured GL surface (inventory, not assumptions)

Counted from the tree at commit `1d519cc3`:

| Surface | Count | GLES status |
|---|---|---|
| Raw GL calls in `glmin.h` (glEnable, glDisable, glStencilFunc, glStencilOp, glClearStencil, glClear) | 6 | All core GLES 2.0. Windows imports from `opengl32.dll`; Android resolves from `libGLESv2.so`. |
| `glGetString(GL_RENDERER)` in `stadium.c` (`probeGpuTier`) | 1 | Core GLES 2.0. |
| Other raw GL in `Gaelic_Football_3d/src`, `Hurling_3d/src`, `shared/` | 0 | — (searched glBindBuffer/glTexImage/glUniform/glDrawElements/glMapBuffer/…) |
| Embedded shaders (`stadium.c`: LIT_VS/LIT_FS, FLAT_VS/FLAT_FS, SKIN_VS, FLAT_SKIN_VS) | 5 per game | **Blocker: `#version 330` desktop GLSL.** Needs `#version 300 es` variants (syntax is otherwise `in/out/texture()`-compatible) or a preamble rewrite + `precision` qualifiers. |
| GPU skinning path | custom | Pure rlgl (`rlEnableShader`, `rlSetUniformMatrices`, bone attribs 7/8); stock `SUPPORT_GPU_SKINNING` is off and unused. Portable as-is. |
| Shadow-map sampling (`texture(shadowMap, …).r`) | in LIT_FS | Depth textures: core GLES 3.0; GLES 2.0 needs `OES_depth_texture`. Lower tiers already have planar/blob shadows (`shadow_mode`, `planar_shadow_dist`). |
| raylib vendored build | `TurboTumble64/deps/raylib-5.5` | `GRAPHICS_API_OPENGL_ES2` / `ES3` paths present (137 references in `rlgl.h`); Android backend included. |

## Measured blocker list (prototype binary is out of reach in this sandbox)

1. **Shader port** (blocking, small): 5 shader strings x 2 games need ES
   variants. No new shading features (#696 non-goal) — mechanical translation
   plus `precision` lines.
2. **Android build glue** (blocking): no NDK/SDK in the build sandbox; the
   games need a gradle/`android_native_app_glue` template, APK asset packaging
   for `assets/` (raylib's `android_main` asset IO), and a manifest with
   gamepad/leanback entries. Same for both games via a shared template.
3. **Depth-texture fallback** (design, half-done): ES2 devices must land on
   blob/planar shadows (`shadow_mode 0/planar`); the tier system already
   models this — the governor (below) makes it runtime-selectable.
4. **CI has no GPU**: all existing bench evidence is xvfb software GL
   (`gaelic-motion-visual.yml`, `gaelic-frontend-baseline.yml`). Per #503,
   SwiftShader numbers are labelled software-GL and never presented as device
   numbers. Shield/laptop numbers come from `--bench-report` runs on hardware.

## Render budget table (targets, not measurements)

30 fps floor = 33.3 ms/frame; 60 fps target = 16.6 ms/frame. Numbers are
**budgets** until captured with `--bench-report` (PR 3) on the named device;
every captured number must cite device + driver + resolution + raylib version +
command + commit (acceptance of #828). Sim time is presentation-independent
(#822) and never scaled by the governor.

| Stage | Shield 30 fps floor | 60 fps target | Owner laptop | Low-end Windows GPU (UHD 620 class) |
|---|---|---|---|---|
| Sim (`tUpdate`) | <= 6.0 ms | <= 6.0 ms | _capture_ | _capture_ |
| Animation / skinning (`tSkin`) | <= 8.0 ms | <= 3.5 ms | _capture_ | _capture_ |
| Shadows (part of `tWorld`) | <= 4.0 ms | <= 2.0 ms | _capture_ | _capture_ |
| World draw (`tWorld`) | <= 8.0 ms | <= 3.5 ms | _capture_ | _capture_ |
| HUD (`tHud`) | <= 2.0 ms | <= 1.0 ms | _capture_ | _capture_ |
| Swap / present (`tSwap`) | <= 5.3 ms | <= 0.6 ms | _capture_ | _capture_ |
| **Frame (p95)** | **<= 33.3 ms** | **<= 16.6 ms** | _capture_ | _capture_ |

Named reference devices: NVIDIA Shield TV 2019 (Tegra X1+, Android TV,
GLES 3.2); owner's Windows laptop (GPU unknown — one `--bench-report` capture
requested, filled in by the owner); low-end Windows reference = Intel UHD 620
class. CI/xvfb SwiftShader runs are recorded separately as software-GL.

## Governor contract (implemented in PR 2)

Presentation-only (`#822` boundary: sim input/output never touched):

- Rolling frame-time monitor: EMA + p95 over a ~120-frame window.
- Degradation ladder (data, not code branches): base -> shadow resolution
  halved -> blob/planar shadows only -> crowd stride + LOD distance down ->
  skin mode (whichever measured faster) -> post-processing off (bloom/SSAO/FXAA)
  -> render scale down (floor).
- Hysteresis: step down when p95 > 33.3 ms sustained; step up only when p95
  < ~22 ms sustained; **>= 10 s cooldown between any two changes** (acceptance:
  <= 1 tier change per 10 s in a steady scene).
- Manual override (pin a step) and an off switch; every change logged.
- Shared implementation for Gaelic and Hurling (`shared/gaa/frame_governor.*`),
  unit-tested without raylib; sim-hash guard test proves governor on == off.

## Consequences

- The games' existing tier knobs (`GaaRenderConfig` in
  `shared/gaa/gaa_render_tier.h`) become the governor's actuator surface; no
  new shader features are added (#696).
- `--bench-report` (PR 3) is the only vehicle for device numbers; READMEs and
  PR bodies cite device + command + commit for every fps claim.
- The Android template lands when the owner can build/sign APKs; until then
  the blocker list above is the deliverable of this ADR.
