#!/bin/sh
# Downloads the Arm XML release that the download manifest of an
# asl-pseudocode directory of herdtools7 names, extracts the ASL
# specification and the accesses to the System registers from it, corrects the
# specification with shared_pseudocode.patch, and type-checks and serializes
# them with aslref. It writes
# OUT_DIR/aarch64.msgpack, the accesses OUT_DIR/aarch64-sysregs.asl, the
# encoding tree OUT_DIR/aarch64-encodings.json, and the notices of the Arm
# files to OUT_DIR/notices/aarch64.
#
#     generate.sh PSEUDOCODE_DIR OUT_DIR
#
# The type checker is taken from $ASLREF (default aslref).
set -eu

if [ $# -ne 2 ]; then
    echo "usage: generate.sh PSEUDOCODE_DIR OUT_DIR" >&2
    exit 2
fi

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$2"
out=$(CDPATH= cd -- "$2" && pwd)
aslref=${ASLREF:-aslref}
cd "$1"

make -s USE_ARRAY_VARIABLES=--use-array-variables \
    shared_pseudocode.asl features.asl all_system_registers.asl \
    all_instructions.asl pmu_event_types.asl

# make keeps the shared pseudocode of an earlier run, which has the corrections.
if ! git apply --reverse --check "$here/shared_pseudocode.patch" 2>/dev/null
then
    git apply "$here/shared_pseudocode.patch"
fi

# Prints the value of a variable of the download manifest.
manifest() {
    sed -n "s/^$1=//p" download.manifest
}
release=$(manifest ARCHITECTURE_RELEASE)
isa=$(manifest ISA_A64_PREFIX)-$release
sysregs=$(manifest SYSREGS_PREFIX)-$release
features=$(manifest FEATURES_PREFIX)-$release

python3 -I "$here/sysregs.py" "$sysregs" "$out/aarch64-sysregs.asl"
"$aslref" --no-exec --version-eac1 --serialize-bin "$out/aarch64.msgpack" \
    features.asl all_system_registers.asl all_instructions.asl \
    shared_pseudocode.asl type-checking-implementations.asl \
    pmu_event_types.asl trbmpam_el1.asl \
    "$here/isakit.asl" "$out/aarch64-sysregs.asl"

python3 -I "$here/encodings.py" "$isa" "$out/aarch64-encodings.json" \
    --asl all_instructions.asl

notices=$out/notices/aarch64
rm -rf "$notices"
mkdir -p "$notices"
cp "$isa/xhtml/notice.html" "$notices/instructions-notice.html"
cp "$sysregs/xhtml/notice.html" "$notices/registers-notice.html"
python3 -I -c '
import json, sys
license = json.load(open(sys.argv[1]))["_meta"]["license"]
print(license["copyright"] + "\n\n" + license["info"], end="")
' "$features/Features.json" > "$notices/features-license.txt"
