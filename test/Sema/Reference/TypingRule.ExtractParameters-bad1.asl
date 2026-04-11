// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error

func unsupported_arguments{N: integer {8,16,32}}(
    arg0: bits(N as integer{8,16,32}),
    arg1: bits((N + 1) as integer{9,17})
)
begin
    return;
end;
