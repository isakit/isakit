// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test that let-bound integer values are resolved through the static evaluator.

func test_let_basic()
begin
    let N = 32;
    var x : bits(N);
    var y : bits(N);
    return;
end;

func test_let_arithmetic()
begin
    let N = 16;
    let M = N * 2;
    var x : bits(M);
    var y : bits(N + N);
    return;
end;

func test_let_chain()
begin
    let A = 8;
    let B = A;
    let C = B * 4;
    var x : bits(C);
    return;
end;

func test_let_nested_expr()
begin
    let N = 4;
    let M = (N + 1) * 2;
    var x : bits(M);
    return;
end;
