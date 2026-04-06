// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
noreturn func returning()
begin
    pass;
end;
