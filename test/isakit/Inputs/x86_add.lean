namespace X64

/-- ADD r64, r64 with REX.W and the trap flag clear retires, writes the sum
of the registers of ModRM.rm and ModRM.reg to the first, and advances RIP by
3. -/
theorem add_spec {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 120)
    (w : enc.getLsbD 3 = true) (tf : s.RFLAGS.getLsbD 8 = false)
    (rep : s.Repeat_String_Operation = false)
    (msr : s.MSRLIST__In_Process = false) :
    let dst := BitVec.ofBool false ++ BitVec.ofBool (enc.getLsbD 0) ++
      enc.extractLsb' 16 3
    let src := BitVec.ofBool false ++ BitVec.ofBool (enc.getLsbD 2) ++
      enc.extractLsb' 19 3
    let r := ADD_GPRv_GPRv_01__REX s e enc
    r.outcome = .Retired ∧ r.state.GPR dst = s.GPR dst + s.GPR src ∧
      r.state.RIP = s.RIP + 3#64 := by
  have h0 : (enc.extractLsb' 0 4).getLsbD 3 = enc.getLsbD 3 := by bv_decide
  have h1 : (enc.extractLsb' 0 4).getLsbD 0 = enc.getLsbD 0 := by bv_decide
  have h2 : (enc.extractLsb' 0 4).getLsbD 2 = enc.getLsbD 2 := by bv_decide
  have h3 : (enc.extractLsb' 16 6).extractLsb' 0 3 = enc.extractLsb' 16 3 := by
    bv_decide
  have h4 : (enc.extractLsb' 16 6).extractLsb' 3 3 = enc.extractLsb' 19 3 := by
    bv_decide
  simp only [ADD_GPRv_GPRv_01__REX, h0, h1, h2, h3, h4, w, tf, rep, msr]
  simp
  bv_decide

end X64
