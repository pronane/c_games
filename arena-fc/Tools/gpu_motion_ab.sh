#!/usr/bin/env bash
# #385 Learned Motion Matching A/B on a GPU box (RunPod): the same AI-vs-AI match recorded with clip
# playback and with --lmm, from the broadcast and shoulder cameras, with each run's gameplay report
# (planted-foot slide, transition discontinuity) and side-by-side videos.
#   bash Tools/gpu_motion_ab.sh OUT [frames=600] [seed=2026]
set -euo pipefail
OUT=$(realpath -m "$1"); FRAMES=${2:-600}; SEED=${3:-2026}
ARENA=$(cd "$(dirname "$0")/.." && pwd)
G=/opt/godot/Godot_v4.7.2-stable_mono_linux_x86_64/Godot_v4.7.2-stable_mono_linux.x86_64
export DOTNET_ROOT=/opt/dotnet PATH=/opt/dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
if [ ! -x "$G" ]; then
  apt-get update -qq && apt-get install -y -qq xvfb xauth unzip curl ffmpeg fonts-dejavu-core libvulkan1 libgl1 libegl1 \
    libgles2 libxi6 libxcursor1 libxinerama1 libxrandr2 libfontconfig1 > /dev/null
  mkdir -p /opt/godot && curl -fsSL -o /tmp/godot.zip \
    https://github.com/godotengine/godot-builds/releases/download/4.7.2-stable/Godot_v4.7.2-stable_mono_linux_x86_64.zip
  unzip -q -o /tmp/godot.zip -d /opt/godot && chmod +x "$G"
fi
if ! command -v dotnet > /dev/null || ! dotnet --list-sdks | grep -q '^9\.'; then
  curl -fsSL -o /tmp/dotnet-install.sh https://dot.net/v1/dotnet-install.sh
  bash /tmp/dotnet-install.sh --channel 9.0 --install-dir /opt/dotnet > /dev/null
fi
mkdir -p "$OUT"; cd "$ARENA"
if ! dotnet build -c Release -v:q > "$OUT/build.log" 2>&1; then grep -E "error" "$OUT/build.log" | sort -u | head; echo BUILD_FAILED; exit 1; fi
timeout 1200 "$G" --headless --path . --import > "$OUT/import.log" 2>&1 || true
for cam in 0 2; do
  for v in "clips:" "lmm:--lmm"; do
    n=${v%%:*}; a=${v#*:}; d="$OUT/${n}_cam$cam"; mkdir -p "$d"
    # shellcheck disable=SC2086
    timeout 1800 xvfb-run -a -s '-screen 0 1280x720x24' "$G" --path . --rendering-driver vulkan --audio-driver Dummy \
      --resolution 1280x720 --write-movie "$d/match.avi" --fixed-fps 30 --quit-after "$FRAMES" -- \
      --match --size 11 --seed "$SEED" --ai-vs-ai --camera "$cam" --gameplay-report "$d/gameplay.json" $a \
      > "$d/log.txt" 2>&1 < /dev/null || true
    ffmpeg -v error -y -i "$d/match.avi" -an -c:v libx264 -preset veryfast -crf 22 -pix_fmt yuv420p "$d/match.mp4"
    grep -m1 ARENA_FC_LMM "$d/log.txt" || true
    echo "DONE $n cam$cam"
  done
  F=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
  ffmpeg -v error -y -i "$OUT/clips_cam$cam/match.mp4" -i "$OUT/lmm_cam$cam/match.mp4" -filter_complex \
    "[0:v]drawtext=fontfile=$F:text='clips (database)':x=20:y=20:fontsize=36:fontcolor=yellow:box=1:boxcolor=black@0.5[a];\
     [1:v]drawtext=fontfile=$F:text='learned motion (LMM)':x=20:y=20:fontsize=36:fontcolor=yellow:box=1:boxcolor=black@0.5[b];\
     [a][b]hstack" -c:v libx264 -preset veryfast -crf 23 -pix_fmt yuv420p "$OUT/ab_cam$cam.mp4"
done
python3 - "$OUT" <<'PY'
import json, sys, glob, os
out = sys.argv[1]
for f in sorted(glob.glob(out + "/*_cam*/gameplay.json")):
    g = json.load(open(f))
    a = g.get("animation", g)
    keys = [k for k in a if any(s in k for s in ("slide", "discontinuity", "contact"))]
    print(os.path.basename(os.path.dirname(f)), {k: a[k] for k in keys})
PY
echo AB_DONE
