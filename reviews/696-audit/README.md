# 696 Graphics Stack Audit — 2f4b5832 + oval flip (89152e48)

## 1. Renderer
- `createRenderer()` WebGLRenderer antialias high-performance, pixelRatioCap per tier (ultra 2.0 / high 1.75 / performance 1.0, default high), shadowMap PCFShadowMap 2048→1024→512, toneMapping ACESFilmic 1.02, SRGB, shadowMap.enabled per tier.
- PMREM RoomEnvironment IBL envMap, intensity 0.45, one-time generation. Fog Fog(0xbcd3e8, 320,880).
- No post FX stack (no bloom, SSAO, vignette, colour grading beyond ACES). Noted as gap for sports readability.

## 2. Lighting
- Sun Directional 2.6 intensity at (120,150,-110), castShadow 2048 map, frustum S130 bias -0.0006, follows ball (target+120,150,-110).
- Hemi 0xbcd8f2/0x2e4d2c 0.85, fill Directional a8c4e8 0.55 at (-90,80,120). No time-of-day variation, soft shadows only PCF (no PCSS/VSM).

## 3. Materials
- Grass: CanvasTexture 2048×1740 procedural stripes (22) + corridor bands + noise, PlaneGeometry, MeshStandard roughness 0.92.
- Stadium: GLB (MCG-scale) MeshStandard receiveShadow, no PBR extension beyond IBL.
- Players: afl_player.glb / gaelic_player.glb, guernsey tinting via canvas, no PBR skin sheen beyond IBL.
- Ball: ball.glb oval 280×175mm, leather/seam/lace materials doubleSided PBR 0/0.42 roughness.

## 4. LOD
- `lod.ts` collects _lod1/_lod2 kits, distances per tier: ultra [22,48] / high [16,36] / performance [11,26] m, pixelRatioCap + shadows + shadowMapSize tiered. `pickLodLevel` + `setLodLevel` visibility flip, but shipped assets currently have no LOD nodes → empty list, per-frame skip (behaviour unchanged). `tools/build_afl_lods.py` bakes LODs offline. Not yet verified on GPU with frame-time percentiles.

## 5. Crowd
- `makeCrowd()` BoxGeometry placeholder now disabled by default (?crowd=1 to re-enable) after #673. No animated agents/shimmer, no reaction to score/contest. Gap for 696 req 4.

## 6. Pitch Detail
- Grass texture holds at broadcast distance, but close camera shows stretched texels/no wear/variation. Centre square highlight present. No wear, no normal map.

## 7. Performance/Quality Tiers
- Tiers exist and switch pixelRatio/shadows/LOD live, but no measured frame-time data on reference hardware/Nvidia Shield. No bloom/AO cost budgeted.

## Gaps vs 696 Acceptance
- PBR passable via IBL but no dedicated PBR tuning per surface.
- Post-stack missing (bloom, SSAO, vignette, grading) — next slice could add lightweight post via three/addons/postprocessing without cinematic excess.
- Lighting static, not time-of-day.
- Crowd needs AAA replacement (#691).
- LOD needs GPU verification before shipping.

## Next Suggested Slices
1. Lightweight post stack (UnrealBloomPass ~0.6 + SSAO + vignette shader) gated by tier.
2. Lighting pass: soft shadow PCSS or VSM, time-of-day preset.
3. Pitch normal/roughness detail + wear mask.
4. GPU frame-time capture harness for LOD validation.

