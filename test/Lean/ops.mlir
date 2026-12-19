// Every operation of the static IR has a Lean form, and the checks compare
// the model with the interpreter on random inputs.
// REQUIRES: lean
// RUN: isakit-lean %s --namespace Ops --tests 60 -o %t.lean
// RUN: FileCheck %s < %t.lean
// RUN: cd %isakit_lean && %lean %t.lean

!O = !isa.enum<"Outcome", ["Retired"]>
!OE = !isa.enum<"Outcome", ["Error_DAF", "Exception_Undef", "Retired"]>
!Mode = !isa.enum<"Mode", ["Off", "On", "Auto"]>
!P = !hw.struct<code: i3, flag: i1>
!D = !hw.struct<"0": i8, mode: !Mode>

// CHECK-LABEL: inductive Mode where
// CHECK-NEXT: | Off
// CHECK-LABEL: inductive Outcome where
// CHECK-NEXT: | Error_DAF
// CHECK-NEXT: | Exception_Undef
// CHECK-NEXT: | Retired
// CHECK-NEXT: | Undecoded
// CHECK-LABEL: structure S0 where
// CHECK-NEXT: code : BitVec 3
// CHECK-NEXT: flag : Bool
// CHECK-LABEL: structure S_Ctl_Sub where
// CHECK-NEXT: x : BitVec 8
// CHECK-LABEL: structure S_Ctl_end where
// CHECK-LABEL: structure S_Flags where
// CHECK-NEXT: N : Bool
// CHECK-NEXT: Z : Bool
// CHECK-LABEL: structure S_Ctl where
// CHECK-NEXT: Sub : S_Ctl_Sub
// CHECK-NEXT: «end» : S_Ctl_end
// CHECK-LABEL: structure S_at where
// CHECK-LABEL: structure State where
// CHECK-DAG: Flags : S_Flags
// CHECK-DAG: Ctl : S_Ctl
// CHECK-DAG: Rows : (BitVec 2 → BitVec 8)
// CHECK-DAG: M : (BitVec 2 → BitVec 8)
// CHECK-DAG: N_2 : BitVec 8
// CHECK-DAG: Mode : Mode
// CHECK-DAG: Count : BitVec 4
// CHECK-DAG: Two : (BitVec 1 → BitVec 8)
// CHECK-DAG: P : BitVec 8
// CHECK-DAG: P_1 : BitVec 8
// CHECK-DAG: Wide : BitVec 11
// CHECK-DAG: Arr_1 : BitVec 4
// CHECK-LABEL: def State.Valid (s : State) : Prop :=
// CHECK-NEXT: s.Count.toInt ≤ (5 : Int)
// CHECK-SAME: s.Arr_1.toInt ≤ (5 : Int)
// CHECK-SAME: s.Wide.toInt ≤ (1000 : Int)
// CHECK-LABEL: class Env (E : Type) where
// CHECK-DAG: Load_set_8 : E → BitVec 4 → BitVec 8 → E
// CHECK-DAG: Load_8 : E → BitVec 4 → E × BitVec 8
// CHECK-DAG: Pair : E → Bool → E × (BitVec 8 × S{{[0-9]+}})
// CHECK-DAG: arbitrary : E → (n : Nat) → E × BitVec n
// CHECK-DAG: arbitrary_Bool : E → E × Bool
// CHECK-DAG: arbitrary_Mode : E → E × Mode
// CHECK-DAG: impdef_Has_feature : E → Bool
// CHECK-LABEL: structure Result (E : Type) where
// CHECK: payload_Undef : S0 := Inhabited.default

// CHECK-LABEL: def bits
// CHECK-DAG: x0 + x1 + x0
// CHECK-DAG: x0 - x1
// CHECK-DAG: x0 * x1
// CHECK-DAG: x0 &&& x1
// CHECK-DAG: x0 ||| x1
// CHECK-DAG: x0 ^^^ x1
// CHECK-DAG: <<<
// CHECK-DAG: >>>
// CHECK-DAG: .sshiftRight'
// CHECK-DAG: .sdiv
// CHECK-DAG: .srem
// CHECK-DAG: .ult
// CHECK-DAG: .sle
// CHECK-DAG: .extractLsb' 2 4
// CHECK-DAG: .getLsbD 7
// CHECK-DAG: BitVec.replicate 3
// CHECK-DAG: Isakit.clmul 12 x1 x{{[0-9]+}}
// CHECK-DAG: Isakit.clmul 9 (BitVec.ofBool x2) x0
// CHECK-DAG: Isakit.clmul 128
// CHECK-DAG: (BitVec.ofBool x2) ++ x0 ++ x{{[0-9]+}} ++ (BitVec.ofBool x{{[0-9]+}})
// CHECK-DAG: .setWidth 16
// CHECK-DAG: .signExtend 16
// CHECK-DAG: x{{[0-9]+}} && x{{[0-9]+}} && x2
// CHECK-DAG: x{{[0-9]+}} ^^ x2
func.func @bits(%a: i8 {isa.input = "encoding[7:0]"},
                %b: i8 {isa.input = "encoding[15:8]"},
                %c: i1 {isa.input = "encoding[16:16]"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:A"},
        i8 {isa.output = "global:B"}, i8 {isa.output = "global:C"},
        i16 {isa.output = "global:W"}, i1 {isa.output = "global:F"},
        i12 {isa.output = "global:Rep"}, i14 {isa.output = "global:Cat"},
        i12 {isa.output = "global:Clmul"}, i9 {isa.output = "global:Clmul1"},
        i128 {isa.output = "global:Clmul64"})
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
  %cl = isa.clmul %b, %mid : (i8, i4) -> i12
  %cl1 = isa.clmul %c, %a : (i1, i8) -> i9
  %a64 = comb.replicate %a : (i8) -> i64
  %b64 = comb.replicate %b : (i8) -> i64
  %cl64 = isa.clmul %b64, %a64 : (i64, i64) -> i128
  %r = isa.enum.constant "Retired" : !O
  return %r, %s1, %sel, %t, %w1, %f, %rep, %cat, %cl, %cl1, %cl64
      : !O, i8, i8, i8, i16, i1, i12, i14, i12, i9, i128
}

// CHECK-LABEL: def data
// CHECK-DAG: s.M x{{[0-9]+}}
// CHECK-DAG: Isakit.update
// CHECK-DAG: Isakit.ofList [
// CHECK-DAG: S{{[0-9]+}}.mk
// CHECK-DAG: { x{{[0-9]+}} with code := x{{[0-9]+}} }
// CHECK-DAG: Mode.Auto
// CHECK-DAG: s.Mode == Mode.On
// CHECK-DAG: N_2 :=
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

// CHECK-LABEL: def effects
// CHECK-DAG: let (e, x{{[0-9]+}}) := Env.Load_8 e
// CHECK-DAG: let e := Env.Load_set_8 e
// CHECK-DAG: let (e, x{{[0-9]+}}, x{{[0-9]+}}) := Env.Pair e
// CHECK-DAG: Env.arbitrary e 8
// CHECK-DAG: Env.arbitrary_Bool e
// CHECK-DAG: Env.arbitrary_Mode e
// CHECK-DAG: Env.impdef_Has_feature e
// CHECK-DAG: payload_Undef :=
// CHECK-DAG: .f0
func.func @effects(%a: i4 {isa.input = "encoding[3:0]"},
                   %h: i1 {isa.input = "impdef:Has feature"})
    -> (!OE {isa.output = "outcome"}, !P {isa.output = "payload:Undef"},
        i8 {isa.output = "global:V"}, !Mode {isa.output = "global:Mode"})
    attributes {isa.encoding = "1100000000000000000000000000xxxx"} {
  %v = isa.cut @Load(%a) parameters [8] : (i4) -> i8
  %x = isa.arbitrary : i8
  %y = isa.arbitrary : i1
  %z = isa.arbitrary : !Mode
  %s = comb.xor %v, %x : i8
  isa.cut @Load(%a, %s) setter parameters [8] : (i4, i8) -> ()
  %pv, %pd = isa.cut @Pair(%y) : (i1) -> (i8, !D)
  %d0 = hw.struct_extract %pd["0"] : !D
  %w = comb.add %s, %pv, %d0 : i8
  %c0 = hw.constant 0 : i4
  %zero = comb.icmp eq %a, %c0 : i4
  cf.cond_br %zero, ^raise, ^check
^raise:
  %code = comb.extract %w from 0 : (i8) -> i3
  %p = hw.struct_create (%code, %h) : !P
  %ex = isa.enum.constant "Exception_Undef" : !OE
  cf.br ^exit(%ex, %p, %w : !OE, !P, i8)
^check:
  %c15 = hw.constant 15 : i4
  %never = comb.icmp ugt %a, %c15 : i4
  cf.cond_br %never, ^dead, ^done
^dead:
  isa.unreachable "infeasible path" UNR
^done:
  %poison = ub.poison : !P
  %ok = isa.enum.constant "Retired" : !OE
  cf.br ^exit(%ok, %poison, %w : !OE, !P, i8)
^exit(%o: !OE, %payload: !P, %out: i8):
  return %o, %payload, %out, %z : !OE, !P, i8, !Mode
}

// A root without an encoding takes no instruction, and elements of an array
// that another root accesses whole are elements of its field.
// CHECK-LABEL: def plain {E : Type} [Env E] (s : State) (e : E) : Result E :=
// CHECK: s.M (1#2)
// CHECK: x{{[0-9]+}} + s.V - (3#8)
// CHECK: M := (Isakit.update s.M (3#2) x{{[0-9]+}})
func.func @plain(%v: i8 {isa.input = "global:V"},
                 %m1: i8 {isa.input = "global:M[1]"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:M[3]"},
        i8 {isa.output = "global:V"}) {
  %one = hw.constant 1 : i8
  %n = comb.add %v, %one : i8
  %neg = hw.constant -3 : i8
  %w = comb.add %m1, %v, %neg : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %w, %n : !O, i8, i8
}

// A root may be named like a binder of the model, an array of two elements
// has a one-bit index, globals whose names collide get fields of their own,
// and a bounded integer written at a narrower width than it is read is sign
// extended to the width of its field.
// CHECK-LABEL: def e {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32) : Result E :=
// CHECK-DAG: s.Two (BitVec.ofBool x0)
// CHECK-DAG: Isakit.update s.Two (BitVec.ofBool x0)
// CHECK-DAG: P_1 := x{{[0-9]+}}
// CHECK-DAG: .signExtend 11
func.func @e(%i: i1 {isa.input = "encoding[0:0]"},
             %b: !hw.array<2xi8> {isa.input = "global:Two"},
             %p: i8 {isa.input = "global:_P"},
             %a1: i4 {isa.input = "global:Arr[1]",
                      isa.range = [#ap.int<0> : !ap.int, #ap.int<5> : !ap.int]})
    -> (!O {isa.output = "outcome"}, !hw.array<2xi8> {isa.output = "global:Two"},
        i8 {isa.output = "global:P"}, i4 {isa.output = "global:Wide"})
    attributes {isa.encoding = "1110000000000000000000000000000x"} {
  %x = hw.array_get %b[%i] : !hw.array<2xi8>, i1
  %y = comb.add %x, %p : i8
  %b2 = hw.array_inject %b[%i], %y : !hw.array<2xi8>, i1
  %c3 = hw.constant 3 : i4
  %w = comb.add %a1, %c3 : i4
  %r = isa.enum.constant "Retired" : !O
  return %r, %b2, %y, %w : !O, !hw.array<2xi8>, i8, i4
}

// CHECK-LABEL: def wide
func.func @wide(%w: i11 {isa.input = "global:Wide",
                         isa.range = [#ap.int<0> : !ap.int,
                                      #ap.int<1000> : !ap.int]})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:P"}) {
  %lo = comb.extract %w from 0 : (i11) -> i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %lo : !O, i8
}

// Names that are keywords keep a valid form with a suffix, a root may be
// named default, and an array operand of a cut is encoded at every index of
// its field in the checks.
// CHECK-LABEL: def default {E : Type}
// CHECK-DAG: show_1 := x{{[0-9]+}}
// CHECK-DAG: Env.have_set_8 e
func.func @default(%a: !hw.array<3xi8> {isa.input = "global:Three"},
                   %k: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:show[1]"}) {
  %v = isa.cut @Sum(%a) : (!hw.array<3xi8>) -> i8
  isa.cut @have(%k, %v) setter parameters [8] : (i4, i8) -> ()
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i8
}

// Fields of a global structure nest in structures of the state, and an
// array accessed per element with a known length is one field.
// CHECK-LABEL: def nest
// CHECK-DAG: s.Flags.N
// CHECK-DAG: s.Ctl.Sub.x
// CHECK-DAG: s.Rows (2#2)
// CHECK-DAG: Flags.N := x{{[0-9]+}}
// CHECK-DAG: Rows := (Isakit.update s.Rows (0#2) x{{[0-9]+}})
func.func @nest(%n: i1 {isa.input = "global:Flags.N"},
                %z: i1 {isa.input = "global:Flags.Z"},
                %x: i8 {isa.input = "global:Ctl.Sub.x"},
                %r2: i8 {isa.input = "global:Rows[2]", isa.length = 3 : i64})
    -> (!O {isa.output = "outcome"}, i1 {isa.output = "global:Flags.N"},
        i8 {isa.output = "global:Rows[0]", isa.length = 3 : i64}) {
  %f = comb.xor %n, %z : i1
  %v = comb.add %x, %r2 : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %f, %v : !O, i1, i8
}

// Parts of paths that are keywords give structures named without quotes.
// CHECK-LABEL: def kw
// CHECK-DAG: s.«at».x
// CHECK-DAG: s.Ctl.«end».y
func.func @kw(%x: i8 {isa.input = "global:at.x"},
              %y: i8 {isa.input = "global:Ctl.end.y"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:at.x"}) {
  %v = comb.add %x, %y : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i8
}

// A root that holds a fixed choice says so.
// CHECK: This model takes zero for an ARBITRARY integer without a range
// CHECK-NEXT: holds for that choice only. -/
// CHECK-NEXT: def fixedchoice
func.func @fixedchoice() -> (!O {isa.output = "outcome"},
                             i8 {isa.output = "global:V"})
    attributes {isa.fixed} {
  %c0 = hw.constant 0 : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %c0 : !O, i8
}

// A root with exclusions decodes only the words its condition admits.
func.func @excluded(%a: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i4 {isa.output = "global:Ex"})
    attributes {isa.encoding = "1101000000000000000000000000xxxx",
                isa.exclude = ["11010000000000000000000000001111"]} {
  %r = isa.enum.constant "Retired" : !O
  return %r, %a : !O, i4
}

// CHECK-LABEL: def step
// CHECK: if instr &&& 0xFFFE0000#32 == 0x60000000#32 then Ops.bits s e instr else
// CHECK: then Ops.e s e instr else
// CHECK: if instr &&& 0xFFFFFFF0#32 == 0xD0000000#32 && !(instr &&& 0xFFFFFFFF#32 == 0xD000000F#32) then Ops.excluded s e instr else
// CHECK-NOT: plain
// CHECK: { outcome := .Undecoded, state := s, env := e }
// CHECK: #guard
