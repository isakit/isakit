// RUN: isakit --spec %s --config %S/Inputs/merge-labels.yaml --check 200 --emit mlir | FileCheck %s

// Two paths rule out different labels of one dynamic enumeration value, so
// the value they merge into may hold either label, and the comparison after
// the merge stays dynamic.
// CHECK-LABEL: func.func @lab(
// CHECK: isa.enum.eq

!C = !isa.enum<"C", ["L1", "L2", "L3"]>
module {
  func.func @f() {
    %s0 = var.global.ref @S : !var.ref<!ap.bits>
    %s = var.load %s0 : !var.ref<!ap.bits>
    %e0 = var.global.ref @E : !var.ref<!C>
    %ea = var.load %e0 : !var.ref<!C>
    %f0 = var.global.ref @F : !var.ref<!C>
    %fb = var.load %f0 : !var.ref<!C>
    %t0 = var.global.ref @T : !var.ref<i1>
    %tt = var.load %t0 : !var.ref<i1>
    %e = arith.select %tt, %ea, %fb : !C
    %l1 = isa.enum.constant "L1" : !C
    %l2 = isa.enum.constant "L2" : !C
    %zero = ap.bits.constant 0 : i8
    %c = ap.bits.cmp eq, %s, %zero
    cf.cond_br %c, ^bb1, ^bb2
  ^bb1:
    %q1 = isa.enum.eq %e, %l1 : !C
    cf.cond_br %q1, ^bbx, ^bbj
  ^bb2:
    %q2 = isa.enum.eq %e, %l2 : !C
    cf.cond_br %q2, ^bbx, ^bbj
  ^bbj:
    %g0 = var.global.ref @G : !var.ref<!C>
    var.store %e, %g0 : !var.ref<!C>
    return
  ^bbx:
    isa.unreachable "failed" UNR
  }
  func.func @lab() {
    func.call @f() : () -> ()
    %g0 = var.global.ref @G : !var.ref<!C>
    %g = var.load %g0 : !var.ref<!C>
    %l1 = isa.enum.constant "L1" : !C
    %q3 = isa.enum.eq %g, %l1 : !C
    %b0 = var.global.ref @B : !var.ref<i1>
    var.store %q3, %b0 : !var.ref<i1>
    return
  }
  var.global var @B : i1 {
    %a = hw.constant false
    var.yield %a : i1
  }
  var.global var @G : !C {
    %a = isa.enum.constant "L3" : !C
    var.yield %a : !C
  }
  var.global var @E : !C {
    %a = isa.arbitrary : !C
    var.yield %a : !C
  }
  var.global var @F : !C {
    %a = isa.arbitrary : !C
    var.yield %a : !C
  }
  var.global var @T : i1 {
    %a = isa.arbitrary : i1
    var.yield %a : i1
  }
  var.global var @S : !ap.bits {
    %w = ap.int.constant 8
    %a = isa.arbitrary(%w) : !ap.bits
    var.yield %a : !ap.bits
  }
}
