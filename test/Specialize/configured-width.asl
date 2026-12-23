// RUN: rm -rf %t && mkdir -p %t
// RUN: %aslref --no-exec --serialize-bin %t/spec.msgpack %s
// RUN: isakit --spec=%t/spec.msgpack \
// RUN:   --config=%S/Inputs/configured-width.yaml --check=100 --emit=mlir \
// RUN:   | FileCheck %s
// RUN: sed "s/'11110000'/'1111'/" %S/Inputs/configured-width.yaml \
// RUN:   > %t/width.yaml
// RUN: not isakit --spec=%t/spec.msgpack --config=%t/width.yaml \
// RUN:   --emit=mlir 2>&1 | FileCheck %s --check-prefix=WIDTH
// RUN: sed 's/Level: 2/Level: 4/' %S/Inputs/configured-width.yaml \
// RUN:   > %t/range.yaml
// RUN: not isakit --spec=%t/spec.msgpack --config=%t/range.yaml \
// RUN:   --emit=mlir 2>&1 | FileCheck %s --check-prefix=RANGE
// RUN: sed '/wide/d' %S/Inputs/configured-width.yaml > %t/shape.yaml
// RUN: not isakit --spec=%t/spec.msgpack --config=%t/shape.yaml \
// RUN:   --emit=mlir 2>&1 | FileCheck %s --check-prefix=SHAPE
// RUN: sed -e '/^functions:/,$d' %t/shape.yaml > %t/state.yaml
// RUN: echo 'state: [V]' >> %t/state.yaml
// RUN: not isakit --spec=%t/spec.msgpack --config=%t/state.yaml \
// RUN:   --emit=lean-state 2>&1 | FileCheck %s --check-prefix=SHAPE
// REQUIRES: aslref

// A value of a choice has the width and the range of its type, and the choices
// that give the width of a mutable global need a value.
// CHECK-LABEL: func.func @mask(
// CHECK: return
// CHECK-LABEL: func.func @clear(
// CHECK-SAME: i16 {isa.input = "global:V"}
// WIDTH: error: invalid value for implementation choice "Mask"
// RANGE: error: invalid value for implementation choice "Level"
// SHAPE: error: implementation choice "wide" needs a value
readonly func ImpDefBool(s : string) => boolean
begin
  return ARBITRARY : boolean;
end;

readonly func ImpDefBits{N}(s : string) => bits(N)
begin
  return ARBITRARY : bits(N);
end;

impdef func Level() => integer{0..3}
begin
  return 0;
end;

let WIDTH : integer{8, 16} = if ImpDefBool("wide") then 16 else 8;
var V : bits(WIDTH);

func Mask(x : bits(8), b : bit) => bits(8)
begin
  if b == '1' then
    return x AND ImpDefBits{8}("Mask");
  elsif x == '00000000' then
    return Level()[7:0];
  end;
  return x;
end;

func Clear(x : bit)
begin
  V[0] = x;
end;

func main() => integer
begin
  return 0;
end;
