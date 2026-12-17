// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// An exception that leaves a global initializer is an uncaught exception.
// CHECK-NOT: in main
// CHECK: ASL Dynamic error (DE_UE)
type Failure of exception { code: integer };

func Fail() => integer
begin
  throw Failure { code = 1 };
end;

let G : integer = Fail();

func main() => integer
begin
  println "in main";
  return G;
end;
