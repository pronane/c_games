#!/usr/bin/env bash
# Render the graphics-benchmark shots: Tools/graphics_shots.sh OUT_DIR [renderer]
# Each shot is a screenshot plus a --graphics-report JSON (Scripts/Godot/GraphicsReport.cs).
# renderer: opengl3 (default: the web/mobile renderer, and what a GPU-less CI runner can draw)
#           or vulkan (Forward+, the desktop look; needs a GPU to finish in reasonable time).
set -euo pipefail
out="${1:?output dir}"; drv="${2:-opengl3}"
mkdir -p "$out"
failed=0
# --fixed-fps 60: every frame counts as 1/60 s however long it took to draw. The crowd, the flags and the nets
# move with the clock, and on a CI runner that put them somewhere else in every picture of the same code.
: "${GODOT:?set GODOT to the Godot binary}"
shot() {
  local name="$1"; shift
  echo "== $name"
  timeout 1200 xvfb-run -a -s "-screen 0 1920x1080x24" "$GODOT" --path . --rendering-driver "$drv" --fixed-fps 60 \
    --audio-driver Dummy --resolution 1920x1080 -- "$@" --screenshot \
    --shot-out "$out/$name.png" --graphics-report "$out/$name.json" > "$out/$name.log" 2>&1 || true
  test -s "$out/$name.png" && test -s "$out/$name.json" || { echo "::error::shot $name failed"; tail -20 "$out/$name.log"; failed=1; }
}
# The match shots are staged: --freeze-sim holds the kick-off line-up, so the frame only
# changes when the graphics do (a mid-match frame changed with every gameplay change).
# A base from before --freeze-sim existed can't stage them, so it skips them.
if grep -q -- '--freeze-sim' Scripts/Godot/Boot.cs; then
  shot broadcast --match --size 11 --seed 2026 --ai-vs-ai --camera 0 --freeze-sim --shot-frame 60
  shot close     --match --size 11 --seed 2026 --ai-vs-ai --camera 2 --freeze-sim --shot-frame 60
else
  echo "::notice::this checkout predates staged shots (--freeze-sim); skipping the match shots"
fi
shot player    --rigshot
shot face      --rigshot --rigshot-face
exit "$failed"
