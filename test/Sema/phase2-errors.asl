// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
//
// Tests for errors that Phase 2 validation must catch.

// CHECK: expected boolean operand
func test_bool_and_with_int()
begin
    var x : integer = 1;
    var y : integer = 2;
    let r = x && y;
    return;
end;

// CHECK: expected boolean operand
func test_bool_or_with_bits()
begin
    var x : bits(4) = '1010';
    var y : bits(4) = '0101';
    let r = x || y;
    return;
end;

// CHECK: expected bitvector operands for AND/OR/XOR
func test_bitwise_on_int()
begin
    var x : integer = 1;
    var y : integer = 2;
    let r = x AND y;
    return;
end;

// CHECK: if condition must be boolean
func test_if_int_cond()
begin
    var x : integer = 1;
    if x then
        assert TRUE;
    end;
    return;
end;

// CHECK: while condition must be boolean
func test_while_int_cond()
begin
    var x : integer = 1;
    while x do
        x = 0;
    end;
    return;
end;

// CHECK: for-loop start must be integer
func test_for_bool_start()
begin
    for i = TRUE to 10 do
        assert TRUE;
    end;
    return;
end;

// CHECK: expected bitvector operand for NOT
func test_not_on_int()
begin
    var x : integer = 42;
    let r = NOT x;
    return;
end;

// CHECK: expected integer or real operands for comparison
func test_compare_bool()
begin
    var a : boolean = TRUE;
    var b : boolean = FALSE;
    let r = a < b;
    return;
end;
