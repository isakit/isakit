// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/partial-pin.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/partial-pin-width.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=WIDTH
// RUN: not isakit-spec %t.mlir --config %S/Inputs/partial-pin-array.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=ARRAY
// REQUIRES: aslref

// A value pinned with free bits leaves the global an input whose pinned bits
// read as constants, so the traps that bit 7 and bit 0 decide are gone and
// the mode in bits 3 and 2 stays dynamic.
// CHECK-LABEL: func.func @mode(
// CHECK-SAME: isa.input = "global:Ctrl"
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>
// CHECK: comb.extract %{{.*}} from 2 : (i8) -> i2

// A write of the free bits keeps the pin.
// CHECK-LABEL: func.func @write_free(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// A write of a pinned bit ends with the outcome Unpinned.
// CHECK-LABEL: func.func @write_trap(
// CHECK-SAME: !isa.enum<"Outcome", ["Unpinned"]>

// A write of a dynamic value compares the pinned bits at run time.
// CHECK-LABEL: func.func @write_any(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired", "Unpinned"]>
// CHECK: comb.icmp eq

// Writes of the free bits on two paths keep the pinned bits constant where
// the paths meet, so they need no comparison at run time.
// CHECK-LABEL: func.func @write_paths(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// A copy of another global compares the pinned bits at run time.
// CHECK-LABEL: func.func @copy_record(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired", "Unpinned"]>
// CHECK: comb.icmp eq

// A pattern must have the width of its bitvector.
// WIDTH: specialization error: invalid value 000xx01 for Ctrl

// An element of an array cannot have free bits, since a read of the whole
// array would not see the pinned bits.
// ARRAY: specialization error: invalid value 0000xx01 for A[1]
var Ctrl : bits(8);
var A : array[[4]] of bits(8);
var Out : bits(8);
type Pair of record { b : bits(4) };
var PA : Pair;
var PB : Pair;
type Trap of exception { code: integer };

func instr_mode(instruction: bits(32))
begin
  if Ctrl[7] == '1' || Ctrl[0] == '0' then
    throw Trap { code = 1 };
  end;
  case Ctrl[3:2] of
    when '00' => Out = '00000001';
    when '01' => Out = '00000010';
    otherwise => Out = '00000100';
  end;
end;

func instr_write_free(instruction: bits(32))
begin
  Ctrl[3:2] = instruction[1:0];
end;

func instr_write_trap(instruction: bits(32))
begin
  Ctrl[7] = '1';
end;

func instr_write_any(instruction: bits(32))
begin
  Ctrl = instruction[7:0];
end;

func instr_write_paths(instruction: bits(32))
begin
  if instruction[0] == '1' then
    Ctrl[3:2] = instruction[2:1];
  else
    Ctrl[3:2] = instruction[4:3];
  end;
end;

func instr_copy_record(instruction: bits(32))
begin
  PA = PB;
end;

func main() => integer
begin
  return 0;
end;
