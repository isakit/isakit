#!/bin/sh
# Serializes the typed AST of the extracted x86-64 specification together with
# the supplement and the generated decoder, with the checks of check.sh.
#
#     serialize.sh EXTRACTED_DIR OUTPUT [III_SERIALIZE_OPTIONS...]
#
# The serializer is taken from $III_SERIALIZE (default iii-serialize), which
# serialize/build.sh builds, and the standard library of isa-tools from
# $ISA_PATH, which is searched after the supplement and EXTRACTED_DIR. Unlike
# iii, the serializer does not search the standard library of an installation
# first, so $ISA_PATH should name the standard library that check.sh uses.
set -eu

if [ $# -lt 2 ]; then
    echo "usage: serialize.sh EXTRACTED_DIR OUTPUT [OPTIONS...]" >&2
    exit 2
fi

extracted=$(CDPATH= cd -- "$1" && pwd)
output=$2
shift 2
supplement=$(CDPATH= cd -- "$(dirname -- "$0")/supplement" && pwd)

ISA_PATH="$supplement:$extracted${ISA_PATH:+:$ISA_PATH}"
export ISA_PATH

exec "${III_SERIALIZE:-iii-serialize}" --lang-hex-is-bits \
    --max-errors 100000 --check-exception-markers --check-call-markers \
    -o "$output" "$@" \
    $(CDPATH= cd -- "$supplement" && ls *.isa) \
    definitions.isa operations.isa iforms.isa decoder.isa
