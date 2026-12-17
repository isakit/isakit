// RUN: not isakit-run %s 2>&1 | FileCheck %s

// A function may have as many active calls as its recursion limit.
// CHECK:      3
// CHECK-NEXT: ASL Dynamic error (DE_LE): recursion limit reached
func.func @depth(%n: !ap.int) -> !ap.int attributes {isa.recurse_limit = #ap.int<3> : !ap.int} {
  %one = ap.int.constant 1
  %done = ap.int.cmp le, %n, %one
  cf.cond_br %done, ^base, ^step
^base:
  return %one : !ap.int
^step:
  %m = ap.int.sub %n, %one
  %r = func.call @depth(%m) : (!ap.int) -> !ap.int
  %s = ap.int.add %r, %one
  return %s : !ap.int
}

func.func @main() -> !ap.int {
  %three = ap.int.constant 3
  %four = ap.int.constant 4
  %a = func.call @depth(%three) : (!ap.int) -> !ap.int
  isa.print newline(%a : !ap.int)
  %b = func.call @depth(%four) : (!ap.int) -> !ap.int
  return %b : !ap.int
}
