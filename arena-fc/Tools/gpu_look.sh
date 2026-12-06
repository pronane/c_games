#!/usr/bin/env bash
# One-command GPU look check (#739): renders the same broadcast frame on Forward+ (Vulkan) for each variant, then a
# full-frame sheet and a player close-up sheet. Run on a Linux GPU box (RunPod A40 used so far) from a clone:
#
#   bash arena-fc/Tools/gpu_look.sh OUT "base:" "alb85:--qa-kit-alb 0.85" "rim1:--qa-kit-rim 0.1"
#
# Installs Godot 4.7.2 mono, .NET 9 and the X / Vulkan libraries on first use. Frame 400 of seed 2026, 11-a-side AI v
# AI, broadcast camera, 1280x720; variants take the QA flags of Boot.cs (--qa-*).  OUT/<name>.png, OUT/sheet.jpg,
# OUT/players.jpg, OUT/metrics.txt (pitch edges, detail, speckle - Tools/reference_metrics.py, graphics_benchmark).
set -euo pipefail
OUT=$(realpath -m "$1"); shift
ARENA=$(cd "$(dirname "$0")/.." && pwd)
G=/opt/godot/Godot_v4.7.2-stable_mono_linux_x86_64/Godot_v4.7.2-stable_mono_linux.x86_64
export DOTNET_ROOT=/opt/dotnet PATH=/opt/dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
if [ ! -x "$G" ]; then
  apt-get update -qq && apt-get install -y -qq xvfb xauth unzip curl libvulkan1 libgl1 libegl1 libgles2 libxi6 \
    libxcursor1 libxinerama1 libxrandr2 libfontconfig1 > /dev/null
  mkdir -p /opt/godot && curl -fsSL -o /tmp/godot.zip \
    https://github.com/godotengine/godot-builds/releases/download/4.7.2-stable/Godot_v4.7.2-stable_mono_linux_x86_64.zip
  unzip -q -o /tmp/godot.zip -d /opt/godot && chmod +x "$G"
fi
if ! command -v dotnet > /dev/null || ! dotnet --list-sdks | grep -q '^9\.'; then
  curl -fsSL -o /tmp/dotnet-install.sh https://dot.net/v1/dotnet-install.sh
  bash /tmp/dotnet-install.sh --channel 9.0 --install-dir /opt/dotnet > /dev/null
fi
pip install -q numpy pillow scipy > /dev/null 2>&1 || true
mkdir -p "$OUT"
cd "$ARENA"
if ! dotnet build -c Release -v:q > "$OUT/build.log" 2>&1; then grep -E "error" "$OUT/build.log" | sort -u | head; echo BUILD_FAILED; exit 1; fi
timeout 1200 "$G" --headless --path . --import > "$OUT/import.log" 2>&1 || true
names=()
for v in "$@"; do
  n=${v%%:*}; a=${v#*:}; names+=("$n"); mkdir -p "$OUT/$n"
  # shellcheck disable=SC2086
  timeout 900 xvfb-run -a -s '-screen 0 1280x720x24' "$G" --path . --rendering-driver vulkan --audio-driver Dummy \
    --resolution 1280x720 --write-movie "$OUT/$n/f.png" --fixed-fps 30 --quit-after 402 -- \
    --match --size 11 --seed 2026 --ai-vs-ai --camera 0 $a > "$OUT/$n/log.txt" 2>&1 < /dev/null || true
  cp "$OUT/$n/f00000400.png" "$OUT/$n.png" && rm -f "$OUT"/$n/f0*.png
  grep -m1 ARENA_FC_RENDER "$OUT/$n/log.txt" || true
  echo "DONE $n"
done
python3 - "$OUT" "${names[@]}" <<'EOF'
import sys, numpy as np
from PIL import Image, ImageDraw
sys.path.insert(0, "Tools")
out, names = sys.argv[1], sys.argv[2:]
boxes = [(1130, 330, 1210, 430), (395, 505, 475, 605), (530, 345, 610, 445), (580, 330, 660, 430), (230, 340, 310, 440)]
W, H = 200, 250
sheet = Image.new("RGB", (W * len(boxes), (H + 18) * len(names)))
d = ImageDraw.Draw(sheet)
lines = []
for r, n in enumerate(names):
    im = Image.open("%s/%s.png" % (out, n)).convert("RGB")
    d.text((4, r * (H + 18) + 3), n, fill=(255, 255, 0))
    for c, b in enumerate(boxes):
        sheet.paste(im.crop(b).resize((W, H), Image.LANCZOS), (c * W, r * (H + 18) + 18))
    try:
        import reference_metrics as R
        from graphics_benchmark import image_metrics
        m = image_metrics("%s/%s.png" % (out, n))
        lines.append("%-10s aa_pitch %.3f detail %.1f speckle %.3f" % (n, R.aa_pitch(np.asarray(im)), m.get("detail", 0), m.get("speckle_pct", 0)))
    except Exception as e:  # metrics are a bonus; the sheets are the check
        lines.append("%-10s metrics failed: %s" % (n, e))
sheet.save(out + "/players.jpg", quality=90)
full = [Image.open("%s/%s.png" % (out, n)).convert("RGB").resize((640, 360), Image.LANCZOS) for n in names]
fs = Image.new("RGB", (640 * min(2, len(full)), 360 * ((len(full) + 1) // 2)))
for i, im in enumerate(full):
    fs.paste(im, ((i % 2) * 640, (i // 2) * 360))
fs.save(out + "/sheet.jpg", quality=88)
open(out + "/metrics.txt", "w").write("\n".join(lines) + "\n")
print("\n".join(lines))
EOF
echo LOOK_DONE
