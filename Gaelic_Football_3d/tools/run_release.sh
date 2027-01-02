#!/bin/sh
set -eu
cd "$(dirname "$0")"
if [ -d lib ]; then
    if [ -n "${LD_LIBRARY_PATH:-}" ]; then
        LD_LIBRARY_PATH="$PWD/lib:$LD_LIBRARY_PATH"
    else
        LD_LIBRARY_PATH="$PWD/lib"
    fi
    export LD_LIBRARY_PATH
fi
exec ./gaelic_football "$@"
