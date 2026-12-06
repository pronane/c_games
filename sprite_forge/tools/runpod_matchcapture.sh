#!/bin/sh
# Batch job for a GPU pod (RunPod or any CUDA box): match video -> Sprite Forge moves.
#   sh tools/runpod_matchcapture.sh FOOTAGE_DIR OUT_DIR [WORKERS] ["EXTRA MATCHCAPTURE ARGS"]
#   e.g. stock footage:  ... 6 "--footage-licence licence.json --min-height 80"   (Pexels run, 6 Dec 2026)
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=$2; mkdir -p "$OUT/models"
# onnxruntime-gpu 1.23+ wants CUDA 13; 1.22 matches the CUDA 12 / cuDNN 9 wheels most pod images ship
python3 -m pip install -q "onnxruntime-gpu==1.22.*" opencv-python-headless numpy scipy
python3 "$HERE/tools/fetch_models.py" --dir "$OUT/models" yolox_m_humanart rtmpose_l_halpe26
cp "$HERE/sforge/models/lifter_v1.onnx" "$HERE/sforge/models/lifter_v1.json" "$HERE/sforge/models/registry.json" "$OUT/models/"
python3 "$HERE/tools/matchcapture_batch.py" "$1" "$OUT" --workers "${3:-6}" --extra "${4:-}"
