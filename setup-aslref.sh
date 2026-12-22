#!/bin/sh
# Checks out herdtools7 at the commit below, builds aslref, and generates the
# Arm ASL specification in external with spec/aarch64/generate.sh, which
# corrects it with spec/aarch64/shared_pseudocode.patch and writes
# external/aarch64.msgpack, its encoding tree
# external/aarch64-encodings.json, and the notices of the Arm files that the
# specification is extracted from to external/notices/aarch64. With the
# argument tools, it only builds aslref.

set -e
cd "$(dirname "$0")"
ROOT=$(pwd)

HERDTOOLS7_COMMIT=da12c35200d3ed57b9c099616c24d5f6f826f7af

mkdir -p external
if [ ! -e external/herdtools7 ]; then
    git init -q external/herdtools7
fi
if ! git -C external/herdtools7 cat-file -e "$HERDTOOLS7_COMMIT^{commit}" \
    2>/dev/null; then
    git -C external/herdtools7 fetch -q --depth 1 \
        https://github.com/isakit/herdtools7 "$HERDTOOLS7_COMMIT"
fi
if [ "$(git -C external/herdtools7 rev-parse HEAD 2>/dev/null)" != \
    "$HERDTOOLS7_COMMIT" ]; then
    git -C external/herdtools7 checkout -q "$HERDTOOLS7_COMMIT"
fi

cd external/herdtools7
dune build asllib/aslref.exe
if [ "${1-}" = tools ]; then
    exit
fi

ASLREF="$ROOT/external/herdtools7/_build/default/asllib/aslref.exe" \
    sh "$ROOT/spec/aarch64/generate.sh" herd/libdir/asl-pseudocode \
    "$ROOT/external"
