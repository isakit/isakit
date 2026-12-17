// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/reals.yaml --check 500 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// Dynamic reals become integer arithmetic on a sign, a magnitude, and an
// exponent: products, sums, scalings by dynamic powers of two, comparisons,
// roundings to integers, and logarithms are exact, and a quotient by a value
// that is not a power of two is rounded to odd, which keeps its comparison
// with a constant. The fraction a floor drops from a tiny negative real is
// close to one. A loop whose condition stays dynamic is split on the
// integer it depends on. A condition that a loop computes before it updates
// the values the condition depends on refines none of them.
// CHECK-LABEL: func.func @exact(
// CHECK-NOT: ap.real
// CHECK: return
// CHECK-LABEL: func.func @quotient(
// CHECK: comb.divu
// CHECK-NOT: ap.real
// CHECK: return
// CHECK-LABEL: func.func @fraction(
// CHECK-NOT: ap.real
// CHECK: return
// CHECK-LABEL: func.func @root(
// CHECK: return
// CHECK-LABEL: func.func @again(
// CHECK: return
var Down : integer;
var Up : integer;
var Zero : integer;
var Log : bits(8);
var Greater : boolean;
var Same : boolean;

func instr_exact(instruction: bits(32))
begin
  let a = SInt(instruction[7:0]);
  let e = UInt(instruction[11:8]);
  let x : real = Real(a) * 2.0^(e - 6);
  let y : real = (x * 3.0 + 1.5) - (Real(SInt(instruction[15:12])) / 4.0);
  Greater = y > 0.25;
  Same = Abs(x) == Abs(y);
  Down = RoundDown(y * 8.0);
  Up = RoundUp(y / 2.0);
  Zero = RoundTowardsZero((x - y) * 0.5^e);
  Log = if y != 0.0 then ILog2(y)[7:0] else Zeros{8};
end;

func instr_quotient(instruction: bits(32))
begin
  let a = UInt(instruction[7:0]);
  let b = UInt(instruction[11:8]) + 1;
  let q : real = Real(a) / Real(b);
  Greater = q > 3.0;
  Same = q == 0.0;
end;

func instr_fraction(instruction: bits(32))
begin
  let x : real = Real(SInt(instruction[7:0])) * 2.0^(-UInt(instruction[15:8]));
  let f : real = x - Real(RoundDown(x));
  Greater = f > 0.5;
  Same = f == 0.0;
  Log = if f != 0.0 then ILog2(f)[7:0] else Zeros{8};
end;

func instr_root(instruction: bits(32))
begin
  let a = UInt(instruction[7:0]);
  var b : integer = 0;
  while b * b < a do
    b = b + 1;
  end;
  Log = b[7:0];
end;

func instr_again(instruction: bits(32))
begin
  var x : integer = UInt(instruction[3:0]);
  var go : boolean = TRUE;
  while go do
    go = x < 10;
    x = x + 1;
  end;
  Log = x[7:0];
end;

func main() => integer
begin
  return 0;
end;
