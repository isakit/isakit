// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func zero() => integer
begin
  return 0;
end;

func main() => integer
begin
    - = zero(); // Legal: returned value is consumed.
    // Illegal: 'zero' is a function, not a procedure,
    // and its returned value must be consumed.
    zero();
    return 0;
end;
