
namespace RV

/-- ADDI with rd a0 and rs1 a1 retires, writes a1 plus the sign-extended
immediate to a0, and advances the PC by 4. -/
theorem addi_spec {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32)
    (rd : enc.extractLsb' 7 5 = 10#5) (rs1 : enc.extractLsb' 15 5 = 11#5) :
    (ADDI s e enc).outcome = .Retired ∧
    (ADDI s e enc).state.x10 = s.x11 + (enc.extractLsb' 20 12).signExtend 64 ∧
    (ADDI s e enc).state.PC = s.PC + 4#64 := by
  have hn : (enc.extractLsb' 15 17).extractLsb' 0 5 = 11#5 := by bv_decide
  simp only [ADDI, rd, hn]
  simp
  bv_decide

end RV
