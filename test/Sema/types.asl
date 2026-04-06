// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test type declarations, including named types, records, enumerations,
// tuples, and arrays.

// Named integer types
type MyInt of integer;

// Enumeration types
type Color of enumeration {Color_RED, Color_GREEN, Color_BLUE};
type Direction of enumeration {Direction_UP, Direction_DOWN, Direction_LEFT, Direction_RIGHT};

// Record types
type Point of record {
    x : integer,
    y : integer
};

type Rect of record {
    origin : Point,
    width : integer,
    height : integer
};

// Bitvector types with constant widths
type Word of bits(32);
type HalfWord of bits(16);
type Byte of bits(8);

// Constrained integer types
func test_constrained_integers()
begin
    var x : integer;
    var y : bits(32);
    var z : boolean;
    var p : Point;
    var c : Color;
    c = Color_RED;
    return;
end;

// Function with various parameter types
func test_param_types(n : integer, bv : bits(32), flag : boolean) => integer
begin
    return n;
end;

// Procedure (no return type)
func test_procedure(x : integer)
begin
    assert x == x;
    return;
end;
