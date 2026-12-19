// The parity of a bitvector, which the canonicalizer forms from the exclusive
// or of all its bits, has a C form, a Lean form, and an SMT-LIB form, and the
// checks compare the models with the interpreter on random inputs.
// REQUIRES: c-compiler, lean, z3
// RUN: rm -rf %t && mkdir -p %t
// RUN: isakit-c %s -o %t/parity.c --checks 200
// RUN: FileCheck %s --check-prefix=C < %t/parity.c
// RUN: %cc -O1 %t/parity.c %t/parity-checks.c -o %t/checks
// RUN: %t/checks | FileCheck %s --check-prefix=RESULT
// RUN: isakit-lean %s --namespace Parity --tests 30 -o %t/parity.lean
// RUN: cd %isakit_lean && %lean %t/parity.lean
// RUN: isakit-smt %s --root parity -o %t/parity.smt2
// RUN: echo "(check-sat)" > %t/sat.smt2
// RUN: cat %t/parity.smt2 %t/sat.smt2 | %z3 -in | FileCheck %s --check-prefix=SAT

// The parity of 100 bits folds its chunks of 64 bits.
// C: __builtin_parityll((unsigned long long)(
// C: __builtin_parityll((unsigned long long)({{.*}}) ^ (unsigned long long)(({{.*}} >> 64)))
// RESULT: 200 of 200 checks passed
// SAT: sat

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @parity(%a: i8 {isa.input = "encoding[7:0]"},
                  %b: i100 {isa.input = "global:Wide"})
    -> (!O {isa.output = "outcome"}, i1 {isa.output = "global:Byte"},
        i1 {isa.output = "global:WideParity"})
    attributes {isa.encoding = "000000000000000000000000xxxxxxxx"} {
  %p = comb.parity %a : i8
  %q = comb.parity %b : i100
  %o = isa.enum.constant "Retired" : !O
  return %o, %p, %q : !O, i1, i1
}
