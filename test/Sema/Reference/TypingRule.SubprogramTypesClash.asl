// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
accessor X() <=> value_in: bits (4)
begin
  readonly getter
        return '1000';
    end;
    setter
        unreachable;
    end;
end;
