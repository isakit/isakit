namespace Long

open Isakit

/-- The program adds 0 to 39 to `x0`. -/
example :
    let s : State := { (default : State) with PC := 0x1000#64 }
    let r := run 0x1000#64 40 s (MemEnv.ofMemory fun _ => 0#8)
    r.outcome = .Retired ∧ r.state.R 0#5 = 780#64 := by
  decide +kernel

/-- No instruction is outside the program, and one it does not contain does not
decode. -/
example : fetch 0xa4#64 = none ∧ fetch (-4#64) = none ∧ fetch 0x2#64 = none := by
  decide +kernel

example (s : State) (e : MemEnv) :
    (step s e 0x9100a000#32).outcome = .Undecoded := by
  have h : step s e 0x9100a000#32 =
      { outcome := .Undecoded, state := s, env := e } := by
    isakit_decode
  rw [h]

/-- The lemmas of the program find the instruction at a symbolic base. -/
example (base : BitVec 64) (s : State) (e : MemEnv) (h_pc : s.PC = base + 36#64) :
    (run base 1 s e).state.R 0#5 = s.R 0#5 + 9#64 := by
  simp only [run, stepi, stepAdvance, isakit_exec, h_pc, w91002400]

/-- The code has no instruction after its 164 bytes. -/
example (base : BitVec 64) (s : State) (e : MemEnv) (h : 164#64 ≤ s.PC - base) :
    code base (s, e) = none :=
  code_none (by bv_omega)

end Long
