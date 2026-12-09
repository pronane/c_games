#!/usr/bin/env bash
# Side-by-side of the candidate balls, from recordings of the same kick (#781 S2).
#
#   bash docs/architecture/baselines/ball_ab_video.sh DIR
#
# DIR holds <variant>.mp4 for each variant the capture recorded, plus the logs.
# Writes DIR/ball-ab.mp4 (2x3 grid, labelled) and DIR/ORDER.txt naming what each
# cell is, so the video is never separated from what it shows.
#
# The recordings themselves come from the game with GF_KICK_REVIEW, one run per
# GF_BALL_PARAMS file: same script, same camera, same seed, different ball.
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=${1:?usage: ball_ab_video.sh <capture-dir>}

variants=(
  "shipped:SHIPPED (VACUUM)"
  "drag_cd025:DRAG CD 0.25"
  "drag_cd020:DRAG CD 0.20"
  "bounce:BOUNCE"
  "drag_bounce:DRAG + BOUNCE"
)
font=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
[ -f "$font" ] || font=$(find /usr/share/fonts -name 'DejaVuSans-Bold.ttf' -print -quit)

inputs=()
filters=""
index=0
for entry in "${variants[@]}"; do
  name=${entry%%:*}
  label=${entry#*:}
  test -s "$dir/$name.mp4" || { echo "missing $dir/$name.mp4" >&2; exit 1; }
  inputs+=(-i "$dir/$name.mp4")
  filters+="[${index}:v]scale=640:360,drawtext=fontfile='${font}':text='${label}':x=12:y=12:fontsize=24:fontcolor=white:box=1:boxcolor=black@0.55:boxborderw=8[v${index}];"
  index=$((index + 1))
done

# Sixth cell is a title card rather than a blank: the grid is 2x3 and an empty
# square reads as a missing recording.
inputs+=(-f lavfi -i "color=c=0x202020:s=640x360:d=${BALL_AB_CARD_SECONDS:-6}")
filters+="[${index}:v]drawtext=fontfile='${font}':text='GAELIC BALL A/B':x=(w-tw)/2:y=110:fontsize=40:fontcolor=white,drawtext=fontfile='${font}':text='SAME KICK - FIVE BALLS':x=(w-tw)/2:y=170:fontsize=22:fontcolor=0xbbbbbb,drawtext=fontfile='${font}':text='(#781 S2)':x=(w-tw)/2:y=210:fontsize=20:fontcolor=0xbbbbbb[card];"

filters+="[v0][v1][v2]hstack=inputs=3[row0];[v3][v4][card]hstack=inputs=3[row1];[row0][row1]vstack=inputs=2[out]"

ffmpeg -y -loglevel error "${inputs[@]}" \
  -filter_complex "${filters}" -map "[out]" \
  -c:v libx264 -pix_fmt yuv420p -movflags +faststart "$dir/ball-ab.mp4"

{
  echo "ball-ab.mp4: the same kick, recorded once per candidate ball."
  echo
  echo "top row, left to right: SHIPPED (VACUUM), DRAG CD 0.25, DRAG CD 0.20"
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
