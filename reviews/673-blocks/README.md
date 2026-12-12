# 673 Random rendering blocks — before/after

## Root cause
`aussies_rules_3d/src/render/scene.ts:makeCrowd()` created ~4560 `BoxGeometry(0.62×1.15×0.55)` instances around the superellipse boundary as placeholder crowd. At wide/high broadcast angles (e.g. pressure-kick t150 cam -24,47.9,157.4, outside the wing), these BoxGeometry instances appeared between camera and field as large floating coloured blocks, forming arcs over the pitch, plus grey stadium roof/foreground slabs. This matched the user report "Random blocks appear" and baseline run 46928965840 attachments (review.jpg etc).

## Fix
Disabled placeholder crowd by default (`?crowd=1` to re-enable for debug). Added guard in `makeCrowd()` to return early unless `?crowd=1`. Stadium, grass, sky, players, ball, LED/scoreboard remain. Deferred AAA crowd to #691.

## Evidence
- Before: `before-t150-blocks.png` (pressure-kick fixture, ab=1&scenario=match&drive=manual, 150 ticks, cam -24,47.9,157.4) — shows ~100+ floating blocks over field, coloured palette matching `makeCrowd` palette, obscuring play.
- After: `after-t150-clean.png` same fixture/tick/camera — blocks absent, field, stadium walls, goals, players, ball, UI all present. No missing required objects; crowd is placeholder deferred, not required for playability.
- Additional clean checks: `before-t100-clean.png` vs `after-t50-clean.png` show close views unaffected; no spurious hides.

Commands:
```
npm --prefix aussies_rules_3d run build
python3 -m http.server 4189 --directory aussies_rules_3d/dist
# before build (old) and after build (new) both:
# http://localhost:4189/?ab=1&scenario=match&drive=manual&fixture=pressure-kick -> __advanceCapture(150) -> screenshot
```

Software render (SwiftShader), 1280×720, same revision 1f2cae65+fix, tick 150, no GPU/FPS claim. Human visual re-review required.

## Limitations
- Crowd removal is intentional placeholder deferral, not a regression of required art. Stadium cutaway from #681 remains.
- Full AAA crowd via scan/procedural equivalent tracked in #691.
- No arena-fc edits.

