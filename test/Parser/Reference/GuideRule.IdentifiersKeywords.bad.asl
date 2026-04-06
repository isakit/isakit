// XFAIL: *
// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main() => integer
begin
    var case = 5;
    return 0;
end;
