// RUN: %aslref --no-exec --serialize-bin %t.dev.msgpack %s
// RUN: isakit-import %t.dev.msgpack | isakit-opt --inline --mem2reg \
// RUN:   --canonicalize --cse --sccp --canonicalize \
// RUN:   | FileCheck %s --check-prefix=DEV
// RUN: %aslref --version-eac2 --no-exec --serialize-bin %t.eac2.msgpack %s
// RUN: isakit-import %t.eac2.msgpack | isakit-opt --inline --mem2reg \
// RUN:   --canonicalize --cse --sccp --canonicalize \
// RUN:   | FileCheck %s --check-prefix=EAC
// RUN: %aslref --version-eac1 --no-exec --serialize-bin %t.eac1.msgpack %s
// RUN: isakit-import %t.eac1.msgpack | isakit-opt --inline --mem2reg \
// RUN:   --canonicalize --cse --sccp --canonicalize \
// RUN:   | FileCheck %s --check-prefix=EAC
// REQUIRES: aslref

// The development revision evaluates every index in a destructuring before
// assigning, while EAC1 and EAC2 assign each element before evaluating the
// next.

// DEV-LABEL: func.func @main
// DEV-DAG: %[[ZERO:.*]] = ap.int.constant 0
// DEV-DAG: ap.bits.constant 1 : i8
// DEV: isa.array.set %{{.*}}[%[[ZERO]]]
// EAC-LABEL: func.func @main
// EAC-DAG: %[[TWO:.*]] = ap.int.constant 2
// EAC-DAG: ap.bits.constant 32 : i8
// EAC: isa.array.set %{{.*}}[%[[TWO]]]
func main() => integer
begin
  var a : array[[4]] of integer;
  var i : integer{0..3} = 0;
  (i, a[[i]]) = (2, 7);
  println(a[[0]]);
  var x : bits(8) = Zeros{8};
  var j : integer{0..7} = 0;
  (j, x[j]) = (5, '1');
  println(x);
  return 0;
end;
