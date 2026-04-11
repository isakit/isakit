// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func constrained_func{N: integer {1,2,3}}() => bits(N)
begin
    return Zeros{N}();
end;

func illegal_fun_parameterized_actual{N: integer}() => bits(N)
begin
    // illegal: integer{N} does not type-satisfy integer{1,2,3}.
    return constrained_func{N}(); // requires an asserting type conversion
end;
