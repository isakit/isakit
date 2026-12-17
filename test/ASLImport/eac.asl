// RUN: %aslref --version-eac1 --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// EAC1 reads the base of an assignment target before evaluating its index,
// and evaluates the indices of a nested target again when writing back its
// base.

var A : array[[2]] of integer;
var Count : integer = 0;

func Touch() => integer
begin
  A[[1]] = 7;
  return 0;
end;

func F() => integer
begin
  Count = Count * 10 + 1;
  return 0;
end;

func G() => integer
begin
  Count = Count * 10 + 2;
  return 1;
end;

// CHECK-LABEL: func.func @BaseFirst
// CHECK: %[[OLD:.*]] = var.load %{{.*}} : !var.ref<!isa.array<!ap.int>>
// CHECK: %[[I:.*]] = call @Touch()
// CHECK: isa.array.set %[[OLD]][%[[I]]]
func BaseFirst()
begin
  A[[Touch()]] = 5;
end;

// CHECK-LABEL: func.func @Nested
// CHECK: call @F()
// CHECK: call @G()
// CHECK: call @F()
// CHECK-NOT: call
// CHECK: return
func Nested()
begin
  var a : array[[2]] of array[[2]] of integer;
  a[[F()]][[G()]] = 5;
end;
