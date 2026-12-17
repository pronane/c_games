#!/usr/bin/env bash
# Side-by-side of the candidate balls, from recordings of the same kick (#781 S2).
#
#   bash docs/architecture/baselines/ball_ab_video.sh DIR
#
# DIR holds <variant>.mp4 for each variant the capture recorded, plus the logs.
# Writes DIR/ball-ab.mp4 (2x3 grid) and DIR/ORDER.txt naming what each cell is,
# so the video is never separated from what it shows.
#
# The recordings themselves come from the game with GF_KICK_REVIEW, one run per
# GF_BALL_PARAMS file: same script, same camera, same seed, different ball.
set -euo pipefail
# Repo root, wherever the caller is: the recordings are addressed relative
# to it, and one level of ../ is exactly the mistake this replaces.
cd "$(git rev-parse --show-toplevel)"
dir=${1:?usage: ball_ab_video.sh <capture-dir>}

variants=(
  "shipped:SHIPPED (CD 0.20 + BOUNCE)"
  "drag_cd025:DRAG CD 0.25"
  "drag_cd020:DRAG CD 0.20"
  "bounce:BOUNCE"
  "drag_bounce:DRAG + BOUNCE"
)

font=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
[ -f "$font" ] || font=$(find /usr/share/fonts -name 'DejaVuSans-Bold.ttf' -print -quit 2>/dev/null || true)

inputs=()
for entry in "${variants[@]}"; do
  name=${entry%%:*}
  test -s "$dir/$name.mp4" || { echo "missing $dir/$name.mp4" >&2; exit 1; }
  inputs+=(-i "$dir/$name.mp4")
done
# Sixth cell is a title card rather than a blank: the grid is 2x3 and an empty
# square reads as a missing recording. It is input 5.
inputs+=(-f lavfi -i "color=c=0x202020:s=640x360:r=30:d=${BALL_AB_CARD_SECONDS:-6}")

# Labelled first, plain second. The grid is the evidence and the captions are a
# convenience: if drawtext or a font is missing, a grid without labels still
# shows the five balls, and ORDER.txt says which cell is which.
compose() {
  local mode=$1
  local filters="" index=0 entry label
  for entry in "${variants[@]}"; do
    label=${entry#*:}
    if [ "$mode" = labels ]; then
      filters+="[${index}:v]scale=640:360,drawtext=fontfile='${font}':text='${label}':x=12:y=12:fontsize=24:fontcolor=white:box=1:boxcolor=black@0.55:boxborderw=8[v${index}];"
    else
      filters+="[${index}:v]scale=640:360[v${index}];"
    fi
    index=$((index + 1))
  done
  if [ "$mode" = labels ]; then
    filters+="[5:v]drawtext=fontfile='${font}':text='GAELIC BALL A/B':x=(w-tw)/2:y=110:fontsize=40:fontcolor=white,drawtext=fontfile='${font}':text='SAME KICK - FIVE BALLS':x=(w-tw)/2:y=170:fontsize=22:fontcolor=0xbbbbbb,drawtext=fontfile='${font}':text='(#781 S2)':x=(w-tw)/2:y=210:fontsize=20:fontcolor=0xbbbbbb[card];"
  else
    filters+="[5:v]null[card];"
  fi
  filters+="[v0][v1][v2]hstack=inputs=3[row0];[v3][v4][card]hstack=inputs=3[row1];[row0][row1]vstack=inputs=2[out]"
  ffmpeg -y -loglevel error "${inputs[@]}" \
    -filter_complex "$filters" -map "[out]" \
    -c:v libx264 -pix_fmt yuv420p -movflags +faststart "$dir/ball-ab.mp4"
}

if [ -n "${font:-}" ] && ffmpeg -hide_banner -filters 2>/dev/null | grep -q ' drawtext '; then
  if ! compose labels; then
    echo "labelled grid failed; composing without captions" >&2
    rm -f "$dir/ball-ab.mp4"
    compose plain
  fi
else
  echo "drawtext unavailable or no font found; composing without captions" >&2
  compose plain
fi

{
  echo "ball-ab.mp4: the same kick, recorded once per candidate ball."
  echo
  echo "top row, left to right: SHIPPED (CD 0.20 + BOUNCE), DRAG CD 0.25, DRAG CD 0.20"
  echo "bottom row: BOUNCE, DRAG + BOUNCE, title card"
  echo
  echo "Each clip is the game's own kick review script (GF_KICK_REVIEW) with"
  echo "GF_BALL_PARAMS pointing at shared/sports_core/params/<file>. The numbers"
  echo "behind what you see are in ball-ab.md and ball-ab.png, from the trace A/B."
  echo
  for entry in "${variants[@]}"; do
    name=${entry%%:*}
    echo "$name: $(grep -m1 '^BALL_PHYSICS model=' "$dir/$name.log" 2>/dev/null || echo 'no parameter line')"
  done
} > "$dir/ORDER.txt"

echo "wrote $dir/ball-ab.mp4"
