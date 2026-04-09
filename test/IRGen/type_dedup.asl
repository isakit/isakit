// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Test that inline (bare) types in the serialized AST are deduplicated
// against named types. aslref inlines type definitions in places like
// ARBITRARY expressions, so the IRGen must recognize them as the same type.

type Color of enumeration { Red, Green, Blue };
type Box of record { c : Color, size : integer };

// The ARBITRARY expression's type is serialized by aslref as a bare
// T_Record/T_Enum rather than T_Named. Verify that the named types are used.
// CHECK-LABEL: func.func private @ArbitraryBox
// CHECK-SAME: -> !asl.record<"Box"
// CHECK:   asl.arbitrary : !asl.record<"Box"
// CHECK-NOT: __record_
// CHECK-NOT: __enum_
// CHECK:   return
func ArbitraryBox() => Box
begin
    return ARBITRARY : Box;
end;

// CHECK-LABEL: func.func private @ArbitraryColor
// CHECK:   asl.arbitrary : !asl.enum<"Color">
// CHECK-NOT: __enum_
// CHECK:   return
func ArbitraryColor() => Color
begin
    return ARBITRARY : Color;
end;

// Verify that enum constants from a deduplicated type compare correctly.
// CHECK-LABEL: func.func private @CompareArbitrary
// CHECK:   asl.arbitrary : !asl.enum<"Color">
// CHECK:   asl.enum_constant "Red" : !asl.enum<"Color">
// CHECK:   asl.eq_enum
func CompareArbitrary() => boolean
begin
    let c = ARBITRARY : Color;
    return c == Red;
end;
