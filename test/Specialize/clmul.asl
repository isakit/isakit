// RUN: %aslref %s > %t.ref
// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-run %t.mlir > %t.out
// RUN: diff %t.ref %t.out
// RUN: isakit-opt %t.mlir --inline --mem2reg --canonicalize --cse -o %t.opt.mlir
// RUN: isakit-run %t.opt.mlir > %t.opt.out
// RUN: diff %t.ref %t.opt.out
// RUN: FileCheck %s --check-prefix=IR < %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/clmul.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// PolynomialMult of the Arm specification is carry-less multiplication, and
// agrees with its ASL definition on every pair of an 8-bit and a 4-bit value,
// on single bits, and on 64-bit values. Its calls import as
// ap.bits.clmul.
// IR: ap.bits.clmul
// IR-NOT: call @PolynomialMult

// The product of two dynamic bitvectors is one isa.clmul, and the product
// with a static bitvector is the exclusive or of shifted copies of the other.
// CHECK-LABEL: func.func @dynamic(
// CHECK: isa.clmul %{{.*}}, %{{.*}} : (i8, i8) -> i16
// CHECK-NOT: cf.cond_br
// CHECK: return
// CHECK-LABEL: func.func @constant(
// CHECK-NOT: isa.clmul
// CHECK: comb.xor
// CHECK: return
// CHECK-LABEL: func.func @constant_right(
// CHECK-NOT: isa.clmul
// CHECK: comb.xor
// CHECK: return
// CHECK-NOT: {{ ap\.(int|bits|real)\.}}
var P : bits(16);
var Q : bits(12);
var R : bits(12);

func PolynomialMult{M, N}(op1 : bits(M), op2 : bits(N)) => bits(M+N)
begin
    var result : bits(N + M) = Zeros{M+N};
    let extended_op2 : bits(N + M) = ZeroExtend{M+N}(op2);
    for i=0 to M-1 do
        if op1[i] == '1' then
            result = result XOR LSL(extended_op2, i);
        end;
    end;
    return result;
end;

func instr_dynamic(instruction: bits(32))
begin
  P = PolynomialMult{8, 8}(instruction[15:8], instruction[7:0]);
end;

func instr_constant(instruction: bits(32))
begin
  Q = PolynomialMult{4, 8}('1011', instruction[7:0]);
end;

func instr_constant_right(instruction: bits(32))
begin
  R = PolynomialMult{8, 4}(instruction[7:0], '1011');
end;

func main() => integer
begin
  for a = 0 to 255 do
    for b = 0 to 15 do
      print PolynomialMult{8, 4}(a[7:0], b[3:0]); print " ";
    end;
    println;
  end;
  print PolynomialMult{1, 1}('1', '1'); print " ";
  print PolynomialMult{1, 3}('0', '101'); print " ";
  print PolynomialMult{3, 1}('101', '1');
  println;
  print PolynomialMult{64, 64}(0x87e2c10e9a4b2f33[63:0], 0xc200000000000001[63:0]);
  println;
  print PolynomialMult{64, 64}(Ones{64}, Ones{64});
  println;
  return 0;
end;
