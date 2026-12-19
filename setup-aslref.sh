#!/bin/sh
# Checks out herdtools7 at the commit below, builds aslref, extracts the Arm
# ASL specification, and type-checks and serializes it to
# external/aarch64.msgpack. It writes the encoding tree of the specification
# to external/aarch64-encodings.json.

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

cd herd/libdir/asl-pseudocode
make -s USE_ARRAY_VARIABLES=--use-array-variables \
    shared_pseudocode.asl features.asl all_system_registers.asl \
    all_instructions.asl pmu_event_types.asl
../../../_build/default/asllib/aslref.exe --no-exec --version-eac1 \
    --serialize-bin "$ROOT/external/aarch64.msgpack" \
    features.asl all_system_registers.asl all_instructions.asl \
    shared_pseudocode.asl type-checking-implementations.asl \
    pmu_event_types.asl trbmpam_el1.asl

RELEASE=$(sed -n 's/^ARCHITECTURE_RELEASE=//p' download.manifest)
python3 -I "$ROOT/spec/aarch64/encodings.py" \
    "ISA_A64_xml_A_profile-$RELEASE" "$ROOT/external/aarch64-encodings.json" \
    --asl all_instructions.asl
