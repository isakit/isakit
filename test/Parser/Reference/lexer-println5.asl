// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
constant msg = "Something with \p bad characters.";
func main () => integer begin println(msg); return 0; end;
