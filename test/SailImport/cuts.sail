// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack %s
// RUN: isakit --spec %t.msgpack --config %S/Inputs/cuts.yaml --check 200 --emit mlir 2> %t.err | FileCheck %s
// RUN: FileCheck %s --check-prefix=WARN < %t.err
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-unknown.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=UNKNOWN
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-encoding.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=ENCODING
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-none.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=NONE
// RUN: not isakit --spec %t.msgpack --config %S/Inputs/arguments-result.yaml \
// RUN:   --emit mlir 2>&1 | FileCheck %s --check-prefix=RESULT
// REQUIRES: sail

default Order dec

$include <prelude.sail>
$include <result.sail>

register S : bits(8)
register T : bits(8)

type width : Int = config arch.width
constraint width in {8, 16}
register W : bits(width)

union exception = {
  Error_internal : string,
}

// A cut may return a union whose payloads carry facts, and a tuple with a
// bounded integer that the checker draws within its range.
val fetch : bits(8) -> result(bits(8), unit)
val sample : unit -> (range(0, 5), bits(4))

// The width of a cut result may read the configuration, also inside a try.
val fetch_wide : unit -> bits(width)

// A cut that does not return may stand where a value is expected.
val halt : forall ('a : Type). unit -> 'a

// The cut results take facts from their types.
// The tag of a result that matches no earlier arm holds the label of the
// last arm, so no match failure remains.
// CHECK-LABEL: func.func @loads(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
// CHECK: isa.cut @fetch({{.*}}) : (i8) -> !hw.struct<tag: !isa.enum<"result", ["Ok", "Err"]>, Ok: i8, Err: !hw.struct<>>
// CHECK: isa.cut @sample(%{{.*}}) {isa.ranges = {{\[\[}}#ap.int<0> : !ap.int, #ap.int<5> : !ap.int], unit]} : (!hw.struct<>) -> !hw.struct<"0": i4, "1": i4>
val loads : unit -> unit
function loads() = {
  match fetch(S) {
    Ok(v) => T = v,
    Err(_) => T = 0x00,
  };
  let (n, b) = sample();
  if n == 5 then S = sail_zero_extend(b, 8) else S = 0x01
}

val pick : bool -> bits(8)
function pick(c) = if c then halt() else 0x01

// CHECK-LABEL: func.func @stops(
// CHECK-SAME: !isa.enum<"Outcome", ["Cut_halt", "Retired"]>
val stops : unit -> unit
function stops() = T = pick(S == 0x00)

// A register whose type cannot be lowered makes only its uses trap.
register L : list(int) = [||]

val count : bits(8) -> int
function count(k) =
  match k {
    0x00 => match L { [||] => 0, _ => 1 },
    _ => 2,
  }

// CHECK-LABEL: func.func @counts(
// CHECK-SAME: !isa.enum<"Outcome", ["Error_UNR", "Retired"]>
val counts : unit -> unit
function counts() = if count(S) == 2 then T = 0x02 else T = 0x03

// The message of a caught exception may print an integer.
val raise_message : int -> unit
function raise_message(n) = throw(Error_internal(concat_str("at ", dec_str(n))))

// CHECK-LABEL: func.func @messages(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>
val messages : unit -> unit
function messages() =
  try raise_message(unsigned(S)) catch { Error_internal(_) => T = 0x04 }

// A decoded instruction whose constructor depends on the input holds one
// of the labels its decoding produces, so the other arms of a match fold.
union regidx = { Regidx : bits(5) }
union instr = { IA : bits(4), IB : bits(4), IC : regidx }

val decode : bits(8) -> instr
function decode(w) =
  if w[7 .. 4] == 0x0 then IA(w[3 .. 0])
  else if w[7 .. 4] == 0x1 then IB(w[3 .. 0])
  else IC(Regidx(w[4 .. 0]))

val reg_number : regidx -> bits(8)
function reg_number(Regidx(r)) = sail_zero_extend(r, 8)

val execute : instr -> bits(8)
function execute(i) =
  match i {
    IA(x) => sail_zero_extend(x, 8),
    IB(x) => sail_zero_extend(x, 8) + 0x10,
    IC(r) => reg_number(r),
  }

// CHECK-LABEL: func.func @decodes(
// CHECK-SAME: %arg0: i1 {isa.input = "encoding[4:4]"}
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
val decodes : bits(32) -> unit
function decodes(w) = T = execute(decode(w[7 .. 0]))

// A match that first tests a constructor the decoding cannot produce takes
// neither that arm nor a match failure.
val execute_first : instr -> bits(8)
function execute_first(i) =
  match i {
    IC(r) => if reg_number(r) == 0x00 then 0x01 else 0x02,
    IA(x) => sail_zero_extend(x, 8),
    IB(x) => sail_zero_extend(x, 8) + 0x10,
  }

// CHECK-LABEL: func.func @decodes_first(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
val decodes_first : bits(32) -> unit
function decodes_first(w) = T = execute_first(decode(w[7 .. 0]))

// CHECK-LABEL: func.func @catches(
// CHECK: isa.cut @fetch_wide(%{{.*}}) : (!hw.struct<>) -> i16
val catches : unit -> unit
function catches() =
  try { W = fetch_wide() } catch { Error_internal(_) => () }

// A value that only one path defines reaches the join as a block argument.
val maybe : unit -> option(bits(8))
function maybe() =
  if S == 0x00 then
    match fetch(T) { Ok(v) => Some(v), Err(_) => None() }
  else None()

// CHECK-LABEL: func.func @joins(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
val joins : unit -> unit
function joins() = match maybe() { Some(v) => T = v, None() => T = 0x05 }

// An integer of a register that starts arbitrary has the range of its type
// where it is an input.
register E : option(range(3, 31)) = None()

// CHECK-LABEL: func.func @ranges(
// CHECK-SAME: i6 {isa.input = "global:E.Some", isa.range = [#ap.int<3> : !ap.int, #ap.int<31> : !ap.int]}
val ranges : unit -> unit
function ranges() = if S == 0x00 then E = Some(4)

// A cut whose result width depends on a dynamic integer splits on it. The
// copies stay apart from each other until their results are extended to one
// width, although each may merge with the error path, whose payload is
// unspecified.
val read_bytes : forall 'n, 'n in {1, 2, 4}. int('n) -> bits(8 * 'n)

val read_part : forall 'n, 'n in {1, 2, 4}. int('n) -> result(bits(8 * 'n), unit)
function read_part(n) = if S[7] == bitone then Err(()) else Ok(read_bytes(n))

// CHECK-LABEL: func.func @parts(
// CHECK-DAG: isa.cut @read_bytes({{.*}}) -> i8
// CHECK-DAG: isa.cut @read_bytes({{.*}}) -> i16
// CHECK-DAG: isa.cut @read_bytes({{.*}}) -> i32
// CHECK: return
val parts : unit -> unit
function parts() = {
  let n : {1, 2, 4} =
    if S[0] == bitone then 1 else if S[1] == bitone then 2 else 4;
  match read_part(n) {
    Ok(v) => T = sail_zero_extend(v, 32)[15 .. 8],
    Err(_) => T = 0x00,
  }
}

// The tag of a union of one constructor holds that constructor, also in the
// result of a cut, and a match on booleans decides each of them, so neither
// match keeps a failure.
union single = { Only : bits(8) }
val fetch_single : unit -> single

val classify : (bool, bool) -> bits(8)
function classify(a, b) =
  match (a, b) {
    (true, _) => 0x01,
    (false, true) => 0x02,
    (false, false) => 0x03,
  }

// CHECK-LABEL: func.func @singles(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
val singles : unit -> unit
function singles() = {
  match fetch_single() { Only(v) => T = v };
  S = classify(S[0] == bitone, S[1] == bitone)
}

// A root that takes arguments reads each leaf of them as an input and
// returns each leaf of its result as an output.
union access = { Read : bits(8), Write : (bits(8), bits(8)) }
struct place = { addr : bits(16), write : bool }

val locate : (bits(16), access) -> result(place, bits(4))
function locate(base, request) =
  match request {
    Read(offset) =>
      if offset == 0xFF then Err(0x1)
      else Ok(struct { addr = base + sail_zero_extend(offset, 16), write = false }),
    Write(offset, value) => {
      T = value;
      Ok(struct { addr = base + sail_zero_extend(offset, 16), write = true })
    },
  }

// CHECK-LABEL: func.func @locate(
// CHECK-SAME: isa.input = "argument:request.tag"
// CHECK-SAME: isa.input = "argument:request.Read"
// CHECK-SAME: isa.input = "argument:base"
// CHECK-SAME: isa.input = "argument:request.Write.0"
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
// CHECK-SAME: isa.output = "result:tag"
// CHECK-SAME: isa.output = "result:Ok.addr"
// CHECK-SAME: isa.output = "result:Err"

// The configuration may give an argument a value, so that the arm of the
// other constructor and its inputs are gone.
// CHECK-LABEL: func.func @locate_read(
// CHECK-SAME: %arg0: i8 {isa.input = "argument:request.Read"}, %arg1: i16 {isa.input = "argument:base"}) -> (

// An argument without a name of its own has a name that no other argument
// has, and the message of an exception that escapes the root is poison.
val second : (bits(8), bits(8)) -> bits(8)
function second(_, arg0) =
  if arg0 == 0x00 then throw(Error_internal("zero")) else arg0

// CHECK-LABEL: func.func @second(
// CHECK-SAME: %arg0: i8 {isa.input = "argument:arg0"}) -> (
// CHECK-SAME: isa.output = "payload:exception"
// CHECK: ub.poison : i1

// So is the message of an exception that escapes a root without arguments.
val plain : unit -> unit
function plain() = if S == 0x00 then throw(Error_internal("zero")) else S = 0x01

// CHECK-LABEL: func.func @plain(
// CHECK-SAME: isa.output = "payload:exception"
// CHECK: ub.poison : i1

// An integer result records its range.
val signed_of : bits(8) -> int
function signed_of(x) = if x == 0x00 then -3 else if x == 0x01 then 7 else 2

// CHECK-LABEL: func.func @signed_of(
// CHECK-SAME: i4 {isa.output = "result", isa.range = [#ap.int<-3> : !ap.int, #ap.int<7> : !ap.int]}

// The argument of a function of several clauses has no name of its own, and
// a leaf of the result that holds no bits is not an output.
union opcode = { Inc : bits(8), Dec : bits(8) }
val run_op : opcode -> (bits(8), bits(0))
function clause run_op(Inc(x)) = (x + 0x01, sail_zeros(0))
function clause run_op(Dec(x)) = (x + 0xFF, sail_zeros(0))

// CHECK-LABEL: func.func @run_op(
// CHECK-SAME: isa.input = "argument:arg0.tag"
// CHECK-SAME: i8 {isa.output = "result:0"}) attributes {isa.typed}

// A configuration names only arguments that a root without an encoding
// takes.
// UNKNOWN: specialization error: root locate has no argument address
// ENCODING: an entry of functions with an encoding has no arguments
// NONE: specialization error: root loads takes no arguments that the configuration names

// An integer argument has the range of its type, also in a field, and the
// configuration gives one to an integer without bounds.
struct entry = { index : range(0, 7), value : bits(4) }
val total : (range(1, 5), entry, int) -> int
function total(n, e, m) = n + e.index + m

// CHECK-LABEL: func.func @total(
// CHECK-SAME: isa.input = "argument:n", isa.range = [#ap.int<1> : !ap.int, #ap.int<5> : !ap.int]
// CHECK-SAME: isa.input = "argument:e.index", isa.range = [#ap.int<0> : !ap.int, #ap.int<7> : !ap.int]
// CHECK-SAME: isa.input = "argument:m", isa.range = [#ap.int<-3> : !ap.int, #ap.int<9> : !ap.int]

// A leaf of a result that has no residual form is an error.
val places : bits(16) -> vector(2, place)
function places(base) =
  [struct { addr = base, write = false }, struct { addr = base, write = true }]

// RESULT: specialization error: the output result of root places has no residual form

// The definition that traps where it uses the register L is reported.
// WARN: cuts.sail:{{.*}}: error: a use of the register L, whose type cannot be lowered
// WARN: warning: 1 definitions could not be imported in full
