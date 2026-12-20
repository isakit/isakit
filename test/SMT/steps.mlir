// The step relation of a module of several roots decodes the instruction of
// each step, advances the PC past an instruction that retires without
// branching, retires a NOP that ends early, and keeps the state after a step
// that does not retire. semantics.test checks these relations with Z3,
// including two relations with different prefixes in one solver context.
// RUN: isakit-smt %s --steps 4 --flat-memory -o %t.flat.smt2
// RUN: FileCheck %s --check-prefix=FLAT < %t.flat.smt2
// RUN: not grep declare-fun %t.flat.smt2
// RUN: isakit-smt %s --steps 2 | FileCheck %s --check-prefix=CUTS
// RUN: isakit-smt %s | FileCheck %s --check-prefix=ONE
// RUN: not isakit-smt %s --steps 0 2>&1 | FileCheck %s --check-prefix=ZERO
// RUN: not isakit-smt %s --root adda --steps 2 2>&1 \
// RUN:   | FileCheck %s --check-prefix=ROOT
// RUN: isakit-smt %s --steps 2 --prefix a. | FileCheck %s \
// RUN:   --check-prefix=PREFIX --implicit-check-not="(declare-const s" \
// RUN:   --implicit-check-not="(define-fun Outcome" \
// RUN:   --implicit-check-not=set-logic
// RUN: not isakit-smt %s --prefix 1x 2>&1 \
// RUN:   | FileCheck %s --check-prefix=BAD-PREFIX
// RUN: isakit-smt %S/Inputs/pc32.mlir --steps 2 \
// RUN:   | FileCheck %s --check-prefix=PC32
// RUN: not isakit-smt %S/Inputs/no-outcome.mlir --steps 2 2>&1 \
// RUN:   | FileCheck %s --check-prefix=NO-OUTCOME
// RUN: isakit-smt %S/Inputs/no-advance.mlir --steps 2 -o %t.no-advance.smt2 \
// RUN:   2>&1 | FileCheck %s --check-prefix=NO-ADVANCE
// RUN: isakit-smt %S/Inputs/odd-memory.mlir --steps 2 --flat-memory \
// RUN:   -o %t.odd-memory.smt2 2>&1 | FileCheck %s --check-prefix=ODD-MEMORY

// FLAT: ; isakit model of 6 roots over 4 steps
// FLAT-NEXT: (set-logic QF_ABV)
// FLAT-NEXT: (define-fun Outcome.Exception_EndOfInstructionException () (_ BitVec 2) #b00)
// FLAT-NEXT: (define-fun Outcome.Exception_Undef () (_ BitVec 2) #b01)
// FLAT-NEXT: (define-fun Outcome.Retired () (_ BitVec 2) #b10)
// FLAT-NEXT: (define-fun Outcome.Undecoded () (_ BitVec 2) #b11)
// FLAT-DAG: (declare-const e0 (Array (_ BitVec 64) (_ BitVec 8)))
// FLAT-DAG: (declare-const enc3 (_ BitVec 32))
// FLAT-DAG: (declare-const s4.PC (_ BitVec 64))
// FLAT-DAG: (declare-const outcome4 (_ BitVec 2))
// FLAT-DAG: (declare-const payload4.Undef.code (_ BitVec 8))

// CUTS: (set-logic QF_UFBV)
// CUTS-DAG: (declare-sort Env 0)
// CUTS-DAG: (declare-fun cut.Mem_set_64.env (Env (_ BitVec 64) (_ BitVec 64) (_ BitVec 1)) Env)
// CUTS-DAG: (declare-fun cut.Mem_64 (Env (_ BitVec 64) (_ BitVec 1)) (_ BitVec 64))
// CUTS-DAG: (declare-const e2 Env)

// ONE: ; isakit model of 6 roots over 1 step
// ONE-NOT: enc1

// ZERO: smt error: the relation needs at least one step
// ROOT: smt error: a relation of one root has one step and no program

// A prefix starts every symbol that the relation declares or defines, and
// the relation sets no logic.
// PREFIX: (define-fun a.Outcome.Retired () (_ BitVec 2) #b10)
// PREFIX: (declare-sort a.Env 0)
// PREFIX-DAG: (declare-const a.s0.PC (_ BitVec 64))
// PREFIX-DAG: (declare-const a.enc1 (_ BitVec 32))
// PREFIX-DAG: (declare-const a.e2 a.Env)
// PREFIX-DAG: (declare-const a.outcome2 (_ BitVec 2))
// PREFIX-DAG: (declare-const a.payload2.Undef.code (_ BitVec 8))
// PREFIX-DAG: (declare-fun a.cut.Mem_64 (a.Env (_ BitVec 64) (_ BitVec 1)) (_ BitVec 64))

// BAD-PREFIX: smt error: the prefix 1x is not the start of a simple symbol

// The step adds 4 to the PC at its width.
// PC32: (bvadd s1.PC #x00000004)

// NO-OUTCOME: smt error: the root inc has no outcome, which a step relation needs
// NO-ADVANCE: smt warning: the steps do not advance the PC, since the root jump writes the PC and the state has no Branchtypetaken
// ODD-MEMORY: smt warning: the cut Mem has a signature of no known memory access, so it leaves the flat memory unchanged

!O = !isa.enum<"Outcome", ["Retired"]>
!OU = !isa.enum<"Outcome", ["Exception_Undef"]>
!ON = !isa.enum<"Outcome", ["Exception_EndOfInstructionException"]>
!B = !isa.enum<"BranchType", ["BranchType_DIR", "BranchType_UNKNOWN"]>
!R = !isa.enum<"EndOfInstructionReason",
               ["EndOfInstructionReason_Exception",
                "EndOfInstructionReason_Retired"]>
!E = !hw.struct<reason: !R>
!U = !hw.struct<code: i8>
!D = !hw.struct<write: i1>

func.func @adda(%imm: i8 {isa.input = "encoding[7:0]"},
                %a: i64 {isa.input = "global:A"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:A"})
    attributes {isa.encoding = "00000001xxxxxxxxxxxxxxxxxxxxxxxx"} {
  %wide = arith.extui %imm : i8 to i64
  %sum = comb.add %a, %wide : i64
  %r = isa.enum.constant "Retired" : !O
  return %r, %sum : !O, i64
}

func.func @br(%imm: i8 {isa.input = "encoding[7:0]"},
              %pc: i64 {isa.input = "global:PC"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:PC"},
        !B {isa.output = "global:Branchtypetaken"})
    attributes {isa.encoding = "00000010xxxxxxxxxxxxxxxxxxxxxxxx"} {
  %wide = arith.extsi %imm : i8 to i64
  %c2 = hw.constant 2 : i64
  %offset = comb.shl %wide, %c2 : i64
  %target = comb.add %pc, %offset : i64
  %dir = isa.enum.constant "BranchType_DIR" : !B
  %r = isa.enum.constant "Retired" : !O
  return %r, %target, %dir : !O, i64, !B
}

func.func @sta(%a: i64 {isa.input = "global:A"},
               %b: i64 {isa.input = "global:B"})
    -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "00000011000000000000000000000000"} {
  %t = hw.constant 1 : i1
  %d = hw.struct_create (%t) : !D
  isa.cut @Mem(%a, %b, %d) setter parameters [64] : (i64, i64, !D) -> ()
  %r = isa.enum.constant "Retired" : !O
  return %r : !O
}

func.func @lda(%b: i64 {isa.input = "global:B"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:A"})
    attributes {isa.encoding = "00000100000000000000000000000000"} {
  %f = hw.constant 0 : i1
  %d = hw.struct_create (%f) : !D
  %v = isa.cut @Mem(%b, %d) parameters [64] : (i64, !D) -> i64
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i64
}

func.func @udf(%imm: i8 {isa.input = "encoding[7:0]"})
    -> (!OU {isa.output = "outcome"}, !U {isa.output = "payload:Undef"})
    attributes {isa.encoding = "00000101xxxxxxxxxxxxxxxxxxxxxxxx"} {
  %p = hw.struct_create (%imm) : !U
  %o = isa.enum.constant "Exception_Undef" : !OU
  return %o, %p : !OU, !U
}

func.func @nop()
    -> (!ON {isa.output = "outcome"},
        !E {isa.output = "payload:EndOfInstructionException"})
    attributes {isa.encoding = "00000110000000000000000000000000"} {
  %reason = isa.enum.constant "EndOfInstructionReason_Retired" : !R
  %p = hw.struct_create (%reason) : !E
  %o = isa.enum.constant "Exception_EndOfInstructionException" : !ON
  return %o, %p : !ON, !E
}
