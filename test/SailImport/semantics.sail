// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack %s
// RUN: isakit --spec %t.msgpack --config %S/Inputs/semantics.yaml --check 50 --emit mlir 2> %t.err | FileCheck %s
// RUN: FileCheck %s --check-prefix=WARN < %t.err
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/semantics-bad-pin.yaml --emit mlir 2>&1 | FileCheck %s --check-prefix=PIN
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/semantics-bad-config.yaml --emit mlir 2>&1 | FileCheck %s --check-prefix=CONFIG
// REQUIRES: sail

// Every assertion of check holds, so its only outcome is Retired. The width
// of the register Q comes from the pinned abstract type, the width of V from
// a boolean type parameter, and the unpinned boolean and enumeration keys are
// inputs.
// CHECK-LABEL: func.func @check(
// CHECK-SAME: %arg0: i8 {isa.input = "global:Q.a.x"}, %arg1: i16 {isa.input = "global:Q.b"}, %arg2: i8 {isa.input = "global:R.b.v"}, %arg3: i4 {isa.input = "global:R.b.pad"}, %arg4: i8 {isa.input = "global:V"}, %arg5: !isa.enum<"colour", ["Red", "Green"]> {isa.input = "global:config.feature.mode"}, %arg6: i1 {isa.input = "global:config.feature.enabled"}
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
// CHECK-LABEL: func.func @stops(
// CHECK-SAME: !isa.enum<"Outcome", ["Cut_stop", "Retired"]>
// CHECK-LABEL: func.func @set_shape(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
// CHECK-LABEL: func.func @raises(
// CHECK-SAME: !isa.enum<"Outcome", ["Exception_exception", "Retired"]>
// CHECK-LABEL: func.func @reports(
// CHECK: isa.cut @report(
// CHECK-LABEL: func.func @copies(
// CHECK-SAME: %arg0: i8 {isa.input = "global:S"}, %arg1: i1 {isa.input = "global:config.feature.enabled"}, %arg2: !isa.enum<"colour", ["Red", "Green"]> {isa.input = "global:config.feature.mode"}
// CHECK-SAME: i1 {isa.output = "global:E"}, i1 {isa.output = "global:F"}, !isa.enum<"colour", ["Red", "Green"]> {isa.output = "global:G"}

// Functions that use a list or the value of an opaque type cannot be
// imported, which the driver reports.
// WARN: warning: 2 definitions could not be imported in full

// A pinned bitvector must have the width of the register.
// PIN: specialization error: invalid value for S

// A configuration value read as a bitvector of eight bits cannot be a pinned
// bitvector of another width.
// CONFIG: specialization error: the root has no path that ends

default Order dec

$include <prelude.sail>
$include <generic_equality.sail>
$include <smt.sail>

type width : Int = config arch.width
constraint width in {8, 16}

struct S('n) = { x : bits('n) }
struct T('n) = { a : S(8), b : bits('n) }
register Q : T(width) = struct { a = struct { x = 0x00 }, b = sail_zeros(sizeof(width)) }
register S : bits(8)
register M : bits(8)

// A type argument is evaluated where the type is used, before the
// parameters of the definition are bound.
struct Box('a : Type, 'n : Int) = { v : 'a, pad : bits('n) }
struct Outer('n : Int) = { b : Box(bits('n), 4) }
register R : Outer(8) = struct { b = struct { v = 0x00, pad = 0x0 } }

type W('b : Bool) = bits(if 'b then 8 else 4)
register V : W(true)
register K : bits(8)

// An abstract type without a configuration key has no value.
type opaque : Int

enum colour = { Red, Green }
struct tagged = { tag : colour, v : int }

union exception = {
  Error_not_implemented : string,
  Error_code : bits(8),
  Error_none : unit,
}

union shape = {
  Circle : int,
  Square : (int, int),
}

register U : shape = Circle(0)

union signal = {
  Level : bits(8),
  Off : unit,
}

val report : signal -> unit

val callback : bits(8) -> unit

val stop : forall ('a : Type). unit -> 'a

val first : forall ('a : Type). ('a, 'a) -> 'a
function first(x, _) = x

val wrap : forall ('a : Type). 'a -> option('a)
function wrap(x) = Some(x)

// The instantiation of wrap that twice records renames its type variable.
val twice : forall ('a : Type). 'a -> option('a)
function twice(x) = wrap(x)

val pick : forall ('b : Bool). bool('b) -> int
function pick(b) = sizeof(if 'b then 8 else 4)

val uses_opaque : unit -> int
function uses_opaque() = sizeof(opaque)

val guarded : int -> int
function guarded(x) =
  match x {
    _ if throw(Error_not_implemented("guard")) => 1,
    _ => 2,
  }

val raise : unit -> int
function raise() = throw(Error_not_implemented("raise"))

val find : unit -> int
function find() = {
  foreach (i from 0 to 10 by 1 in inc) {
    if i == 3 then return i
  };
  0
}

val other : unit -> bool
function other() = config feature.other

val uses_list : unit -> int
function uses_list() = {
  let xs : list(int) = [|1, 2|];
  1
}

val check : unit -> unit
function check() = {
  let v : vector(3, bits(8)) = [0x0A, 0x14, 0x1E];
  assert(v[0] == 0x1E & v[2] == 0x0A);
  assert(Circle(1) == Circle(1));
  assert(Circle(1) != Square(1, 1));
  assert(Square(1, 2) != Square(1, 3));
  let t1 : tagged = struct { tag = Red, v = 1 };
  let t2 : tagged = struct { tag = Red, v = 1 };
  assert(t1 == t2);
  let caught : int = try { throw(Error_not_implemented("no")) } catch {
    Error_not_implemented(_) => 7,
  };
  assert(caught == 7);
  var total : int = 0;
  foreach (i from 1 to 9 by 2 in inc) { total = total + i };
  foreach (i from 3 to 0 by 1 in dec) { total = total + i };
  assert(total == 31);
  var j : int = 0;
  while j < 4 do { j = j + 1 };
  repeat { j = j - 1 } until j <= 2;
  assert(j == 2);

  assert(first(Red, Green) == Red);
  assert(first(0x1, 0x2) == 0x1);
  assert(sizeof(width) == 16);
  assert(length(Q.a.x) == 8 & length(Q.b) == 16);
  assert(length(R.b.v) == 8 & length(R.b.pad) == 4);
  assert(twice(Green) == Some(Green));
  assert(length(V) == 8 & pick(false) == 4);
  let g : int = try guarded(5) catch { Error_not_implemented(_) => 9 };
  assert(g == 9);
  let r : int = try raise() catch { Error_not_implemented(_) => 5 };
  assert(r == 5);
  assert(find() == 3);
  assert(tdiv_int(-7, 2) == -3);
  assert(ediv_int(-7, 2) == -4 & emod_int(-7, 2) == 1);
  assert(count_leading_zeros(0x0F) == 4 & count_trailing_zeros(0x00) == 8);
  assert(get_slice_int(4, 108, 2) == 0xB);
  let picked : colour = undefined;
  let mode : colour = config feature.mode;
  if mode == Red then M = 0x04 else M = 0x05;
  callback(0x01);
  if false then {
    let _ = uses_list();
    let _ = uses_opaque();
    ()
  };
  let tag : bits(8) = config feature.tag;
  K = tag;
  let enabled : bool = config feature.enabled;
  if enabled then S = 0x01 else S = 0x02
}

val stops : unit -> unit
function stops() = if S == 0x00 then stop() else S = 0x03

// A root that writes a union, whose inactive payloads are unspecified.
val set_shape : unit -> unit
function set_shape() = U = Square(1, 2)

// A root whose exceptions have payloads with inactive constructors.
val raises : unit -> unit
function raises() =
  if S[0] == bitzero then throw(Error_code(S))
  else if S[1] == bitzero then throw(Error_none())
  else S = 0x01

// A root that passes a union to a cut.
val reports : unit -> unit
function reports() = report(Level(S))

register E : bool
register F : bool
register G : colour

// A root that writes unpinned configuration keys to registers, one of them
// merged with a constant.
val copies : unit -> unit
function copies() = {
  E = config feature.enabled;
  F = if S == 0x00 then config feature.enabled else true;
  G = config feature.mode
}
