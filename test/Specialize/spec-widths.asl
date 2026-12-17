// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/widths.yaml --check 200 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// A width computed from free encoding bits is split on those bits, and the
// copies merge once their live values have the same widths, so each table
// has one entry per value of the bits.
// CHECK-LABEL: func.func @ones(%arg0: i3 {isa.input = "encoding[2:0]"})
// CHECK-COUNT-7: comb.icmp eq %arg0
// CHECK-NOT: comb.icmp
// CHECK: return

// A zero extension of ones is a mask that needs no split.
// CHECK-LABEL: func.func @mask(
// CHECK-NOT: comb.icmp
// CHECK: comb.shl
// CHECK: return

// Shifts by a free amount are split the same way.
// CHECK-LABEL: func.func @lsl(
// CHECK-LABEL: func.func @ror(

// CHECK-NOT: !ap.bits
// CHECK-NOT: {{ ap\.(int|bits|real)\.}}
var R : array[[4]] of bits(64);

func instr_ones(instruction: bits(32))
begin
  let s = UInt(instruction[2:0]);
  let v : bits(s+1) = Ones{s+1};
  R[[0]] = ZeroExtend{64}(v);
end;

func instr_mask(instruction: bits(32))
begin
  let s = UInt(instruction[2:0]);
  R[[0]] = ZeroExtend{64}(Ones{s+1});
end;

func instr_lsl(instruction: bits(32))
begin
  R[[2]] = LSL{64}(R[[1]], UInt(instruction[5:0]));
end;

func instr_ror(instruction: bits(32))
begin
  let m = (UInt(instruction[2:0]) + 3) MOD 64;
  R[[2]] = ROR{64}(R[[1]], m);
end;

func main() => integer
begin
  return 0;
end;
