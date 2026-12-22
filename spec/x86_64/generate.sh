#!/bin/sh
# Extracts the x86-64 specification from a checkout of the Intel SDM, corrects
# it with sdm.patch, generates its decoder and encoding tree, and serializes it
# together with the supplement. It writes OUT_DIR/x86_64.msgpack, the encoding tree
# OUT_DIR/x86_64-encodings.json, and the notices of the SDM and the license of
# the supplement to OUT_DIR/notices/x86_64.
#
#     generate.sh SDM_DIR OUT_DIR
#
# The serializer and the standard library are taken from $III_SERIALIZE and
# $ISA_PATH as in serialize.sh, and the license of the supplement from
# $SUPPLEMENT_LICENSE (default the LICENSE of the repository).
set -eu

if [ $# -ne 2 ]; then
    echo "usage: generate.sh SDM_DIR OUT_DIR" >&2
    exit 2
fi

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
sdm=$1
mkdir -p "$2"
out=$(CDPATH= cd -- "$2" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/isakit-x86_64.XXXXXX")
trap 'rm -rf "$work"' EXIT

python3 -I "$here/extract.py" "$sdm" "$work" > /dev/null
(cd "$work" && git apply "$here/sdm.patch")
python3 -I "$here/decoder.py" "$work"
python3 -I "$here/encodings.py" "$work" "$out/x86_64-encodings.json" \
    --sdm "$sdm"
sh "$here/serialize.sh" "$work" "$out/x86_64.msgpack"

notices=$out/notices/x86_64
rm -rf "$notices"
mkdir -p "$notices"
cp "$sdm/License.md" "$notices/SDM-License.md"
cp "${SUPPLEMENT_LICENSE:-$here/../../LICENSE}" "$notices/supplement-LICENSE"
