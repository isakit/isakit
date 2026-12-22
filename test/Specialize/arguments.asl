// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit --spec %t.msgpack --config %S/Inputs/arguments.yaml --check 200 \
// RUN:   --emit mlir | FileCheck %s
// RUN: isakit-import --root add %t.msgpack | FileCheck %s --check-prefix=IMPORT
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-parameter.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=PARAMETER
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-width.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=WIDTH
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-unbounded.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=UNBOUNDED
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-range.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=RANGE
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-outside.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=OUTSIDE
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-gap.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=GAP
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-across.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=ACROSS
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-call.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=CALL
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-second.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=SECOND
// REQUIRES: aslref

type Kind of enumeration { Kind_Read, Kind_Write, Kind_Fetch };
type Request of record { kind : Kind, reg : integer, wide : boolean };
type Reply of record { address : bits(64), index : integer{0..64} };

var Last : bits(8);

// A root that takes arguments names its parameters like its arguments. The
// configuration gives each parameter a value, which gives the bitvectors of
// the arguments and of the result their widths.
// IMPORT-LABEL: func.func @add(
// IMPORT-SAME: isa.arguments = @add.arguments
// IMPORT: func.func private @add.arguments(%arg0: !ap.int) -> (!ap.int, !ap.bits, !ap.bits, i1)
// IMPORT-NOT: .arguments(
// CHECK-LABEL: func.func @add32(
// CHECK-SAME: %arg0: i32 {isa.input = "argument:x"}, %arg1: i32 {isa.input = "argument:y"}, %arg2: i1 {isa.input = "argument:carry"})
// CHECK-SAME: i32 {isa.output = "result:0"}, i1 {isa.output = "result:1"}
// CHECK-LABEL: func.func @add8(
// CHECK-SAME: %arg0: i8 {isa.input = "argument:x"}
func add{N : integer{8, 32}}(x : bits(N), y : bits(N), carry : boolean)
    => (bits(N), boolean)
begin
  let sum = x + y + (if carry then 1 else 0);
  return (sum, sum == Zeros{N});
end;

// An integer whose type has bounds is an input with their range.
// CHECK-LABEL: func.func @bounded(
// CHECK-SAME: isa.input = "argument:n", isa.range = [#ap.int<0> : !ap.int, #ap.int<7> : !ap.int]
func bounded(n : integer{0..7}) => bits(8)
begin
  return Zeros{8} + 2 ^ n;
end;

// The configuration gives a range to an integer without bounds, also in a
// field, and a smaller one to an integer with bounds.
// CHECK-LABEL: func.func @serve(
// CHECK-SAME: isa.input = "argument:request.reg", isa.range = [#ap.int<0> : !ap.int, #ap.int<31> : !ap.int]
// CHECK-SAME: isa.output = "result:address"
// CHECK-SAME: isa.output = "result:index"
// CHECK-LABEL: func.func @narrowed(
// CHECK-SAME: isa.range = [#ap.int<2> : !ap.int, #ap.int<5> : !ap.int]
func serve(base : bits(64), request : Request) => Reply
begin
  if request.kind == Kind_Write then Last = base[7:0]; end;
  let scale : integer = if request.wide then 2 else 1;
  return Reply { address = base + request.reg * scale,
                 index = (request.reg * scale) as integer{0..64} };
end;

// Bounds may be negative or wider than 64 bits.
// CHECK-LABEL: func.func @below(
// CHECK-SAME: %arg0: i4 {isa.input = "argument:n", isa.range = [#ap.int<-5> : !ap.int, #ap.int<-2> : !ap.int]
// CHECK-LABEL: func.func @wide(
// CHECK-SAME: %arg0: i65 {isa.input = "argument:n", isa.range = [#ap.int<-1> : !ap.int, #ap.int<9223372036854775808> : !ap.int]
// CHECK-LABEL: func.func @fixed(
// CHECK-NOT: isa.input
// CHECK: hw.constant 9223372036854775808 : i80
func low80(n : integer) => bits(80)
begin
  return n[79:0];
end;

// The range of an argument is not narrowed by an assertion on one path.
// CHECK-LABEL: func.func @paths(
// CHECK-SAME: isa.range = [#ap.int<-9> : !ap.int, #ap.int<100> : !ap.int]
// CHECK-SAME: "Error_TAF", "Retired"
func paths(n : integer, checked : boolean) => bits(16)
begin
  if checked then
    let a = n as integer{0..3};
    return a[15:0];
  else
    return n[15:0];
  end;
end;

// A field that is only copied has the range of its type.
// CHECK-LABEL: func.func @copy(
// CHECK-SAME: isa.input = "argument:reply.index", isa.range = [#ap.int<0> : !ap.int, #ap.int<64> : !ap.int]
func copy(reply : Reply) => Reply
begin
  return reply;
end;

// A type with gaps between its values gives no range. The configuration gives
// a value, or a range without a gap.
// CHECK-LABEL: func.func @power(
// CHECK-NOT: isa.input
// CHECK-LABEL: func.func @powers(
// CHECK-SAME: isa.range = [#ap.int<1> : !ap.int, #ap.int<2> : !ap.int]
func size(n : integer{1, 2, 4, 8}) => bits(8)
begin
  return n[7:0];
end;

// An overload has the name that the type checker gives it.
// CHECK-LABEL: func.func @first(
// CHECK-SAME: isa.input = "argument:n"
// CHECK-LABEL: func.func @second(
// CHECK-SAME: isa.input = "argument:x"
func over(x : bits(8)) => bits(8)
begin
  return x;
end;

func over(n : integer{0..3}) => bits(8)
begin
  return n[7:0];
end;

// The bounds of an integer in a nested structure may depend on a parameter.
// CHECK-LABEL: func.func @select(
// CHECK-SAME: isa.input = "argument:index", isa.range = [#ap.int<0> : !ap.int, #ap.int<15> : !ap.int]
// CHECK-SAME: isa.input = "argument:at.1.high", isa.range = [#ap.int<4> : !ap.int, #ap.int<7> : !ap.int]
// CHECK-SAME: isa.input = "argument:at.1.low", isa.range = [#ap.int<0> : !ap.int, #ap.int<3> : !ap.int]
type Halves of record { low : integer{0..3}, high : integer{4..7} };
func select{N : integer{8, 16}}(x : bits(N), at : (bit, Halves),
                                index : integer{0..N-1}) => bits(3)
begin
  return x[at.item1.high] :: x[at.item1.low] :: x[index];
end;

// The checker draws both bounds of a range wider than 64 bits.
// CHECK-LABEL: func.func @above(
// CHECK-SAME: isa.range = [#ap.int<-1> : !ap.int, #ap.int<9223372036854775808> : !ap.int]
func above(n : integer) => boolean
begin
  return n >= 2^63;
end;

// A type that calls a function has no shape, since the type checker does not
// evaluate the call.
// CALL: specialization error: root called takes arguments whose shapes the frontend does not give
type Called of record { k : integer{0..3, 8..UInt('1111')} };
func called(r : Called) => boolean
begin
  return r.k > 5;
end;

// An error of a root does not depend on the arguments of the root before it.
// SECOND: specialization error: unknown root function missing
// SECOND-NOT: argument
func unused(n : integer{1, 2, 4}) => integer
begin
  let a = n as integer{0..30};
  return 0;
end;

// PARAMETER: specialization error: root add needs an integer value of its parameter N in the configuration
// WIDTH: specialization error: root add has a parameter whose value its type does not allow
// UNBOUNDED: specialization error: integer without a bounded range
// UNBOUNDED: the argument request.reg has no range, which the configuration can give
// RANGE: specialization error: the argument request.reg has the invalid value 31 .. 0
// OUTSIDE: specialization error: the argument n cannot be 5 .. 20, since its type allows 0 .. 7
// GAP: the argument n has no range, which the configuration can give
// ACROSS: specialization error: the argument n cannot be 2 .. 4, since its type allows 1 .. 2, 4, 8

func main() => integer
begin
  let (a, b) = add{8}('00000001', '00000010', TRUE);
  let c = add{32}(Zeros{32}, Zeros{32}, FALSE);
  let d = bounded(3);
  let r = serve(Zeros{64}, Request { kind = Kind_Write, reg = 1, wide = b });
  return 0;
end;
