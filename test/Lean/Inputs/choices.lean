namespace Choices

open Isakit

example (s : State) (e : MemEnv) (x : BitVec 8) (k : Kind) (b : Bool) :
    ∃ choices, let r := choose s { e with choices := choices } 0#32
      r.state.X = x ∧ r.state.K = k ∧ r.state.B = b := by
  refine ⟨fun
    | 0 => x.toNat
    | 1 => match k with | .A => 0 | .B => 1 | .C => 2
    | _ => b.toNat, ?_⟩
  cases k <;> cases b <;> simp [choose, isakit_exec]

example (s : State) (e : MemEnv) (h : e.choices 2 = 0) :
    (choose s e 0#32).state.B = false := by
  simp [choose, isakit_exec, h]

end Choices
