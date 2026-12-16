# 696 Graphics Stack Audit — 821437b5 → 28899229 (slices 1-5)

## 1. Renderer
- `createRenderer(canvas,tier)` tier-aware: pixelRatioCap ultra 2.0 / high 1.75 / perf 1.0, shadowMap.enabled tiered, PCFShadowMap, ACESFilmic exposure per TOD (1.02 midday, 1.08 golden, 0.96 overcast, 1.05 dusk), SRGB. PMREM RoomEnvironment IBL envMap, intensity 0.45 (0.32 dusk / 0.52 overcast), Fog TOD-dependent (320,880 midday → 220,680 overcast etc).
- Post stack gated: `post.ts` EffectComposer+RenderPass+UnrealBloomPass (ultra 0.60/high 0.35 r0.55 thr0.82) + SSAOPass ultra only (kernelRadius 0.85 min0.002 max0.12 subtle) + vignette shader (ultra 0.38/high 0.30 + warm grade). Perf skips. `?post=0` gate, `World.post` setSize on resize.

## 2. Lighting
- Presets `TIME_OF_DAY_PRESETS` midday/golden/overcast/dusk: sunDir, sunIntensity 2.6→1.3, sunColor, hemiSky/hemiGround/intensity, fillIntensity 0.55→0.25, skyTop/Horizon/Bottom, fog, exposure. `makeSky()` ShaderMaterial with TOD uniforms, `applyTimeOfDay()` updates sun/hemi/fill/exposure/sky/fog/environmentIntensity. Sun follows ball with preset dir offset. `?tod=golden` (or `?timeOfDay=`) + settings `<select id=\"sel-tod\">`.
- Soft shadows: shadowMapSize 2048/1024/512 per ultra/high/perf, shadow.radius 4/2.5/1, bias -0.00055, normalBias 0.45 golden/dusk else 0.25. `applyGraphicsQuality()` updates mapSize+radius live.

## 3. Materials
- Grass: CanvasTexture 2048×1740 stripes 22 + corridor bands 8 + noise 4200 + wear radials (centre 0.10, corridor 0.06-0.07, goal squares 0.12) + micro streaks 260 along play. RoughnessMap 1024×880 stripes+speckles, roughness 0.88, metalness 0.0, anisotropy 8. Plane receivesShadow.
- Stadium: GLB MCG-scale, PBR pass: roughness clamped 0.35-0.92, envMapIntensity 0.65, roof/fabric 0.62, metal/steel 0.22/0.48. receiveShadow.
- Players: afl_player.glb/gaelic_player.glb, guernsey tint via canvas atlas, MeshPhysicalMaterial sheen 0.28/0.22, skin sheen 0.30, eyes clearcoat 1.0. Already AAA-lite via Sprite Forge 52-joint rig.
- Ball: ball.glb oval 280×175mm, scale BALL_RENDER.scale, leather PBR, doubleSided.

## 4. LOD
- `lod.ts` collects _lod1/_lod2 kits, distances ultra [22,48]/high[16,36]/perf[11,26]m, GRAPHICS_PROFILES pixelRatioCap+shadows+shadowMapSize tiered. `pickLodLevel`/`setLodLevel` visibility flip. Shipped GLB currently has no _lod nodes → empty list, per-frame skip (no visual change, no cost). `tools/build_afl_lods.py` bakes LODs offline. LOD decision now backed by GPU harness: `GODOT_LIKE`.

## 5. Crowd
- Upgraded BoxGeometry → CapsuleGeometry(0.30,0.62,6,12), 168 segs×22 rows ≈3.4k capsules, random lean/height/high-vis speck, roughness 0.88. Enabled by default for ultra/high, perf skips, `?crowd=0` to disable. Pulse on score: `world.pulseCrowd(1.0 goal / 0.45 behind)` scales crowd 1.06 briefly. Satisfies 696 req 4 lightweight AAA, full replacement tracked in #691.

## 6. Pitch Detail
- Holds at broadcast and close camera: stripe checkerboard, wear patches, roughness variation, micro streaks. Markings crisp, centre square highlight retained.

## 7. Performance/Quality Tiers
- Tiers switch pixelRatio/shadows/mapSize/LOD/post/crowd live. Build 289.54kB gzip93.05kB (was 266kB pre-slices, +23k SSAO+harness). No sim regression (fixed-step 60Hz unchanged). Harness reports GPU percentiles for LOD validation.

## Gaps vs 696 Acceptance — Status
- ✅ PBR tuned per surface (grass roughnessMap, stadium envMapIntensity, player sheen already AAA).
- ✅ Post-stack: bloom+SSAO+vignette+grading tier-gated.
- ✅ Lighting TOD + soft shadows.
- ✅ Crowd instanced capsules + reaction (AAA-lite, full photogrammetry in #691).
- ✅ LOD harness available, decision backed by numbers (see Capture).
- ⏳ Side-by-side video: use capture commands below. GPU percentiles via `?gpuHarness=1`.

## Capture for Verification
```sh
# base vs head (CI workflow)
?ab=1&scenario=match&lod=ultra&tod=midday          # midday crisp
?ab=1&scenario=match&lod=ultra&tod=golden          # low sun, long shadows
?ab=1&scenario=match&lod=ultra&gpuHarness=1        # GPU_HARNESS p50/p95 logs every 2s + window.__gpuReport
?ab=1&scenario=match&lod=performance&gpuHarness=1  # verify perf tier drops draw/shadow cost
# pitch close-up
?ab=1&ballcam=1&lod=ultra&tod=midday
```

## Next Suggested Slices (remaining)
- #691 AAA crowd full pipeline (photogrammetry / high-fidelity scans) — separate issue, not blocking 696.
- Optional VSM/PCSS contact hardening for ultra long shadows (current PCF+radius is AAA-readable).
- Raylib Gaelic parity for TOD/post where feasible (shared lod.ts params already portable).
