// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type MyRecord of record { a: integer, b: boolean };
type RecordWithoutFields of record{-};

func main() => integer
begin
    - = MyRecord {a = 3, b = TRUE};
    - = RecordWithoutFields {-};
    return 0;
end;
