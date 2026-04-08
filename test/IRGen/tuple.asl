// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK-LABEL: func.func private @LetTuple
// CHECK:   call @ReturnTuple
// CHECK:   asl.tuple
// CHECK:   asl.tuple.get {{.*}}[0]
// CHECK:   asl.tuple.get {{.*}}[1]
func LetTuple(x : bits(32), y : bits(4)) => bits(32)
begin
  let (a, b) = ReturnTuple(x, y);
  return a;
end;

// ReturnTuple is lazily compiled when LetTuple calls it.
// CHECK-LABEL: func.func private @ReturnTuple
// CHECK:   asl.tuple(
// CHECK:   asl.tuple.get {{.*}}[0]
// CHECK:   asl.tuple.get {{.*}}[1]
// CHECK:   return %{{.*}}, %{{.*}} : !asl.bits<32>, !asl.bits<4>
func ReturnTuple(a : bits(32), b : bits(4)) => (bits(32), bits(4))
begin
  return (a, b);
end;

// CHECK-LABEL: func.func private @VarTuple
// CHECK:   call @ReturnTuple
// CHECK:   asl.tuple
// CHECK:   asl.tuple.get {{.*}}[0]
// CHECK:   asl.tuple.get {{.*}}[1]
func VarTuple(x : bits(32), y : bits(4)) => bits(4)
begin
  var (a, b) = ReturnTuple(x, y);
  return b;
end;

// CHECK-LABEL: func.func private @DiscardTuple
// CHECK:   call @ReturnTuple
// CHECK:   asl.tuple
// CHECK:   asl.tuple.get {{.*}}[0]
func DiscardTuple(x : bits(32), y : bits(4)) => bits(32)
begin
  let (result, -) = ReturnTuple(x, y);
  return result;
end;

// CHECK-LABEL: func.func private @DestructAssign
// CHECK:   call @ReturnTuple
// CHECK:   asl.tuple
// CHECK:   asl.tuple.get {{.*}}[0]
// CHECK:   asl.tuple.get {{.*}}[1]
func DestructAssign(x : bits(32), y : bits(4)) => bits(32)
begin
  var a : bits(32) = x;
  var b : bits(4) = y;
  (a, b) = ReturnTuple(x, y);
  return a;
end;
