// RUN: isakit --spec %s --config %S/Inputs/merge-dominating.yaml --check 200 --emit mlir | FileCheck %s

// A bitvector defined before the branch merges with an unspecified value
// as itself, keeping its constant bits, so the branch on its top bit folds.
// CHECK-LABEL: func.func @seg(
// CHECK-NOT: isa.arbitrary

module {
  func.func @seg() {
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %t0 = var.global.ref @T : !var.ref<!ap.bits>
    %t = var.load %t0 : !var.ref<!ap.bits>
    %z4 = ap.bits.constant 0 : i4
    %lo = ap.int.constant 0
    %four = ap.int.constant 4
    %tl = ap.bits.extract %t, %lo, %four
    %v = ap.bits.concat %z4, %tl
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    %p = ub.poison : !ap.bits
    cf.cond_br %c, ^bb1, ^bb2(%p : !ap.bits)
  ^bb1:
    cf.br ^bb2(%v : !ap.bits)
  ^bb2(%x: !ap.bits):
    cf.cond_br %c, ^bb3, ^bb6
  ^bb3:
    %seven = ap.int.constant 7
    %one = ap.int.constant 1
    %top = ap.bits.extract %x, %seven, %one
    %b1 = ap.bits.constant 1 : i1
    %d = ap.bits.cmp eq, %top, %b1
    cf.cond_br %d, ^bb4, ^bb5
  ^bb4:
    %u = isa.arbitrary ranges [0] : !ap.int
    %k = ap.int.constant 3
    %e = ap.int.cmp eq, %u, %k
    cf.cond_br %e, ^bb5, ^bb5
  ^bb5:
    %r0 = var.global.ref @R : !var.ref<!ap.bits>
    var.store %x, %r0 : !var.ref<!ap.bits>
    return
  ^bb6:
    return
  }
  var.global var @R : !ap.bits {
    %w = ap.int.constant 8
    %a = isa.arbitrary(%w) : !ap.bits
    var.yield %a : !ap.bits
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
