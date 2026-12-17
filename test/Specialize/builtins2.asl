// RUN: %aslref %s > %t.ref
// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-run %t.mlir > %t.out
// RUN: diff %t.ref %t.out
// RUN: isakit-opt %t.mlir --inline --mem2reg --canonicalize --cse -o %t.opt.mlir
// RUN: isakit-run %t.opt.mlir > %t.opt.out
// RUN: diff %t.ref %t.opt.out
// RUN: FileCheck %s --check-prefix=IR < %t.mlir
// REQUIRES: aslref

// The positions of set bits, the count of set bits, and the alignments of
// bitvectors to powers of two agree with their ASL definitions on every
// 8-bit value, and so do masks of low bits.
// IR: ap.bits.highest_set_bit
// IR: ap.bits.lowest_set_bit
// IR: ap.bits.count_ones
// IR-NOT: call @Ones
func Bits(x: bits(8))
begin
  print HighestSetBit(x); print " ";
  print LowestSetBit(x); print " ";
  print BitCount(x); print " ";
  print CountLeadingZeroBits(x); print " ";
  print CountLeadingSignBits(x);
  if !IsZero(x) then
    print " "; print HighestSetBitNZ(x); print " "; print LowestSetBitNZ(x);
  end;
  println;
end;

func Align(x: bits(8), p: integer{0..8})
begin
  print AlignDownP2{8}(x, p); print " ";
  print AlignUpP2{8}(x, p); print " ";
  print IsAlignedP2{8}(x, p);
  println;
end;

func AlignLog(x: bits(8), y: integer{1..7})
begin
  print AlignDown{8}(x, y); print " "; print AlignUp{8}(x, y);
  println;
end;

func Mask(k: integer{0..8})
begin
  print ZeroExtend{8}(Ones{k}); print " "; print ZeroExtend{16}(Ones{k});
  println;
end;

func main() => integer
begin
  for k = 0 to 8 do
    Mask(k);
  end;
  for i = 0 to 255 do
    let x : bits(8) = i[7:0];
    Bits(x);
    for p = 0 to 8 do
      Align(x, p);
    end;
    for y = 1 to 7 do
      AlignLog(x, y);
    end;
  end;
  return 0;
end;
