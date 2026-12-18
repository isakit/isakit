// RUN: isakit --spec %s --config %S/Inputs/merge-unspecified.yaml --check 50 --emit mlir | FileCheck %s

// An exception that one path raises merges with the unspecified value of the
// other path, whose payload is unspecified.
// CHECK-LABEL: func.func @raises(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>

// An integer input that one path writes with poison merges with the unread
// input of the other path, which needs no range.
// CHECK-LABEL: func.func @writes(
// CHECK-SAME: -> (!isa.enum<"Outcome", ["Retired"]>
module {
  isa.exception_type @E : !hw.struct<v: !ap.bits>
  func.func @make() -> !isa.exception {
    %p = ub.poison : !isa.exception
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    cf.cond_br %c, ^bb1, ^bb2
  ^bb1:
    %t0 = var.global.ref @T : !var.ref<!ap.bits>
    %t = var.load %t0 : !var.ref<!ap.bits>
    %payload = hw.struct_create (%t) : !hw.struct<v: !ap.bits>
    %e = isa.exception.create @E(%payload) : !hw.struct<v: !ap.bits>
    cf.br ^bb3(%e : !isa.exception)
  ^bb2:
    cf.br ^bb3(%p : !isa.exception)
  ^bb3(%x: !isa.exception):
    return %x : !isa.exception
  }
  func.func @raises() {
    %x = func.call @make() : () -> !isa.exception
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    cf.cond_br %c, ^bb1, ^bb2
  ^bb1:
    %payload = isa.exception.payload %x, @E : !hw.struct<v: !ap.bits>
    %v = hw.struct_extract %payload["v"] : !hw.struct<v: !ap.bits>
    var.store %v, %s0 : !var.ref<!ap.bits>
    cf.br ^bb2
  ^bb2:
    return
  }
  func.func @writes() {
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    cf.cond_br %c, ^bb1, ^bb2
  ^bb1:
    %p = ub.poison : !ap.int
    %x = var.global.ref @X : !var.ref<!ap.int>
    var.store %p, %x : !var.ref<!ap.int>
    cf.br ^bb2
  ^bb2:
    %t = var.global.ref @T : !var.ref<!ap.bits>
    var.store %s, %t : !var.ref<!ap.bits>
    return
  }
  var.global var @X : !ap.int {
    %a = isa.arbitrary ranges [0] : !ap.int
    var.yield %a : !ap.int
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
