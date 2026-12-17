// RUN: %aslref %s | FileCheck %s
// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-run %t.mlir | FileCheck %s
// RUN: isakit-opt %t.mlir --inline --mem2reg --canonicalize --cse -o %t.opt.mlir
// RUN: isakit-run %t.opt.mlir | FileCheck %s
// RUN: FileCheck %s --check-prefix=IR < %t.mlir
// REQUIRES: aslref

// The builtins of the standard library agree with their ASL definitions,
// including shifts by at least the width.
// IR: ap.bits.shl
// IR: ap.bits.rotl
// IR: ap.bits.sext
// IR: ap.bits.replicate
// IR: ap.int.max
// CHECK:      0x50 0x00 0x0a 0x00 0xd2 0xff
// CHECK-NEXT: 0x5a 0x2d 0x5a
// CHECK-NEXT: 0x00a5 0xffa5 0xa5a5
// CHECK-NEXT: -3 20 7
func Show(a: bits(8), b: bits(8), c: bits(8))
begin
  print a; print " "; print b; print " "; print c;
end;

func Values(x: bits(8), n: integer{0..20}) => integer
begin
  Show(LSL{8}(x, 4), LSL{8}(x, n), LSR{8}(x, 4));
  print " ";
  Show(LSR{8}(x, n), ASR{8}(x, 1), ASR{8}(x, n));
  println "";
  Show(ROR{8}(x, n), ROL{8}(x, 3), ROR{8}(x, 12));
  println "";
  print ZeroExtend{16}(x); print " "; print SignExtend{16}(x); print " ";
  println Replicate{16}(x);
  println Min(-3, n), " ", Max(n, 7), " ", Abs(-7);
  return 0;
end;

func main() => integer
begin
  return Values('1010 0101', 20);
end;
