
namespace A64

/-- ADD (immediate), 64-bit, unshifted, between general registers. -/
theorem add_imm_spec {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32)
    (sf : enc.getLsbD 31 = true) (sh : enc.getLsbD 22 = false)
    (rd : enc.extractLsb' 0 5 ≠ 31#5) (rn : enc.extractLsb' 5 5 ≠ 31#5) :
    (add_imm s e enc).outcome = .Retired ∧
    (add_imm s e enc).state.R (enc.extractLsb' 0 5) =
      s.R (enc.extractLsb' 5 5) + (enc.extractLsb' 10 12).setWidth 64 := by
  have hd : (enc.extractLsb' 0 23).extractLsb' 0 5 = enc.extractLsb' 0 5 := by
    bv_decide
  have hn : (enc.extractLsb' 0 23).extractLsb' 5 5 = enc.extractLsb' 5 5 := by
    bv_decide
  have hs : (enc.extractLsb' 0 23).getLsbD 22 = enc.getLsbD 22 := by
    bv_decide
  simp only [add_imm, hd, hn, hs, sf, sh]
  simp [rd, rn]
  bv_decide

end A64
