// RUN: isakit-opt %s --split-input-file --verify-diagnostics

func.func @bad_label() {
  // expected-error @+1 {{label "Blue" is not a label of '!isa.enum<"Color", ["Red", "Green"]>'}}
  %0 = isa.enum.constant "Blue" : !isa.enum<"Color", ["Red", "Green"]>
  return
}

// -----

// expected-error @+1 {{enumeration "Color" repeats the label "Red"}}
func.func private @repeated(!isa.enum<"Color", ["Red", "Red"]>)

// -----

func.func @bad_print(%x: !isa.array<!ap.int>) {
  // expected-error @+1 {{cannot print a value of type '!isa.array<!ap.int>'}}
  %0 = isa.to_string %x : !isa.array<!ap.int>
  return
}

// -----

isa.exception_type @E : !hw.struct<code: !ap.int>

func.func @bad_payload(%b: !ap.bits) {
  %p = hw.struct_create (%b) : !hw.struct<code: !ap.bits>
  // expected-error @+1 {{has a payload of type '!hw.struct<code: !ap.bits>' but the exception type expects '!hw.struct<code: !ap.int>'}}
  %e = isa.exception.create @E(%p) : !hw.struct<code: !ap.bits>
  isa.throw %e
}

// -----

func.func @undefined_exception(%e: !isa.exception) -> i1 {
  // expected-error @+1 {{references an undefined exception type @Missing}}
  %0 = isa.exception.is %e, @Missing
  return %0 : i1
}

// -----

func.func private @f(!ap.int) -> !ap.int

func.func @bad_unwind(%x: !ap.int) -> !ap.int {
  // expected-error @+1 {{expects the first argument of the unwind successor to have type !isa.exception}}
  %r = isa.invoke @f(%x) to ^normal unwind ^handler : (!ap.int) -> !ap.int
^normal:
  return %r : !ap.int
^handler(%e: !ap.int):
  return %e : !ap.int
}

// -----

func.func private @f(!ap.int) -> !ap.int

func.func @bad_callee(%x: !ap.bits) -> !ap.int {
  // expected-error @+1 {{does not match the type of @f}}
  %r = isa.invoke @f(%x) to ^normal unwind ^handler : (!ap.bits) -> !ap.int
^normal:
  return %r : !ap.int
^handler(%e: !isa.exception):
  isa.throw %e
}

// -----

// expected-error @+1 {{enumeration "Color" has no labels}}
func.func private @no_labels(!isa.enum<"Color", []>)

// -----

// expected-error @+1 {{enumeration labels must be strings}}
func.func private @integer_label(!isa.enum<"Color", [1]>)

// -----

func.func @bad_print_type(%a: !isa.array<!ap.int>) {
  // expected-error @+1 {{cannot print a value of type '!isa.array<!ap.int>'}}
  isa.print (%a : !isa.array<!ap.int>)
  return
}

// -----

isa.exception_type @E : !hw.struct<code: !ap.int>

func.func @bad_payload_type(%e: !isa.exception) -> !hw.struct<code: !ap.bits> {
  // expected-error @+1 {{has type '!hw.struct<code: !ap.bits>' but the exception type has payload '!hw.struct<code: !ap.int>'}}
  %p = isa.exception.payload %e, @E : !hw.struct<code: !ap.bits>
  return %p : !hw.struct<code: !ap.bits>
}

// -----

func.func @undefined_callee() {
  // expected-error @+1 {{calls an undefined function @missing}}
  isa.invoke @missing() to ^normal unwind ^handler : () -> ()
^normal:
  return
^handler(%e: !isa.exception):
  isa.throw %e
}

// -----

func.func private @f() -> !ap.int

func.func @result_in_handler() -> !ap.int {
  // expected-error @+1 {{has results used where the normal successor does not dominate}}
  %r = isa.invoke @f() to ^normal unwind ^handler : () -> !ap.int
^normal:
  return %r : !ap.int
^handler(%e: !isa.exception):
  return %r : !ap.int
}

// -----

func.func private @f()

func.func @normal_arguments(%x: !ap.int) {
  // expected-error @+1 {{branch has 0 operands for successor #0, but target block has 1}}
  isa.invoke @f() to ^normal unwind ^handler : () -> ()
^normal(%y: !ap.int):
  return
^handler(%e: !isa.exception):
  isa.throw %e
}

// -----

func.func private @f() -> !ap.int

func.func @shared_normal(%c: i1, %x: !ap.int) -> !ap.int {
  cf.cond_br %c, ^call, ^other
^call:
  // expected-error @+1 {{has results used although the normal successor has a predecessor it does not dominate}}
  %r = isa.invoke @f() to ^normal unwind ^handler : () -> !ap.int
^other:
  cf.br ^normal
^normal:
  return %r : !ap.int
^handler(%e: !isa.exception):
  isa.throw %e
}

// -----

func.func @arbitrary_missing_width() -> !ap.bits {
  // expected-error @+1 {{expects 1 shape operands, found 0}}
  %a = isa.arbitrary : !ap.bits
  return %a : !ap.bits
}

// -----

func.func @arbitrary_missing_ranges(%x: !ap.int) -> !ap.int {
  // expected-error @+1 {{expects a range count for each integer in the type, at most the number of shape operands}}
  %a = isa.arbitrary(%x, %x) : !ap.int
  return %a : !ap.int
}

// -----

func.func @arbitrary_huge_ranges() -> !ap.int {
  // expected-error @+1 {{expects a range count for each integer in the type, at most the number of shape operands}}
  %a = isa.arbitrary ranges [2147483648] : !ap.int
  return %a : !ap.int
}

// -----

func.func @bad_clmul(%a: i64, %b: i64) -> i64 {
  // expected-error @+1 {{expects a result as wide as both operands together}}
  %p = isa.clmul %a, %b : (i64, i64) -> i64
  return %p : i64
}
