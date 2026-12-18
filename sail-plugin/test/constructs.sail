default Order dec

$include <prelude.sail>

type width : Int = config test.width
constraint width in {32, 64}

/*! A record with a documentation comment. */
struct pair = {
  first : bits(8),
  second : int,
}

enum colour = { Red, Green, Blue }

union shape = {
  Circle : int,
  Rectangle : (int, int),
  Empty : unit,
}

bitfield flags : bits(8) = {
  HIGH : 7 .. 4,
  LOW : 3 .. 0,
}

union exception = {
  Failure : string,
}

register counter : bits(8)
register R : bits(width)

private val area : shape -> int
function area(s) =
  match s {
    Circle(r) => 3 * r * r,
    Rectangle(w, h) => w * h,
    Empty() => 0,
  }

val countdown : nat -> nat
function {n => n} countdown(n) = if n == 0 then 0 else countdown(n - 1)

val typed : int -> int
function typed(x : int) -> int = x + 1

val loops : int -> int
function loops(n) = {
  var total : int = 0;
  foreach (i from 0 to n by 1 in inc) {
    total = total + i;
  };
  var j : int = 0;
  while j < n termination_measure(n - j) do {
    j = j + 1;
  };
  repeat {
    j = j - 1;
  } until j <= 0;
  total
}

val measured : int -> int
function measured(n) = {
  var i : int = 0;
  while i < n do {
    i = i + 1;
  };
  i
}

termination_measure measured while n - i

val sum_list : list(int) -> int
function sum_list(xs) =
  match xs {
    [||] => 0,
    x :: rest => x + sum_list(rest),
  }

val refs : unit -> bits(8)
function refs() = {
  let r = ref counter;
  (*r) = 0x01;
  *r
}

val catching : int -> int
function catching(x) =
  try {
    if x < 0 then throw(Failure("negative"));
    x
  } catch {
    Failure(_) => 0,
  }

val records : pair -> pair
function records(p) = {
  let q = { p with second = p.second + 1 };
  let struct { first = f, second = _ } = q;
  { q with first = f }
}

val bitfields : flags -> bits(4)
function bitfields(f) = [f with LOW = 0x3][HIGH]

val as_pattern : (int, int) -> int
function as_pattern(t) =
  match t {
    (0, _) as z => let (_, b) = z in b,
    (a, b) => a + b,
  }

mapping colour_bits : colour <-> bits(2) = {
  Red <-> 0b00,
  Green <-> 0b01,
  Blue <-> 0b10,
}

scattered union op

union clause op = Add : (bits(5), bits(5))
union clause op = Neg : bits(5)

val execute : op -> int
scattered function execute

function clause execute(Add(a, b)) = unsigned(a) + unsigned(b)
function clause execute(Neg(a)) = negate(unsigned(a))

end execute
end op

val configured : unit -> bool
function configured() = config test.enabled : bool

val widths : unit -> bits(width)
function widths() = sail_zeros(sizeof(width))

val vectors : bits(8) -> bits(8)
function vectors(v) = {
  let w = [v with 0 = bitone];
  let u = [w with 3 .. 2 = 0b11];
  u[7 .. 4] @ u[3 .. 0]
}

val options : option(int) -> int
function options(o) = match o { Some(x) => x, None() => 0 }
