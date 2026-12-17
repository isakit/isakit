// RUN: isakit-opt %s --split-input-file --verify-diagnostics

func.func private @f() -> !ap.int

// A result may be used in a region nested in the normal successor, and in a
// loop headed by the normal successor.
func.func @accepted(%c: i1) {
  %r = isa.invoke @f() to ^normal unwind ^handler : () -> !ap.int
^normal:
  scf.if %c {
    isa.print (%r : !ap.int)
  }
  isa.print (%r : !ap.int)
  cf.cond_br %c, ^normal, ^exit
^exit:
  return
^handler(%e: !isa.exception):
  isa.throw %e
}

// -----

func.func private @f() -> !ap.int

func.func @same_successors(%x: !isa.exception) {
  // expected-error @+1 {{expects distinct normal and unwind successors when the results are used}}
  %r = isa.invoke @f() to ^both(%x : !isa.exception) unwind ^both : () -> !ap.int
^both(%e: !isa.exception):
  isa.print (%r : !ap.int)
  isa.throw %e
}

// -----

func.func private @f() -> !ap.int

func.func @reached_from_handler() {
  // expected-error @+1 {{has results used although the normal successor has a predecessor it does not dominate}}
  %r = isa.invoke @f() to ^normal unwind ^handler : () -> !ap.int
^normal:
  isa.print (%r : !ap.int)
  return
^handler(%e: !isa.exception):
  cf.br ^normal
}

// -----

func.func private @f() -> !ap.int

func.func @nested_in_handler(%c: i1) {
  // expected-error @+1 {{has results used where the normal successor does not dominate}}
  %r = isa.invoke @f() to ^normal unwind ^handler : () -> !ap.int
^normal:
  return
^handler(%e: !isa.exception):
  scf.if %c {
    isa.print (%r : !ap.int)
  }
  isa.throw %e
}
