// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

type MyError of exception { code : integer, msg : bits(32) };

// CHECK-LABEL: func.func private @ThrowSimple
// CHECK:   %[[CODE:.*]] = asl.const.int 42
// CHECK:   %[[MSG:.*]] = arith.constant
// CHECK:   %[[EXC:.*]] = asl.exception "MyError" {code = %[[CODE]], msg = %[[MSG]]}
// CHECK:   asl.throw %[[EXC]]
func ThrowSimple()
begin
    throw MyError { code = 42, msg = '00000000000000000000000000000001' };
end;

// Verify that code after throw is not emitted (unreachable).
// CHECK-LABEL: func.func private @ThrowUnreachable
// CHECK:   asl.throw
// CHECK-NOT: asl.assert
func ThrowUnreachable(x : integer)
begin
    throw MyError { code = 1, msg = '00000000000000000000000000000000' };
    assert x > 0;
end;
