// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
constant msg = "Some unterminated string;
func main () => integer begin println(msg); return 0; end;
