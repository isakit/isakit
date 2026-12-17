// RUN: %aslref %s | FileCheck %s --check-prefix=EXEC
// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | isakit-opt --inline --mem2reg \
// RUN:   --canonicalize --cse --sccp --canonicalize --cse | FileCheck %s
// REQUIRES: aslref

// The interpreter output and the simplified import print the same values.

// EXEC:      0x36
// EXEC-NEXT: 0xc3
// EXEC-NEXT: 99
// EXEC-NEXT: 43
// EXEC-NEXT: 0x89
// EXEC-NEXT: 0x19
// EXEC-NEXT: 32
// EXEC-NEXT: 14
// EXEC-NEXT: 0x1a

// CHECK-LABEL: func.func @main
// CHECK-DAG: %[[B:.*]] = ap.bits.constant 54 : i8
// CHECK-DAG: %[[W:.*]] = ap.bits.constant 195 : i8
// CHECK-DAG: %[[C:.*]] = ap.int.constant 99
// CHECK-DAG: %[[P:.*]] = ap.int.constant 43
// CHECK-DAG: %[[F:.*]] = ap.bits.constant 137 : i8
// CHECK-DAG: %[[G:.*]] = ap.bits.constant 25 : i5
// CHECK-DAG: %[[D:.*]] = ap.int.constant 32
// CHECK-DAG: %[[U:.*]] = ap.int.constant 14
// CHECK-DAG: %[[S:.*]] = ap.bits.constant 26 : i6
// CHECK:      isa.print newline(%[[B]] : !ap.bits)
// CHECK-NEXT: isa.print newline(%[[W]] : !ap.bits)
// CHECK-NEXT: isa.print newline(%[[C]] : !ap.int)
// CHECK-NEXT: isa.print newline(%[[P]] : !ap.int)
// CHECK-NEXT: isa.print newline(%[[F]] : !ap.bits)
// CHECK-NEXT: isa.print newline(%[[G]] : !ap.bits)
// CHECK-NEXT: isa.print newline(%[[D]] : !ap.int)
// CHECK-NEXT: isa.print newline(%[[U]] : !ap.int)
// CHECK-NEXT: isa.print newline(%[[S]] : !ap.bits)

type Flags of bits(8) { [7] N, [6] Z, [3:0] mode };
type Point of record { x: integer, y: integer };

func widen{N}(x: bits(N)) => bits(2 * N)
begin
  return x :: NOT x;
end;

func classify(v: integer) => integer
begin
  if v < 0 then return -1;
  elsif v == 0 then return 0;
  else return 1;
  end;
end;

func swap(p: Point) => Point
begin
  return Point { x = p.y, y = p.x };
end;

func main() => integer
begin
  var b : bits(8) = '1010 0101';
  b[7:4] = '0011';
  b[1, 0] = '10';
  println(b);
  println(widen{4}('1100'));
  println(classify(-5) + classify(0) * 10 + classify(7) * 100);
  let p = swap(Point { x = 3, y = 4 });
  println(p.x * 10 + p.y);
  var f : Flags = Zeros{8};
  f.mode = '1001';
  f.N = '1';
  println(f);
  println(f.[N, mode]);
  var (q, r) = (17 DIVRM 5, 17 MOD 5);
  println(q * 10 + r);
  println(UInt('1111') + SInt('1111'));
  println(b[3 +: 4] :: b[1:0]);
  return 0;
end;
