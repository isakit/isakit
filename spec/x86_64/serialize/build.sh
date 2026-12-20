#!/bin/sh
# Builds iii-serialize against a checkout of isa-tools.
#
#     build.sh ISA_TOOLS_DIR [BUILD_DIR]
#
# BUILD_DIR (default build/iii-serialize in the repository) becomes a dune
# workspace that links ISA_TOOLS_DIR and this directory, so that dune builds
# the libISA library of the checkout together with the serializer. The
# executable is BUILD_DIR/_build/default/serialize/iii_serialize.exe, and the
# interpreter of the same checkout, which the tests compare with, is
# BUILD_DIR/_build/default/isa-tools/bin/iii.exe. The interpreter is not built
# on macOS, whose linker does not accept the link flags of isa-tools. The OCaml
# switch needs the dependencies of isa-tools and msgpck.
set -eu

if [ $# -lt 1 ]; then
    echo "usage: build.sh ISA_TOOLS_DIR [BUILD_DIR]" >&2
    exit 2
fi

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
isa_tools=$(CDPATH= cd -- "$1" && pwd)
build=${2:-$here/../../../build/iii-serialize}

mkdir -p "$build"
build=$(CDPATH= cd -- "$build" && pwd)
ln -sfn "$isa_tools" "$build/isa-tools"
ln -sfn "$here" "$build/serialize"
echo "(lang dune 3.13)" > "$build/dune-workspace"
status=0
targets=./serialize/iii_serialize.exe
if [ "$(uname -s)" != Darwin ]; then
    targets="$targets ./isa-tools/bin/iii.exe"
fi
dune build --root "$build" $targets > "$build/build.log" 2>&1 || status=$?
grep -v -e '^Warning' -e 'isa_parser.mly' -e '^Read [0-9]* sample' \
    "$build/build.log" >&2 || true
if [ "$status" -ne 0 ]; then
    exit "$status"
fi
echo "$build/_build/default/serialize/iii_serialize.exe"
