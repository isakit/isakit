// RUN: not isakit-run %s 2>&1 | FileCheck %s

// CHECK: ASL Dynamic error (DE_UE): uncaught exception E
isa.exception_type @E : !hw.struct<>

func.func @fail() {
  %payload = hw.struct_create () : !hw.struct<>
  %e = isa.exception.create @E(%payload) : !hw.struct<>
  isa.throw %e
}

func.func @main() -> !ap.int {
  func.call @fail() : () -> ()
  %zero = ap.int.constant 0
  return %zero : !ap.int
}
