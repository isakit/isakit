import Isakit

/-!
The command `isakit_effects` on a model of four instructions, and the lemmas about
comparisons that the effects use.
-/

open Isakit

namespace ModelState

structure State where
  PC : BitVec 64
  R : BitVec 5 → BitVec 64

end ModelState

namespace Model

open ModelState

inductive Outcome where
  | Retired
  | Fault

class Env (E : Type) where
  st : E → BitVec 64 → BitVec 8 → E

structure Result (E : Type) where
  outcome : Outcome
  state : State
  env : E

instance memoryEnv : Env MemEnv where
  st m a v := m.stored a 8 v

/-- The outcome of a store to register `i + 2` when bit `i` of `x1` is set, which
faults when the address is not aligned, followed by `o`. -/
@[isakit_effect] def store (s : State) (i : Nat) (r : BitVec 5) (o : Outcome) : Outcome :=
  if (s.R 1#5).getLsbD i = true then
    if (s.R r).extractLsb' 0 3 = 0#3 then o else .Fault
  else o

variable {E : Type} [Env E]

def w1 (s : State) (e : E) (_ : BitVec 32) : Result E :=
  ⟨store s 0 2#5 (store s 1 3#5 (store s 2 4#5 (store s 3 5#5 (store s 4 6#5 .Retired)))),
    s, e⟩

def w2 (s : State) (e : E) (_ : BitVec 32) : Result E :=
  ⟨store s 0 2#5 .Retired, s, if (s.R 1#5).getLsbD 0 = true then Env.st e (s.R 2#5) 0#8 else e⟩

def w3 (s : State) (e : E) (_ : BitVec 32) : Result E :=
  ⟨if s.R 7#5 = 0#64 then .Retired else .Fault, s, e⟩

def w4 (s : State) (e : E) (_ : BitVec 32) : Result E := ⟨.Fault, s, e⟩

def step (s : State) (e : E) (instr : BitVec 32) : Result E :=
  if instr = 1#32 then w1 s e instr else if instr = 2#32 then w2 s e instr
  else if instr = 3#32 then w3 s e instr else w4 s e instr

@[isakit_exec] theorem step_1 {E : Type} [Env E] (s : State) (e : E) :
    step s e 1#32 = w1 s e 1#32 := rfl
@[isakit_exec] theorem step_2 {E : Type} [Env E] (s : State) (e : E) :
    step s e 2#32 = w2 s e 2#32 := rfl
@[isakit_exec] theorem step_3 {E : Type} [Env E] (s : State) (e : E) :
    step s e 3#32 = w3 s e 3#32 := rfl
@[isakit_exec] theorem step_4 {E : Type} [Env E] (s : State) (e : E) :
    step s e 4#32 = w4 s e 4#32 := rfl

end Model

isakit_effects Model
#check Model.effect_2
#check Model.effect_3

/-! Unsigned comparisons that a specification makes in more bits. -/

example (x y : BitVec 64) : (0#1 ++ x).slt (0#1 ++ y) = !decide (y ≤ x) := by
  simp only [isakit_effect]
example (x : BitVec 64) : (0#1 ++ x).sle 5#65 = decide (x ≤ 5#64) := by
  simp only [isakit_effect]
example (x y : BitVec 64) (P : Prop) (h : x < y) : (if x = y then P else True) := by
  isakit_simp

/-! The words of a long sum and difference, whose flags `adc` and `sbb` compute. -/

example (x₂ x₁ x₀ y₂ y₁ y₀ : BitVec 32) :
    (x₂ ++ x₁ ++ x₀) + (y₂ ++ y₁ ++ y₀) =
      (x₂ + (y₂ + (0#31 ++ BitVec.ofBool (addCarry x₁ y₁ (decide (x₀ + y₀ < x₀)))))) ++
        (x₁ + (y₁ + (0#31 ++ BitVec.ofBool (decide (x₀ + y₀ < x₀))))) ++ (x₀ + y₀) := by
  isakit_words
example (x₁ x₀ y₁ y₀ : BitVec 64) (b : Bool) :
    subBorrow (x₁ ++ x₀) (y₁ ++ y₀) b = subBorrow x₁ y₁ (subBorrow x₀ y₀ b) := by
  isakit_words
example (x y : BitVec 64) (c : Bool) :
    (x + (y + (0#63 ++ BitVec.ofBool c))).toNat + 2 ^ 64 * (addCarry x y c).toNat =
      x.toNat + y.toNat + c.toNat :=
  toNat_add_carry x y _ c (toNat_flag 63 c)

/-! Shifts, and a wide sum that a specification truncates. -/

example (x : BitVec 64) : x.extractLsb' 0 61 ++ 0#3 = x <<< 3 := by
  simp only [isakit_effect]
example (x : BitVec 64) : 0#3 ++ x.extractLsb' 3 61 = x >>> 3 := by
  simp only [isakit_effect]
example (x : BitVec 64) : x.extractLsb' 0 51 ++ x.extractLsb' 51 13 = x.rotateLeft 13 := by
  simp only [isakit_effect]
example (x y : BitVec 32) :
    ((0#2 ++ x : BitVec 34) + (0#2 ++ y : BitVec 34)).extractLsb' 0 32 = x + y := by
  simp only [isakit_effect]

/-! A write of an element after writes of others replaces its earlier write. -/

example (f : BitVec 5 → BitVec 64) (a b c d : BitVec 64) :
    update (update (update (update f 1#5 a) 2#5 b) 3#5 c) 1#5 d =
      update (update (update f 2#5 b) 3#5 c) 1#5 d := by
  simp only [isakit_effect]
