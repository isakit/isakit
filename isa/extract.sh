#!/bin/sh

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TOOL="$SCRIPT_DIR/../tools/asl-extract/asl-extract"

ISA_DIR="$SCRIPT_DIR/a64/ISA_A64_xml_A_profile-2025-12"
SYSREG_DIR="$SCRIPT_DIR/sysreg/SysReg_xml_A_profile-2025-12"
FEATURES_JSON="$SCRIPT_DIR/features/Features.json"
OUT_DIR="$SCRIPT_DIR/extracted"

# Build the extractor if needed.
if [ ! -f "$TOOL" ]; then
    echo "Building asl-extract..."
    (cd "$SCRIPT_DIR/../tools/asl-extract" && go build .)
fi

echo "Extracting to $OUT_DIR..."
"$TOOL" \
    -sysreg "$SYSREG_DIR" \
    -features "$FEATURES_JSON" \
    "$ISA_DIR" "$OUT_DIR"
