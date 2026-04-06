// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test expression type annotation for all operator kinds.

func test_arithmetic(a : integer, b : integer) => integer
begin
    let sum = a + b;
    let diff = a - b;
    let prod = a * b;
    let neg = -a;
    return sum + diff + prod + neg;
end;

func test_comparison(a : integer, b : integer) => boolean
begin
    let eq = a == b;
    let ne = a != b;
    let lt = a < b;
    let le = a <= b;
    let gt = a > b;
    let ge = a >= b;
    return eq || ne || lt || le || gt || ge;
end;

func test_boolean(a : boolean, b : boolean) => boolean
begin
    let and_r = a && b;
    let or_r = a || b;
    let not_r = !a;
    let impl = a ==> b;
    return and_r || or_r || not_r || impl;
end;

func test_bitvector(a : bits(32), b : bits(32)) => bits(32)
begin
    let and_r = a AND b;
    let or_r = a OR b;
    let xor_r = a XOR b;
    let not_r = NOT a;
    return and_r OR or_r OR xor_r OR not_r;
end;

func test_concat(a : bits(16), b : bits(16)) => bits(32)
begin
    return a :: b;
end;

func test_shifts(a : integer, n : integer) => integer
begin
    let sl = a << n;
    let sr = a >> n;
    return sl + sr;
end;

func test_conditional(flag : boolean, a : integer, b : integer) => integer
begin
    let result = if flag then a else b;
    return result;
end;

func test_slicing(x : bits(32))
begin
    let byte0 = x[7:0];
    let bit5 = x[5];
    let upper = x[31:16];
    return;
end;

func test_tuple() => (integer, boolean)
begin
    return (42, TRUE);
end;

func test_tuple_deconstruct()
begin
    var (a, b) = test_tuple();
    return;
end;

func test_local_decl_kinds()
begin
    var v : integer = 1;
    let l = 2;
    let l2 : integer = 3;
    var v2 : integer;
    v2 = 4;
    return;
end;
