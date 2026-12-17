// RUN: isakit-opt %s --inline | FileCheck %s

isa.exception_type @E : !hw.struct<>

func.func private @throws() -> !ap.int {
  %p = hw.struct_create () : !hw.struct<>
  %e = isa.exception.create @E(%p) : !hw.struct<>
  isa.throw %e
}

func.func private @fails() {
  isa.unreachable "failed" UNR
}

// Callees ending in isa.throw or isa.unreachable are not inlined into
// single-block regions, which cannot hold the extra block.
// CHECK-LABEL: func.func @in_if
// CHECK: scf.if
// CHECK: call @throws
func.func @in_if(%c: i1, %x: !ap.int) -> !ap.int {
  %r = scf.if %c -> !ap.int {
    %v = func.call @throws() : () -> !ap.int
    scf.yield %v : !ap.int
  } else {
    scf.yield %x : !ap.int
  }
  return %r : !ap.int
}

// CHECK-LABEL: func.func @in_void_if
// CHECK: scf.if
// CHECK: call @fails
func.func @in_void_if(%c: i1) {
  scf.if %c {
    func.call @fails() : () -> ()
  }
  return
}
