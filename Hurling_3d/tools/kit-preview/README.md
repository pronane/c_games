# Hurling kit & pose review preview

This is a browser-based review aid for the checked-in Hurling squad GLB and kit assets. It loads the 12 generated looks from `assets/hurler_squad.glb` and the authored clips from the same file.

## Run

```sh
cd Hurling_3d/tools/kit-preview
npm install
npm run dev -- --host 0.0.0.0
```

Open `/tools/kit-preview/` on the Vite preview. Select a squad look and animation, orbit the camera, or change the outfield palette and pattern. The default outfield recolor follows the runtime atlas thresholds, lighting-value adjustment, and pattern geometry in `src/main.c`; goalkeeper and official looks use their checked-in role textures. The kit normal and packed roughness/AO maps are sampled from `assets/textures/`.

## Scope

This uses Three.js browser PBR lighting, not the Raylib game renderer or the Hurling stadium. It is useful for inspecting mesh/UV/material presentation and authored clip poses, but cannot validate the game's shaders, shadows, pitch-scale readability, match camera, or human-motion authenticity. A separate in-game renderer review remains required for acceptance.
