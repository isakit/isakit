#!/bin/sh
# Checks out herdtools7 at the commit below, builds aslref, and extracts and
# type-checks the Arm ASL specification.

set -e
cd "$(dirname "$0")"

HERDTOOLS7_COMMIT=78da20ecd704eaf4518b488be0620ae586bbd137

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

cd herd/libdir/asl-pseudocode
make -s USE_ARRAY_VARIABLES=--use-array-variables \
    shared_pseudocode.asl features.asl all_system_registers.asl \
    all_instructions.asl pmu_event_types.asl
../../../_build/default/asllib/aslref.exe --no-exec --version-eac1 \
    features.asl all_system_registers.asl all_instructions.asl \
    shared_pseudocode.asl type-checking-implementations.asl \
    pmu_event_types.asl trbmpam_el1.asl
