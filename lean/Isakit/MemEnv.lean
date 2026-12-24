import Isakit.Attr
import Isakit.Memory

/-!
The environment from which a model answers the memory accesses and the choices
of a program. It holds a flat memory, the addresses that the program may read
and write, and the results of the choices that the specification leaves open. A
theorem about every environment holds for every result of a choice, and one that
proves `safe` shows that the program accesses only the addresses it may.
-/

namespace Isakit

structure MemEnv where
  mem : Memory
  /-- The addresses that the program may read. -/
  readable : BitVec 64 → Prop
  /-- The addresses that the program may write. -/
  writable : BitVec 64 → Prop
  /-- The results of the choices to come, in order. -/
  choices : Nat → Nat
  /-- Whether every access so far was to addresses that the program may
  access. -/
  safe : Prop

/-- The `n` bytes at `a` have a property. -/
def Covers (p : BitVec 64 → Prop) (a : BitVec 64) (n : Nat) : Prop :=
  ∀ i < n, p (a + BitVec.ofNat 64 i)

/-- A property of a range of bytes holds for each part of the range. -/
theorem Covers.part {p : BitVec 64 → Prop} {a b : BitVec 64} {n k : Nat}
    (h : Covers p b n) (hk : (a - b).toNat + k ≤ n) : Covers p a k := by
  intro i hi
  have := h ((a - b).toNat + i) (by omega)
  rwa [BitVec.ofNat_add, BitVec.ofNat_toNat, BitVec.setWidth_eq,
    ← BitVec.add_assoc, BitVec.add_comm b, BitVec.sub_add_cancel] at this

namespace MemEnv

/-- The environment of a memory whose every address the program may access, in
which every choice is zero, for running a model on concrete inputs. -/
def ofMemory (m : Memory) : MemEnv where
  mem := m
  readable _ := True
  writable _ := True
  choices _ := 0
  safe := True

/-- The environment after a read of the `w` bits at `a`. -/
def loaded (e : MemEnv) (a : BitVec 64) (w : Nat) : MemEnv :=
  { e with safe := e.safe ∧ Covers e.readable a (w / 8) }

/-- The environment after a write of the `w` bits of `v` at `a`. -/
def stored (e : MemEnv) (a : BitVec 64) (w : Nat) (v : BitVec w) : MemEnv :=
  { e with mem := e.mem.write a w v,
           safe := e.safe ∧ Covers e.writable a (w / 8) }

/-- The number that decides the next choice. -/
def choice (e : MemEnv) : Nat := e.choices 0

/-- The environment after a choice. -/
def chosen (e : MemEnv) : MemEnv :=
  { e with choices := fun i => e.choices (i + 1) }

attribute [isakit_exec] Nat.reduceAdd

section
variable (e : MemEnv) (a : BitVec 64) (w : Nat) (v : BitVec w)

@[isakit_exec] theorem choice_eq : e.choice = e.choices 0 := rfl

@[isakit_exec] theorem mem_loaded : (e.loaded a w).mem = e.mem := rfl
@[isakit_exec] theorem readable_loaded :
    (e.loaded a w).readable = e.readable := rfl
@[isakit_exec] theorem writable_loaded :
    (e.loaded a w).writable = e.writable := rfl
@[isakit_exec] theorem choices_loaded :
    (e.loaded a w).choices = e.choices := rfl
@[isakit_exec] theorem safe_loaded :
    (e.loaded a w).safe = (e.safe ∧ Covers e.readable a (w / 8)) := rfl

@[isakit_exec] theorem mem_stored :
    (e.stored a w v).mem = e.mem.write a w v := rfl
@[isakit_exec] theorem readable_stored :
    (e.stored a w v).readable = e.readable := rfl
@[isakit_exec] theorem writable_stored :
    (e.stored a w v).writable = e.writable := rfl
@[isakit_exec] theorem choices_stored :
    (e.stored a w v).choices = e.choices := rfl
@[isakit_exec] theorem safe_stored :
    (e.stored a w v).safe = (e.safe ∧ Covers e.writable a (w / 8)) := rfl

/-- A read of addresses that the program may read leaves the environment. -/
theorem loaded_of_covers {e : MemEnv} {a : BitVec 64} {w : Nat}
    (h : Covers e.readable a (w / 8)) : e.loaded a w = e := by
  simp only [loaded, h, and_true]

/-- A write of addresses that the program may write changes only the memory. -/
theorem stored_of_covers {e : MemEnv} {a : BitVec 64} {w : Nat} {v : BitVec w}
    (h : Covers e.writable a (w / 8)) :
    e.stored a w v = { e with mem := e.mem.write a w v } := by
  simp only [stored, h, and_true]

@[isakit_exec] theorem mem_chosen : e.chosen.mem = e.mem := rfl
@[isakit_exec] theorem readable_chosen : e.chosen.readable = e.readable := rfl
@[isakit_exec] theorem writable_chosen : e.chosen.writable = e.writable := rfl
@[isakit_exec] theorem choices_chosen (i : Nat) :
    e.chosen.choices i = e.choices (i + 1) := rfl
@[isakit_exec] theorem safe_chosen : e.chosen.safe = e.safe := rfl

/-! A choice commutes with an access, so that the choices are last. -/

@[isakit_effect] theorem loaded_chosen :
    e.chosen.loaded a w = (e.loaded a w).chosen := rfl
@[isakit_effect] theorem stored_chosen :
    e.chosen.stored a w v = (e.stored a w v).chosen := rfl

end

end MemEnv

end Isakit
