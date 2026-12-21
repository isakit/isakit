// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/cuts.yaml --check 200 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/cuts-unbounded.yaml \
// RUN:   --only unbounded 2>&1 | FileCheck %s --check-prefix=UNBOUNDED
// RUN: not isakit-spec %t.mlir --config %S/Inputs/cuts-unbounded.yaml \
// RUN:   --only asserted 2>&1 | FileCheck %s --check-prefix=ASSERTED
// REQUIRES: aslref

// The elements of a tuple that a cut returns have the widths and the ranges of
// their types, whether the caller declares, assigns, or discards them.
// CHECK-LABEL: func.func @assigned(
// CHECK: isa.cut @Load({{.*}}) parameters [8] {{.*}} -> !hw.struct<"0": i8, "1": i1>
// CHECK: isa.cut @Load({{.*}}) parameters [16] {{.*}} -> !hw.struct<"0": i16, "1": i1>
// CHECK-LABEL: func.func @nested(
// CHECK: isa.cut @Both({{.*}}) {{.*}}isa.ranges = [unit, unit, [#ap.int<1> : !ap.int, #ap.int<6> : !ap.int]]{{.*}} -> !hw.struct<"0": !hw.struct<"0": i4, "1": i1>, "1": i4>

// In a loop, the types of a result are those of the current iteration.
// CHECK-LABEL: func.func @loop(
// CHECK: isa.cut @Pick({{.*}}) parameters [8] {{.*}}isa.ranges = [unit, [#ap.int<0> : !ap.int, #ap.int<8> : !ap.int]]{{.*}} -> !hw.struct<"0": i8, "1": i5>
// CHECK: isa.cut @Pick({{.*}}) parameters [16] {{.*}}isa.ranges = [unit, [#ap.int<0> : !ap.int, #ap.int<16> : !ap.int]]{{.*}} -> !hw.struct<"0": i16, "1": i6>
// CHECK: comb.icmp eq %{{.*}}, %c12_i6
// CHECK: return

// The booleans and labels of a result have their types when nothing reads
// them.
// CHECK-LABEL: func.func @unread(
// CHECK: isa.cut @Status({{.*}}) {{.*}} -> !hw.struct<"0": i1, "1": i1, "2": !hw.struct<kind: !isa.enum<"Kind", ["None", "Some"]>, valid: i1>>
// CHECK: return

// The width of a result may be a quotient, whose divisor the caller gives.
// CHECK-LABEL: func.func @quotient(
// CHECK: isa.cut @Part({{.*}}) parameters [16, 1] {{.*}} -> i16
// CHECK: isa.cut @Part({{.*}}) parameters [16, 2] {{.*}} -> i8
// CHECK: return

// UNBOUNDED: specialization error: the field 0 of the result of a cut has no static type
// UNBOUNDED-NEXT: in instr_unbounded

// An assertion on one path says nothing about the result on the others.
// ASSERTED: specialization error: the field 0 of the result of a cut has no static type
// ASSERTED-NEXT: in instr_asserted
var R : array[[4]] of bits(16);

func Load{N : integer{8, 16}}(address : bits(5)) => (bits(N), boolean)
begin
  return (Zeros{N}, FALSE);
end;

func instr_assigned(instruction : bits(32))
begin
  var data : bits(8);
  var wide : bits(16);
  var fault : boolean;
  (data, fault) = Load{8}(instruction[4:0]);
  if fault then return; end;
  (wide, -) = Load{16}(instruction[4:0]);
  R[[0]] = ZeroExtend{16}(data) + wide;
end;

func Both(address : bits(5)) => ((bits(4), boolean), integer{1..6})
begin
  return ((Zeros{4}, FALSE), 1);
end;

func instr_nested(instruction : bits(32))
begin
  var low : (bits(4), boolean);
  var n : integer{1..6};
  (low, n) = Both(instruction[4:0]);
  if low.item1 then
    R[[0]] = ZeroExtend{16}(low.item0);
  end;
  let width = n;
  R[[1]] = ZeroExtend{16}(Ones{width});
end;

func Pick{N : integer{8, 16}}(address : bits(5)) => (bits(N), integer{0..N})
begin
  return (Zeros{N}, 0);
end;

func instr_loop(instruction : bits(32))
begin
  var n : integer;
  for k = 1 to 2 do
    (-, n) = Pick{8 * k}(instruction[4:0]);
  end;
  if n == 12 then R[[0]] = Ones{16}; end;
end;

type Kind of enumeration { None, Some };
type Info of record { kind : Kind, valid : boolean };

func Status(address : bits(5)) => (boolean, boolean, Info)
begin
  return (FALSE, FALSE, Info { kind = None, valid = FALSE });
end;

func instr_unread(instruction : bits(32))
begin
  var fault : boolean;
  (fault, -, -) = Status(instruction[4:0]);
  if !fault then R[[0]] = Ones{16}; end;
end;

func Count(address : bits(5)) => (integer, boolean)
begin
  return (0, FALSE);
end;

func instr_unbounded(instruction : bits(32))
begin
  var n : integer;
  var fault : boolean;
  (n, fault) = Count(instruction[4:0]);
  if !fault && n == 3 then R[[0]] = Ones{16}; end;
end;

func instr_asserted(instruction : bits(32))
begin
  let (n, fault) = Count(instruction[4:0]);
  if n == 12 then R[[1]] = Ones{16}; end;
  if fault then
    let width = n as integer{0..3};
    R[[0]] = ZeroExtend{16}(Ones{width});
  end;
end;

func Part{N : integer{8, 16}, D : integer{1, 2}}(address : bits(5)) => bits(N DIV D)
begin
  return Zeros{N DIV D};
end;

func instr_quotient(instruction : bits(32))
begin
  for k = 1 to 2 do
    let d = k as integer{1, 2};
    let part = Part{16, d}(instruction[4:0]);
    R[[k]] = ZeroExtend{16}(part);
  end;
end;

func main() => integer
begin
  return 0;
end;
