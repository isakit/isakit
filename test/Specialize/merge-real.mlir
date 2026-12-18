// RUN: isakit --spec %s --config %S/Inputs/merge-real.yaml --check 200 --emit mlir | FileCheck %s

// A real that one path computes merges with the unspecified real of the
// other through a block argument, since its residuals are defined on that
// path alone.
// CHECK-LABEL: func.func @realm(

module {
  func.func @realm() {
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    %p = ub.poison : !ap.real
    cf.cond_br %c, ^bb1, ^bb2(%p : !ap.real)
  ^bb1:
    %t0 = var.global.ref @T : !var.ref<!ap.bits>
    %t = var.load %t0 : !var.ref<!ap.bits>
    %i = ap.bits.to_uint %t
    %r = ap.real.from_int %i
    cf.br ^bb2(%r : !ap.real)
  ^bb2(%x: !ap.real):
    %c2 = ap.bits.cmp eq, %s, %zero
    cf.cond_br %c2, ^bb3, ^bb4
  ^bb3:
    %three = ap.real.constant 3
    %f = ap.real.cmp gt, %x, %three
    %x0 = var.global.ref @B : !var.ref<i1>
    var.store %f, %x0 : !var.ref<i1>
    cf.br ^bb4
  ^bb4:
    return
  }
  var.global var @B : i1 {
    %a = hw.constant false
    var.yield %a : i1
  }
  var.global var @T : !ap.bits {
    %w = ap.int.constant 8
    %a = isa.arbitrary(%w) : !ap.bits
    var.yield %a : !ap.bits
  }
  var.global var @S : !ap.bits {
    %w = ap.int.constant 8
    %a = isa.arbitrary(%w) : !ap.bits
    var.yield %a : !ap.bits
  }
}
