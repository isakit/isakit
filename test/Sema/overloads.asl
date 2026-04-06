// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK
//
// Tests for function overload resolution — the correct overload is selected
// based on argument types.

func Max(a : integer, b : integer) => integer
begin
    return if a > b then a else b;
end;

func Max(a : real, b : real) => real
begin
    return if a > b then a else b;
end;

func Min(a : integer, b : integer) => integer
begin
    return if a < b then a else b;
end;

func Min(a : real, b : real) => real
begin
    return if a < b then a else b;
end;

func test_int_overload()
begin
    // Should pick Max(integer, integer) => integer.
    let x : integer = Max(3, 5);
    let y : integer = Min(3, 5);
    return;
end;

func test_real_overload()
begin
    // Should pick Max(real, real) => real.
    let x : real = Max(3.0, 5.0);
    let y : real = Min(3.0, 5.0);
    return;
end;
