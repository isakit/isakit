// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/state.yaml --check 20 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: isakit-smt %t.static.mlir --root write | FileCheck %s --check-prefix=SMT
// RUN: not isakit-spec %t.mlir --config %S/Inputs/state-unknown.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=UNKNOWN
// RUN: not isakit-spec %t.mlir --config %S/Inputs/state-constant.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONSTANT
// RUN: not isakit-spec %t.mlir --config %S/Inputs/state-integer.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=INTEGER
// RUN: isakit-spec %t.mlir --config %S/Inputs/state-partial.yaml \
// RUN:   -o %t.partial.mlir
// RUN: not isakit-smt %t.partial.mlir --root write 2>&1 \
// RUN:   | FileCheck %s --check-prefix=PARTIAL
// REQUIRES: aslref

// A configuration declares the state of its models, with a structure as its
// fields, in the order of the configuration, once each, and without the pinned
// parts.
// CHECK: isa.state = [
// CHECK-SAME: {path = "Flags.N", type = i1}
// CHECK-NOT: Flags.Z
// CHECK-SAME: {path = "Unused", type = i16}
// CHECK-SAME: {path = "A", type = !hw.array<4xi8>}
// CHECK-SAME: {path = "Count", range = [{{.*}}0{{.*}}, {{.*}}9{{.*}}], type = i5}
// CHECK-SAME: {path = "Mode", type = !isa.enum<"Kind", ["Off", "On"]>}

// The model holds the globals that no root uses.
// SMT-DAG: (declare-const s0.Unused (_ BitVec 16))
// SMT-DAG: (declare-const s1.A (Array (_ BitVec 2) (_ BitVec 8)))

// UNKNOWN: specialization error: the state path Missing is not a mutable global or a part of one
// CONSTANT: specialization error: the state path Fixed is not a mutable global or a part of one
// INTEGER: specialization error: the state path Wide has no residual type
// PARTIAL: the state of the configuration leaves out globals that the roots use: A, Mode
type Kind of enumeration { Off, On };
type FlagBits of record { N : bits(1), Z : boolean, P : boolean };
var Flags : FlagBits;
var Unused : bits(16);
var A : array[[4]] of bits(8);
var Count : integer{0..9} = ARBITRARY : integer{0..9};
var Mode : Kind;
var Wide : integer;
constant Fixed = '1';

func instr_write(instruction: bits(32))
begin
  A[[UInt(instruction[1:0])]] = instruction[9:2];
  Wide = 0;
  Mode = On;
end;

func main() => integer
begin
  return 0;
end;
