// Every operation of the static IR without cuts or choices has an SMT-LIB
// form. semantics.test checks the relations of these roots with Z3.
// RUN: isakit-smt %s --root bits -o %t.bits.smt2
// RUN: FileCheck %s --check-prefix=BITS < %t.bits.smt2
// RUN: not grep "declare-const tmp" %t.bits.smt2
// RUN: isakit-smt %s --root data | FileCheck %s --check-prefix=DATA
// RUN: isakit-smt %s --root control | FileCheck %s --check-prefix=CONTROL
// RUN: isakit-smt %s --root state -o %t.state.smt2
// RUN: FileCheck %s --check-prefix=STATE < %t.state.smt2
// RUN: not grep enc0 %t.state.smt2
// RUN: not isakit-smt %s 2>&1 | FileCheck %s --check-prefix=ROOTS
// RUN: not isakit-smt %s --root none 2>&1 | FileCheck %s --check-prefix=NONE

// ROOTS: smt error: the module has 4 roots, and --root selects one
// NONE: smt error: the module has no root none

!O = !isa.enum<"Outcome", ["Retired"]>
!OE = !isa.enum<"Outcome", ["Error_DAF", "Exception_Undef", "Retired"]>
!Mode = !isa.enum<"Mode", ["Off", "On", "Auto"]>
!P = !hw.struct<code: i3, flag: i1>
!S = !hw.struct<mode: !Mode, x: i8>
!Z = !hw.struct<m: !Mode, a: !hw.array<2xi8>>

// BITS: (set-logic QF_BV)
// BITS-NEXT: (define-fun Outcome.Retired () (_ BitVec 1) #b0)
// BITS-NEXT: (define-fun Outcome.Undecoded () (_ BitVec 1) #b1)
// BITS-DAG: (declare-const enc0 (_ BitVec 32))
// BITS-DAG: (declare-const s1.Cat (_ BitVec 14))
// BITS-DAG: (assert (= (bvand enc0 #xfffe0000) #x60000000))
// BITS-DAG: bvudiv
// BITS-DAG: bvurem
// BITS-DAG: bvsdiv
// BITS-DAG: bvsrem
// BITS-DAG: bvashr
// BITS-DAG: (_ repeat 3)
// BITS-DAG: (_ repeat 8)
func.func @bits(%a: i8 {isa.input = "encoding[7:0]"},
                %b: i8 {isa.input = "encoding[15:8]"},
                %c: i1 {isa.input = "encoding[16:16]"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:A"},
        i8 {isa.output = "global:B"}, i8 {isa.output = "global:C"},
        i16 {isa.output = "global:W"}, i1 {isa.output = "global:F"},
        i12 {isa.output = "global:Rep"}, i14 {isa.output = "global:Cat"},
        i8 {isa.output = "global:D"}, i8 {isa.output = "global:E"},
        i8 {isa.output = "global:Rm"}, i8 {isa.output = "global:Sm"})
    attributes {isa.encoding = "011000000000000xxxxxxxxxxxxxxxxx"} {
  %one = hw.constant 1 : i8
  %bnz = comb.or %b, %one : i8
  %add = comb.add %a, %b, %a : i8
  %sub = comb.sub %a, %b : i8
  %mul = comb.mul %a, %b : i8
  %and = comb.and %a, %b : i8
  %or = comb.or %a, %b : i8
  %xor = comb.xor %a, %b : i8
  %shl = comb.shl %a, %b : i8
  %shru = comb.shru %a, %b : i8
  %shrs = comb.shrs %a, %b : i8
  %divu = comb.divu %a, %bnz : i8
  %modu = comb.modu %a, %bnz : i8
  %divs = comb.divs %a, %bnz : i8
  %mods = comb.mods %a, %bnz : i8
  %s1 = comb.add %add, %sub, %mul, %and, %or, %xor : i8
  %s2 = comb.xor %shl, %shru, %shrs, %divu, %modu, %divs, %mods : i8
  %ult = comb.icmp ult %a, %b : i8
  %ule = comb.icmp ule %a, %b : i8
  %ugt = comb.icmp ugt %a, %b : i8
  %uge = comb.icmp uge %a, %b : i8
  %slt = comb.icmp slt %a, %b : i8
  %sle = comb.icmp sle %a, %b : i8
  %sgt = comb.icmp sgt %a, %b : i8
  %sge = comb.icmp sge %a, %b : i8
  %eq = comb.icmp eq %a, %b : i8
  %ne = comb.icmp ne %a, %b : i8
  %f1 = comb.xor %ult, %ule, %ugt, %uge : i1
  %f2 = comb.and %slt, %sle, %c : i1
  %f3 = comb.or %sgt, %sge, %eq : i1
  %f4 = arith.xori %ne, %c : i1
  %f5 = arith.andi %f1, %f2 : i1
  %f6 = arith.ori %f3, %f4 : i1
  %f = comb.xor %c, %f5, %f6 : i1
  %top = comb.extract %a from 7 : (i8) -> i1
  %mid = comb.extract %a from 2 : (i8) -> i4
  %cat = comb.concat %c, %a, %mid, %top : i1, i8, i4, i1
  %low = comb.extract %cat from 3 : (i14) -> i8
  %pick = comb.mux %top, %s1, %low : i8
  %sel = arith.select %c, %s2, %pick : i8
  %rep = comb.replicate %mid : (i4) -> i12
  %za = arith.extui %a : i8 to i16
  %sa = arith.extsi %b : i8 to i16
  %zc = arith.extui %c : i1 to i16
  %w1 = comb.add %za, %sa, %zc : i16
  %t = arith.trunci %w1 : i16 to i8
  %d = comb.divu %a, %b : i8
  %e = comb.divs %a, %b : i8
  %rm = comb.modu %a, %b : i8
  %sm = comb.mods %a, %b : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %s1, %sel, %t, %w1, %f, %rep, %cat, %d, %e, %rm, %sm
      : !O, i8, i8, i8, i16, i1, i12, i14, i8, i8, i8, i8
}

// DATA: (set-logic QF_ABV)
// DATA-DAG: (define-fun Mode.Auto () (_ BitVec 2) #b10)
// DATA-DAG: (declare-const s0.M (Array (_ BitVec 2) (_ BitVec 8)))
// DATA-DAG: (declare-const s1.N_2 (_ BitVec 8))
// DATA-DAG: (declare-const s1.Rec.code (_ BitVec 3))
// DATA-DAG: (declare-const s1.Rec.flag (_ BitVec 1))
// DATA-DAG: (declare-const s1.K (Array (_ BitVec 1) (_ BitVec 8)))
// DATA-DAG: (assert (and (bvsle #xd s0.Count) (bvsle s0.Count #x5)))
// DATA-DAG: (assert (bvule s0.Mode #b10))
// DATA-DAG: ((as const (Array (_ BitVec 1) (_ BitVec 8))) #x00)
func.func @data(%i: i2 {isa.input = "encoding[1:0]"},
                %m: !hw.array<4xi8> {isa.input = "global:M"},
                %mode: !Mode {isa.input = "global:Mode"},
                %count: i4 {isa.input = "global:Count",
                            isa.range = [#ap.int<-3> : !ap.int,
                                         #ap.int<5> : !ap.int]})
    -> (!O {isa.output = "outcome"}, !hw.array<4xi8> {isa.output = "global:M"},
        i8 {isa.output = "global:N[2]"}, !Mode {isa.output = "global:Mode"},
        !P {isa.output = "global:Rec"}, !hw.array<2xi8> {isa.output = "global:K"},
        i4 {isa.output = "global:Count"})
    attributes {isa.encoding = "10100000000000000000000000000xxx"} {
  %e = hw.array_get %m[%i] : !hw.array<4xi8>, i2
  %c1 = hw.constant 1 : i2
  %m1 = hw.array_get %m[%c1] : !hw.array<4xi8>, i2
  %sum = comb.add %e, %m1 : i8
  %m2 = hw.array_inject %m[%i], %sum : !hw.array<4xi8>, i2
  %code = comb.extract %sum from 0 : (i8) -> i3
  %flag = comb.extract %sum from 7 : (i8) -> i1
  %p = hw.struct_create (%code, %flag) : !P
  %k = hw.aggregate_constant [5 : i3, true] : !P
  %fl = hw.struct_extract %p["flag"] : !P
  %q = hw.struct_inject %k["code"], %code : !P
  %rec = arith.select %fl, %p, %q : !P
  %on = isa.enum.constant "On" : !Mode
  %auto = isa.enum.constant "Auto" : !Mode
  %is = isa.enum.eq %mode, %on : !Mode
  %next = arith.select %is, %auto, %mode : !Mode
  %arr = hw.array_create %sum, %e : i8
  %c3 = hw.constant 3 : i4
  %cnt = comb.sub %count, %c3 : i4
  %r = isa.enum.constant "Retired" : !O
  return %r, %m2, %e, %next, %rec, %arr, %cnt
      : !O, !hw.array<4xi8>, i8, !Mode, !P, !hw.array<2xi8>, i4
}

// Several exits, a payload, implementation choices with a range and with
// labels, and an output whose default holds an enumeration and an array.
// CONTROL: (set-logic QF_ABV)
// CONTROL-NEXT: (define-fun Outcome.Error_DAF () (_ BitVec 2) #b00)
// CONTROL-NEXT: (define-fun Outcome.Exception_Undef () (_ BitVec 2) #b01)
// CONTROL-NEXT: (define-fun Outcome.Retired () (_ BitVec 2) #b10)
// CONTROL-NEXT: (define-fun Outcome.Undecoded () (_ BitVec 2) #b11)
// CONTROL-DAG: (declare-const impdef.Has_feature (_ BitVec 1))
// CONTROL-DAG: (declare-const impdef.Level (_ BitVec 4))
// CONTROL-DAG: (declare-const impdef.Mode (_ BitVec 2))
// CONTROL-DAG: (assert (and (bvsle #x0 impdef.Level) (bvsle impdef.Level #x5)))
// CONTROL-DAG: (assert (bvule impdef.Mode #b10))
// CONTROL-DAG: (declare-const payload1.Undef.code (_ BitVec 3))
// CONTROL-DAG: (declare-const payload1.Undef.flag (_ BitVec 1))
func.func @control(%a: i4 {isa.input = "encoding[3:0]"},
                   %h: i1 {isa.input = "impdef:Has feature"},
                   %lv: i4 {isa.input = "impdef:Level",
                            isa.range = [#ap.int<0> : !ap.int,
                                         #ap.int<5> : !ap.int]},
                   %md: !Mode {isa.input = "impdef:Mode"},
                   %v: i8 {isa.input = "global:V"})
    -> (!OE {isa.output = "outcome"}, !P {isa.output = "payload:Undef"},
        i8 {isa.output = "global:V"}, !Z {isa.output = "global:Z"})
    attributes {isa.encoding = "1100000000000000000000000000xxxx"} {
  %c0 = hw.constant 0 : i4
  %zero = comb.icmp eq %a, %c0 : i4
  cf.cond_br %zero, ^raise, ^check
^raise:
  %code = comb.extract %v from 0 : (i8) -> i3
  %p = hw.struct_create (%code, %h) : !P
  %ex = isa.enum.constant "Exception_Undef" : !OE
  %zm = isa.enum.constant "On" : !Mode
  %za = hw.array_create %v, %v : i8
  %zv = hw.struct_create (%zm, %za) : !Z
  cf.br ^exit(%ex, %p, %v, %zv : !OE, !P, i8, !Z)
^check:
  %c1 = hw.constant 1 : i4
  %isone = comb.icmp eq %a, %c1 : i4
  cf.cond_br %isone, ^error, ^more
^error:
  %daf = isa.enum.constant "Error_DAF" : !OE
  %pe = ub.poison : !P
  %ze = ub.poison : !Z
  return %daf, %pe, %v, %ze : !OE, !P, i8, !Z
^more:
  %c2 = hw.constant 2 : i4
  %istwo = comb.icmp eq %a, %c2 : i4
  cf.cond_br %istwo, ^flip, ^rest
^flip:
  %ones = hw.constant -1 : i8
  %flipped = comb.xor %v, %ones : i8
  %ok2 = isa.enum.constant "Retired" : !OE
  %p2 = ub.poison : !P
  %z2 = ub.poison : !Z
  return %ok2, %p2, %flipped, %z2 : !OE, !P, i8, !Z
^rest:
  %c15 = hw.constant 15 : i4
  %never = comb.icmp ugt %a, %c15 : i4
  cf.cond_br %never, ^dead, ^done
^dead:
  isa.unreachable "infeasible path" UNR
^done:
  %poison = ub.poison : !P
  %ok = isa.enum.constant "Retired" : !OE
  %wide = arith.extui %lv : i4 to i8
  %on = isa.enum.constant "On" : !Mode
  %is = isa.enum.eq %md, %on : !Mode
  %bump = arith.extui %is : i1 to i8
  %w = comb.add %v, %wide, %bump : i8
  %zd = ub.poison : !Z
  cf.br ^exit(%ok, %poison, %w, %zd : !OE, !P, i8, !Z)
^exit(%o: !OE, %payload: !P, %out: i8, %z: !Z):
  return %o, %payload, %out, %z : !OE, !P, i8, !Z
}

// Nested state, elements of arrays, narrower reads and writes of globals,
// arrays of structures, arrays of one element, and a structure with an
// enumeration.
// STATE: ; This model takes zero for an ARBITRARY integer without a range, so it
// STATE: (set-logic QF_ABV)
// STATE-DAG: (declare-const s0.Flags.N (_ BitVec 1))
// STATE-DAG: (declare-const s0.M (Array (_ BitVec 2) (_ BitVec 8)))
// STATE-DAG: (declare-const s0.X (_ BitVec 8))
// STATE-DAG: (declare-const s0.T.code (Array (_ BitVec 1) (_ BitVec 3)))
// STATE-DAG: (declare-const s0.T.flag (Array (_ BitVec 1) (_ BitVec 1)))
// STATE-DAG: (declare-const s0.One (_ BitVec 8))
// STATE-DAG: (declare-const s0.Q_1 (_ BitVec 8))
// STATE-DAG: (declare-const s0.SR.mode (_ BitVec 2))
// STATE-DAG: (assert (bvule s0.SR.mode #b10))
func.func @state(%m1: i8 {isa.input = "global:M[1]", isa.length = 4 : i64},
                 %n: i1 {isa.input = "global:Flags.N"},
                 %x: i4 {isa.input = "global:X",
                         isa.range = [#ap.int<-8> : !ap.int,
                                      #ap.int<7> : !ap.int]},
                 %t: !hw.array<2x!P> {isa.input = "global:T"},
                 %one: !hw.array<1xi8> {isa.input = "global:One"},
                 %q: i8 {isa.input = "global:Q[1]"},
                 %y: i8 {isa.input = "global:Y",
                         isa.range = [#ap.int<-100> : !ap.int,
                                      #ap.int<100> : !ap.int]},
                 %sr: !S {isa.input = "global:SR"})
    -> (!O {isa.output = "outcome"},
        i8 {isa.output = "global:M[3]", isa.length = 4 : i64},
        i1 {isa.output = "global:Flags.N"}, i8 {isa.output = "global:X"},
        !hw.array<2x!P> {isa.output = "global:T"},
        !hw.array<1xi8> {isa.output = "global:One"},
        i4 {isa.output = "global:Y"}, !S {isa.output = "global:SR"})
    attributes {isa.fixed} {
  %true = hw.constant true
  %nn = comb.xor %n, %true : i1
  %ix = arith.extsi %x : i4 to i8
  %sum = comb.add %m1, %ix, %q : i8
  %i1 = hw.constant 1 : i1
  %e = hw.array_get %t[%i1] : !hw.array<2x!P>, i1
  %code, %flag = hw.struct_explode %e : !P
  %fresh = hw.struct_create (%code, %nn) : !P
  %t2 = hw.array_inject %t[%i1], %fresh : !hw.array<2x!P>, i1
  %i0 = hw.constant 0 : i0
  %o = hw.array_get %one[%i0] : !hw.array<1xi8>, i0
  %o2 = comb.add %o, %sum : i8
  %one2 = hw.array_create %o2 : i8
  %table = hw.aggregate_constant [7 : i8, 9 : i8] : !hw.array<2xi8>
  %pick = hw.array_get %table[%flag] : !hw.array<2xi8>, i1
  %m3 = comb.add %sum, %pick : i8
  %ny = comb.extract %y from 0 : (i8) -> i4
  %r = isa.enum.constant "Retired" : !O
  %sx = hw.struct_inject %sr["x"], %sum : !S
  return %r, %m3, %nn, %sum, %t2, %one2, %ny, %sx
      : !O, i8, i1, i8, !hw.array<2x!P>, !hw.array<1xi8>, i4, !S
}
