// RUN: rm -rf %t && mkdir -p %t
// RUN: %aslref --no-exec --serialize-bin %t/spec.msgpack %s
// RUN: isakit-import %t/spec.msgpack -o %t/spec.mlir
// RUN: isakit-spec %t/spec.mlir --config %S/Inputs/configured-global.yaml \
// RUN:   --check 50 | FileCheck %s
// RUN: not isakit-spec %t/spec.mlir \
// RUN:   --config %S/Inputs/configured-global-missing.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=MISSING
// RUN: sed 's/^features:/pinned: {TOTAL: 12}\nfeatures:/' \
// RUN:   %S/Inputs/configured-global-missing.yaml > %t/pin.yaml
// RUN: isakit-spec %t/spec.mlir --config %t/pin.yaml --check 50 \
// RUN:   | FileCheck %s
// RUN: sed 's/: 6/: six/' %S/Inputs/configured-global.yaml > %t/invalid.yaml
// RUN: not isakit-spec %t/spec.mlir --config %t/invalid.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=INVALID
// RUN: sed 's/^features:/cuts: [NumCounters]\nfeatures:/' \
// RUN:   %S/Inputs/configured-global.yaml > %t/cut.yaml
// RUN: not isakit-spec %t/spec.mlir --config %t/cut.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=CUT
// REQUIRES: aslref

// The initializers of immutable globals see the features and the
// implementation choices of the configuration. A global whose initializer
// depends on a choice without a valid value or on a cut, also through another
// global, is an error where it is read, unless it is pinned.
// CHECK-LABEL: func.func @count(
// CHECK: hw.constant 12 : i8
// CHECK: return
// MISSING: error: implementation choice "Number of counters" needs a value
// INVALID: error: invalid value for implementation choice "Number of counters"
// CUT: error: the initializer of a global calls the cut NumCounters
type Feature of enumeration {FEAT_WIDE, FEAT_NARROW};

var R : bits(8);

readonly func IsFeatureImplemented(f : Feature) => boolean
begin
  return FALSE;
end;

readonly func ImpDefInt(s : string) => integer
begin
  return ARBITRARY : integer;
end;

func NumCounters() => integer
begin
  return ImpDefInt("Number of counters");
end;

let COUNTERS : integer = NumCounters();
let TOTAL : integer = COUNTERS * (if IsFeatureImplemented(FEAT_WIDE) then 2 else 1);

func count(instruction : bits(32))
begin
  if TOTAL > 8 then
    R = TOTAL[7:0];
  else
    R = instruction[7:0];
  end;
end;

func main() => integer
begin
  return 0;
end;
