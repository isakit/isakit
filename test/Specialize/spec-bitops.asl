// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/bitops.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// The positions of set bits and the count of set bits of dynamic bitvectors
// are chains of selections and sums without splits, a static set bit decides
// the bits below or above it, and alignments to dynamic powers of two use a
// shifted mask instead of a split on the exponent.
// CHECK-LABEL: func.func @scan(
// CHECK-NOT: cf.cond_br
// CHECK: return
// CHECK-LABEL: func.func @partial(
// CHECK-NOT: cf.cond_br
// CHECK: return
// CHECK-LABEL: func.func @align(
// CHECK: comb.shl
// CHECK-NOT: comb.icmp eq %arg
// CHECK: return
// CHECK-NOT: !ap.bits
// CHECK-NOT: {{ ap\.(int|bits|real)\.}}
var H : integer{-1..15};
var L : integer{0..16};
var C : integer{0..16};
var Z : integer{0..16};
var S : integer{0..15};
var A : bits(16);
var B : bits(16);
var D : bits(16);
var E : boolean;

func instr_scan(instruction: bits(32))
begin
  let x = instruction[15:0];
  H = HighestSetBit(x);
  L = LowestSetBit(x);
  C = BitCount(x);
  Z = CountLeadingZeroBits(x);
  S = CountLeadingSignBits(x);
end;

func instr_partial(instruction: bits(32))
begin
  let x = instruction[3:0] :: '0100' :: instruction[7:4] :: '0000';
  H = HighestSetBitNZ(x);
  L = LowestSetBitNZ(x);
  C = BitCount(x);
end;

func instr_align(instruction: bits(32))
begin
  let x = instruction[15:0];
  let p = UInt(instruction[19:16]);
  A = AlignDownP2{16}(x, p);
  B = AlignUpP2{16}(x, p);
  E = IsAlignedP2{16}(x, p);
  if p > 0 then
    D = AlignUp{16}(x, p as integer{1..16});
  end;
end;

func main() => integer
begin
  return 0;
end;
