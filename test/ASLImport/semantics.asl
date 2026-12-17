// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// An alias of an exception type is an exception type of its own.
// CHECK: isa.exception_type @E1 : !hw.struct<v: !ap.int>
// CHECK: isa.exception_type @A : !hw.struct<v: !ap.int>
type E1 of exception { v: integer };
type A of E1;
var F: collection { N: bits(1), Z: bits(1) };
var Count: integer = 0;

func Next() => integer
begin
  Count = Count + 1;
  return Count;
end;

type P of record { b: integer, a: integer };

// Field initializers run in source order, even though the structure sorts
// its fields.
// CHECK-LABEL: func.func @Order
// CHECK: %[[B:.*]] = call @Next()
// CHECK: %[[A:.*]] = call @Next()
// CHECK: hw.struct_create (%[[A]], %[[B]])
func Order() => P
begin
  return P { b = Next(), a = Next() };
end;

// The bound of the index type reads a mutable variable, so the index gets no
// fact.
// CHECK-LABEL: func.func @LoopIndex
// CHECK: cf.br ^[[HEAD:.*]]
// CHECK: ^[[HEAD]]:
// CHECK-NOT: ap.int.assume
// CHECK: return
func LoopIndex(n: integer{0..10}) => integer
begin
  var m: integer{0..10} = n;
  var total: integer = 0;
  for i = 1 to m do
    m = 0;
    let x = i;
    total = total + x;
  end;
  return total;
end;

func Pair(n: integer) => (integer, bits(8))
begin
  return (n, Zeros{8});
end;

// A type assertion to a tuple checks each element.
// CHECK-LABEL: func.func @TupleAtc
// CHECK: isa.assert %{{.*}}, "type assertion failed"
// CHECK: ap.int.assume
func TupleAtc(n: integer) => integer
begin
  let t = Pair(n) as (integer{0..3}, bits(8));
  return t.item0;
end;

// CHECK-LABEL: func.func @Length
// CHECK: isa.assert %{{.*}}, "negative array length"
// CHECK: isa.array.fill
func Length{N}(x: bits(N)) => integer
begin
  var a: array [[N - 2]] of integer;
  return 0;
end;

// CHECK-LABEL: func.func @Overlap
// CHECK: isa.assert %{{.*}}, "overlapping slices"
// CHECK: ap.bits.insert
// CHECK: ap.bits.insert
func Overlap(x: bits(8), i: integer{0..7}, j: integer{0..7}) => bits(8)
begin
  var y: bits(8) = x;
  y[i, j] = '10';
  return y;
end;

// CHECK-LABEL: func.func @Alias
// CHECK: isa.exception.create @A
// CHECK: isa.exception.is %{{.*}}, @A
// CHECK-NOT: isa.throw
// CHECK: return
func Alias() => integer
begin
  try
    throw A { v = 1 };
  catch
    when e: A => return e.v;
    otherwise => return 0;
  end;
end;

// CHECK-LABEL: func.func @Collections
// CHECK: hw.struct_inject %{{.*}}["N"]
// CHECK: hw.struct_inject %{{.*}}["N"]
// CHECK: hw.struct_inject %{{.*}}["Z"]
// CHECK: var.store
func Collections()
begin
  F.N = '1';
  F.[N, Z] = '01';
end;

accessor Reg(i: integer) <=> v: bits(4)
begin
  getter
    return Zeros{4};
  end;
  setter
    pass;
  end;
end;

// Accessors are ordinary functions, with the value first for a setter.
// CHECK-LABEL: func.func @Accessors
// CHECK: call @"Reg-1"(%{{.*}}, %{{.*}}) : (!ap.bits, !ap.int) -> ()
// CHECK: call @Reg(
func Accessors() => bits(4)
begin
  Reg(1) = '1111';
  return Reg(2);
end;

// CHECK-LABEL: func.func @Misc
// CHECK: arith.cmpi eq, %arg0, %arg1
// CHECK: isa.assert %{{.*}}, "FloorLog2 of a non-positive value"
// CHECK: ap.int.floor_log2 %arg2
func Misc(a: boolean, b: boolean, n: integer) => boolean
begin
  return (a <=> b) && FloorLog2(n) > 2;
end;

// Typed parameters, tuple declarations, and primitive results get facts.
// CHECK-LABEL: func.func @TypedParam
// CHECK: %[[N:.*]] = ap.int.assume %arg0 in [%{{.*}} to %{{.*}}, %{{.*}} to %{{.*}}]
// CHECK: ap.bits.assume_width %arg1, %[[N]]
// CHECK: ap.bits.to_uint
// CHECK-NEXT: ap.int.constant
// CHECK: ap.int.assume
// CHECK: ap.int.assume %_0
// CHECK: ap.bits.assume_width %_1, %[[N]]
func TypedParam{N: integer{32, 64}}(x: bits(N)) => integer
begin
  let (s, t) : (integer{0..3}, bits(N)) = (UInt(x[1:0]), x);
  return s;
end;

// A conditional in a fact selects between its branches, and the precondition
// of an operation in a branch applies only when the branch is taken.
// CHECK-LABEL: func.func @CondFact
// CHECK-NOT: isa.assert
// CHECK: arith.select %{{.*}}, %{{.*}}, %true : i1
// CHECK: ap.int.assume
// CHECK-NOT: isa.assert
// CHECK: return
func CondFact(n: integer{0..10}, m: integer{0..10}) => integer
begin
  let x : integer{0..(if n > 0 then n DIVRM m else 0)} = 0;
  return x;
end;

// A type used in both branches is evaluated in each of them.
// CHECK-LABEL: func.func @SharedSlice
// CHECK: ^bb1:
// CHECK: ap.bits.extract
// CHECK: ^bb2:
// CHECK: ap.bits.extract
func SharedSlice(m: bits(4), x: bits(2), c: boolean) => integer
begin
  if c then
    let a = x as bits(UInt(m[1:0]));
  else
    let b = x as bits(UInt(m[1:0]));
  end;
  return 0;
end;

// ARBITRARY of a tuple requires each element type to have a value, and its
// shape lists the ranges of each element.
// CHECK-LABEL: func.func @ArbitraryTuple
// CHECK: %[[ZERO:.*]] = ap.int.constant 0
// CHECK: %[[OK:.*]] = ap.int.cmp le
// CHECK: isa.assert %[[OK]], "ARBITRARY of an empty type" AET
// CHECK: isa.arbitrary(%{{.*}}, %[[ZERO]]) ranges [1, 0]
func ArbitraryTuple(n: integer{-1..3}) => integer
begin
  let x = ARBITRARY : (integer{n..0}, integer);
  return 0;
end;

// The element type of an array is evaluated only when the array is not
// empty, and the shape follows the check.
// CHECK-LABEL: func.func @ArbitraryArray
// CHECK: %[[NONNEGATIVE:.*]] = ap.int.cmp ge, %[[LENGTH:[^,]*]],
// CHECK: %[[NONEMPTY:.*]] = ap.int.cmp gt
// CHECK: cf.cond_br %[[NONEMPTY]], ^[[ELEMENTS:.*]], ^[[JOIN:[^(]*]](%[[NONNEGATIVE]],
// CHECK: ^[[ELEMENTS]]:
// CHECK: %[[ELEMENT:.*]] = ap.int.cmp le
// CHECK: cf.br ^[[JOIN]](%[[ELEMENT]],
// CHECK: ^[[JOIN]](%[[OK:[^:]*]]: i1, %[[LOW:[^:]*]]: !ap.int, %[[HIGH:[^:]*]]: !ap.int):
// CHECK-NEXT: isa.assert %[[OK]], "ARBITRARY of an empty type" AET
// CHECK-NEXT: isa.arbitrary(%[[LENGTH]], %[[LOW]], %[[HIGH]]) ranges [1]
func ArbitraryArray(n: integer{0..3}, k: integer{0..3}) => integer
begin
  let y = ARBITRARY : array[[k]] of integer{n..0};
  return 0;
end;

// A constraint is evaluated with dynamic errors only when the earlier ones are
// empty, while the shape covers every constraint without them.
// CHECK-LABEL: func.func @ArbitraryLazy
// CHECK: %[[FIRST:.*]] = ap.int.cmp le
// CHECK: cf.cond_br %[[FIRST]], ^[[JOIN:[^(]*]]({{.*}}), ^[[NEXT:.*]]
// CHECK: ^[[NEXT]]:
// CHECK: isa.assert %{{.*}}, "division by a non-positive value" BO
// CHECK: ^[[JOIN]]({{.*}}, %[[OK:[^:]*]]: i1):
// CHECK-NOT: isa.assert %{{.*}} BO
// CHECK: %[[LOW:.*]] = arith.select
// CHECK: %[[HIGH:.*]] = arith.select
// CHECK: isa.assert %[[OK]], "ARBITRARY of an empty type" AET
// CHECK-NEXT: isa.arbitrary(%{{.*}}, %{{.*}}, %[[LOW]], %[[HIGH]]) ranges [2]
// CHECK-NEXT: return
func ArbitraryLazy(n: integer{0..3}) => integer
begin
  return ARBITRARY : integer{n..2, 12 DIVRM n};
end;

// A type assertion inside a fact guards the fact without a fact of its own.
// CHECK-LABEL: func.func @AtcInFact
// CHECK: isa.assert %{{.*}}, "ARBITRARY of an empty type"
// CHECK-NOT: ap.int.assume %arg0
// CHECK: return
func AtcInFact(n: integer) => integer
begin
  return ARBITRARY : integer{0..(if n > 10 then 10 else (n as integer{1..10}))};
end;

pure func Checked(n: integer) => integer{4}
begin
  assert n <= 10;
  return 4;
end;

// A call in the type of ARBITRARY runs only where the interpreter evaluates
// it.
// CHECK-LABEL: func.func @ArbitraryCall
// CHECK: cf.cond_br %{{.*}}, ^[[THEN:.*]], ^[[ELSE:.*]]
// CHECK: ^[[ELSE]]:
// CHECK-NEXT: call @Checked
// CHECK-NOT: call @Checked
// CHECK: return
func ArbitraryCall(n: integer{0..20}) => integer
begin
  return ARBITRARY : integer{0..(if n > 10 then 8 else Checked(n))};
end;
