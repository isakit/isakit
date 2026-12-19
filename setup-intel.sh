#!/bin/sh
# Checks out the Intel SDM and isa-tools at the commits below, installs the
# dependencies of isa-tools into a dedicated opam switch, builds iii-serialize
# and the iii interpreter of isa-tools with spec/x86_64/serialize/build.sh,
# and extracts the x86-64 specification from the SDM with the scripts of
# spec/x86_64. It writes the specification, type-checked and serialized
# together with the supplement, to external/x86_64.msgpack and its encoding
# tree to external/x86_64-encodings.json. It writes the notices of the SDM
# and the license of the supplement to external/notices/x86_64. The ia-spec
# release of the SDM commit names the specification in dist/CMakeLists.txt.
# ISAKIT_INTEL_SWITCH names an existing opam switch to use instead.

set -e
cd "$(dirname "$0")"
ROOT=$(pwd)

SWITCH=${ISAKIT_INTEL_SWITCH:-isakit-intel}
OCAML=ocaml-base-compiler.5.4.1
SDM_COMMIT=35eface1b7ee003a1cda95005ec5fd83de658a64
ISA_TOOLS_COMMIT=4439c1e2f514682cb1c098448247849f90bbeaa3

mkdir -p external build

# Checks out a commit of a repository in a directory, fetching only that
# commit when the directory does not have it.
checkout() {
    if [ ! -e "$1" ]; then
        git init -q "$1"
    fi
    if ! git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null; then
        git -C "$1" fetch -q --depth 1 "$2" "$3"
    fi
    if [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" != "$3" ]; then
        git -C "$1" checkout -q "$3"
    fi
}
checkout external/SDM https://github.com/intel/SDM "$SDM_COMMIT"
checkout external/isa-tools https://github.com/IntelLabs/isa-tools \
    "$ISA_TOOLS_COMMIT"

if ! opam switch list --short | grep -qxF "$SWITCH"; then
    opam switch create "$SWITCH" "$OCAML" --no-switch -y
fi
opam install --switch="$SWITCH" -y dune menhir zarith yojson ocolor \
    linenoise z3.4.15.2 msgpck
opam exec --switch="$SWITCH" -- \
    sh spec/x86_64/serialize/build.sh external/isa-tools > /dev/null

WORK=build/x86_64-spec
rm -rf "$WORK"
python3 spec/x86_64/extract.py external/SDM "$WORK" > /dev/null
python3 spec/x86_64/decoder.py "$WORK"
python3 spec/x86_64/encodings.py "$WORK" external/x86_64-encodings.json \
    --sdm external/SDM
III_SERIALIZE="$ROOT/build/iii-serialize/_build/default/serialize/iii_serialize.exe" \
    ISA_PATH="$ROOT/external/isa-tools" \
    sh spec/x86_64/serialize.sh "$WORK" external/x86_64.msgpack

mkdir -p external/notices/x86_64
cp external/SDM/License.md external/notices/x86_64/SDM-License.md
cp LICENSE external/notices/x86_64/supplement-LICENSE
