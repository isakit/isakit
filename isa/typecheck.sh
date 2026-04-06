#!/bin/sh

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$SCRIPT_DIR/extracted"
OVR="$SCRIPT_DIR/overrides"

# Matches herdtools7 Makefile type-check target: type-check the vanilla spec
# without runtime patches.
aslref --serialize-bin "$SCRIPT_DIR/spec.msgpack" --no-exec \
  "$OUT/features.asl" \
  "$OUT/pmu_event_types.asl" \
  "$OUT/shared_pseudocode.asl" \
  "$OUT/sysregs.asl" \
  "$OVR/type-checking-implementations.asl" \
  "$OVR/trbmpam_el1.asl" \
  "$OUT"/instructions/*.asl
