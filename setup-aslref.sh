#!/bin/sh
# Clones herdtools7, builds aslref, and extracts and type-checks the Arm ASL
# specification.

set -e
cd "$(dirname "$0")"
mkdir -p external
cd external

if [ ! -d herdtools7 ]; then
    git clone https://github.com/zyedidia/herdtools7
fi

cd herdtools7
dune build asllib/aslref.exe

cd herd/libdir/asl-pseudocode
make -s USE_ARRAY_VARIABLES=--use-array-variables \
    shared_pseudocode.asl features.asl all_system_registers.asl \
    all_instructions.asl pmu_event_types.asl
../../../_build/default/asllib/aslref.exe --no-exec --version-eac1 \
    features.asl all_system_registers.asl all_instructions.asl \
    shared_pseudocode.asl type-checking-implementations.asl \
    pmu_event_types.asl trbmpam_el1.asl
