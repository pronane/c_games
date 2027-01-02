#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$ROOT"

make
PYTHON=${PYTHON:-python3}
COMPILER=$(gcc --version | head -n 1)
"$PYTHON" tools/package_desktop.py \
    --platform linux-x64 \
    --binary "$ROOT/hurling_3d" \
    --output "$ROOT/dist" \
    --compiler "$COMPILER" \
    --raylib-version "${RAYLIB_VERSION:-}" \
    --smoke
