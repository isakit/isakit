// XFAIL: *
// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main() => integer
begin
    var __internal_var = TRUE;
    return 0;
end;
