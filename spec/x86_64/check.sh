#!/bin/sh
# Type checks the extracted x86-64 specification together with the supplement
# and the generated decoder.
#
#     check.sh EXTRACTED_DIR [III_OPTIONS...]
#
# EXTRACTED_DIR is the output directory of extract.py, where decoder.py has
# written decoder.isa. The isa-tools interpreter is taken from $III (default
# iii), and its standard library from $ISA_PATH, which is searched after the
# supplement and EXTRACTED_DIR.
set -eu

if [ $# -lt 1 ]; then
    echo "usage: check.sh EXTRACTED_DIR [III_OPTIONS...]" >&2
    exit 2
fi

extracted=$(CDPATH= cd -- "$1" && pwd)
shift
supplement=$(CDPATH= cd -- "$(dirname -- "$0")/supplement" && pwd)

ISA_PATH="$supplement:$extracted${ISA_PATH:+:$ISA_PATH}"
export ISA_PATH

exec "${III:-iii}" --nobanner --batchmode --lang-hex-is-bits \
    --max-errors 100000 --check-exception-markers --check-call-markers "$@" \
    $(CDPATH= cd -- "$supplement" && ls *.isa) \
    definitions.isa operations.isa iforms.isa decoder.isa \
    --exec ':quit'
