// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

type MyException of exception { code: integer };

// Throw
// CHECK-LABEL: func.func private @ThrowTest
// CHECK: hw.struct_create
// CHECK: ecf.throw @MyException
func ThrowTest()
begin
  throw MyException { code = 42 };
end;
