// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

type MyInt of integer;

func NamedType(x: MyInt) => MyInt
begin return x; end;

type Status of enumeration { Status_OK, Status_ERR, Status_PENDING };

func EnumCompare(s: Status) => boolean
begin return s == Status_OK; end;

type Pair of record { fst: integer, snd: integer };

func RecordType(a: integer, b: integer) => Pair
begin
  return Pair { fst = a, snd = b };
end;

type Inner of record { val: integer };
type Outer of record { a: Inner, b: integer };

func NestedField(o: Outer) => integer
begin
  return o.a.val;
end;

func TupleType(a: integer, b: boolean) => (integer, boolean)
begin
  return (a, b);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @TupleType
// CHECK-SAME: -> !hw.struct<"0": !ap.int, "1": i1>

// CHECK-LABEL: func.func private @NestedField
// CHECK: hw.struct_extract %{{.*}}["a"]
// CHECK: hw.struct_extract %{{.*}}["val"]

// CHECK-LABEL: func.func private @RecordType
// CHECK-SAME: -> !hw.struct<fst: !ap.int, snd: !ap.int>

// CHECK-LABEL: func.func private @EnumCompare
// CHECK: comb.icmp eq

// CHECK-LABEL: func.func private @NamedType
// CHECK-SAME: (%{{.*}}: !ap.int) -> !ap.int
