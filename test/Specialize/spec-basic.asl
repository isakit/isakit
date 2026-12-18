// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/basic.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// With every operand fixed, the instruction reads one register and writes
// another.
// CHECK-LABEL: func.func @add_fixed(%arg0: i8 {isa.input = "global:R[1]", isa.length = 4 : i64})
// CHECK-SAME: {isa.output = "global:Mode.Z"}, i8 {isa.length = 4 : i64, isa.output = "global:R[2]"})
// CHECK: comb.add %arg0, %c5_i8 : i8

// Register numbers left free read and write the register array as a whole.
// CHECK-LABEL: func.func @add_regs(%arg0: i2 {isa.input = "encoding[1:0]"}
// CHECK-SAME: !hw.array<4xi8> {isa.input = "global:R"}
// CHECK-SAME: !hw.array<4xi8> {isa.output = "global:R"}
// CHECK-SAME: isa.encoding =
// CHECK: hw.array_get
// CHECK: hw.array_inject

// A split on bit 31 makes the width static in each copy, and an exception
// that leaves the root is an outcome with its payload.
// CHECK-LABEL: func.func @add_all(
// CHECK-SAME: !isa.enum<"Outcome", ["Exception_Undef", "Retired"]>
// CHECK-SAME: !hw.struct<code: i3> {isa.output = "payload:Undef"}

// Writing a pinned field ends with the outcome Unpinned unless it keeps its
// value.
// CHECK-LABEL: func.func @set_mode(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired", "Unpinned"]>

// A cut becomes an abstract operation.
// CHECK-LABEL: func.func @load(
// CHECK: isa.cut @Read(%{{.*}}) {isa.names = ["address"]} : (i5) -> i8

// CHECK-NOT: !ap.bits
// CHECK-NOT: {{ ap\.(int|bits|real)\.}}
var R : array[[4]] of bits(8);
type ModeType of record { EL: bits(2), Z: bit };
var Mode : ModeType;
type Undef of exception { code: integer };

func Write(d: integer, v: bits(8))
begin
  R[[d]] = v;
end;

func instr_add(instruction: bits(32))
begin
  let sf = instruction[31];
  let imm : bits(8) = instruction[9:2];
  let d = UInt(instruction[1:0]);
  let n = UInt(instruction[11:10]);
  if instruction[30] == '1' then
    throw Undef { code = 3 };
  end;
  let datasize : integer{4, 8} = if sf == '1' then 8 else 4;
  let operand = R[[n]][datasize-1:0];
  let result = operand + imm[datasize-1:0];
  Write(d, ZeroExtend{8}(result));
  if Mode.EL == '00' then
    Mode.Z = if IsZero(result) then '1' else '0';
  end;
end;

func instr_set_mode(instruction: bits(32))
begin
  Mode.EL = instruction[1:0];
end;

func Read(address: bits(5)) => bits(8)
begin
  return Zeros{8};
end;

func instr_load(instruction: bits(32))
begin
  R[[0]] = Read(instruction[4:0]);
end;

func main() => integer
begin
  return 0;
end;
