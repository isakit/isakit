// RUN: isakit-run %s | FileCheck %s

// An exception leaves every frame up to the nearest invoke, and a call that
// completes continues at the normal successor.
// CHECK:      normal 4
// CHECK-NEXT: caught 7
isa.exception_type @E : !hw.struct<code: !ap.int>

func.func @inner(%x: !ap.int) -> !ap.int {
  %limit = ap.int.constant 5
  %big = ap.int.cmp gt, %x, %limit
  cf.cond_br %big, ^throw, ^ok
^throw:
  %payload = hw.struct_create (%x) : !hw.struct<code: !ap.int>
  %e = isa.exception.create @E(%payload) : !hw.struct<code: !ap.int>
  isa.throw %e
^ok:
  return %x : !ap.int
}

func.func @middle(%x: !ap.int) -> !ap.int {
  %r = func.call @inner(%x) : (!ap.int) -> !ap.int
  return %r : !ap.int
}

func.func @main() -> !ap.int {
  %four = ap.int.constant 4
  %seven = ap.int.constant 7
  %zero = ap.int.constant 0
  %normal = isa.string.constant "normal "
  %caught = isa.string.constant "caught "
  %a = isa.invoke @middle(%four) to ^next unwind ^handler : (!ap.int) -> !ap.int
^next:
  isa.print newline(%normal, %a : !isa.string, !ap.int)
  %b = isa.invoke @middle(%seven) to ^done unwind ^handler : (!ap.int) -> !ap.int
^done:
  return %b : !ap.int
^handler(%e: !isa.exception):
  %is = isa.exception.is %e, @E
  %payload = isa.exception.payload %e, @E : !hw.struct<code: !ap.int>
  %code = hw.struct_extract %payload["code"] : !hw.struct<code: !ap.int>
  isa.print newline(%caught, %code : !isa.string, !ap.int)
  return %zero : !ap.int
}
