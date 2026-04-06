// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type MyRecord of record{-}; // { Other(MyRecord) }

var g : MyRecord; // { Other(g) }

func main() => integer // { Subprogram(main) }
begin
    return 0;
end;
