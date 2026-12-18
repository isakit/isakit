
namespace A64

/-- CLZ, 64-bit, between general registers, computes BitVec.clz. -/
theorem clz_spec {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32)
    (rd : enc.extractLsb' 0 5 ≠ 31#5) (rn : enc.extractLsb' 5 5 ≠ 31#5) :
    (CLZ_64_dp_1src s e enc).outcome = .Retired ∧
    (CLZ_64_dp_1src s e enc).state.R (enc.extractLsb' 0 5) =
      (s.R (enc.extractLsb' 5 5)).clz := by
  have hd : (enc.extractLsb' 0 10).extractLsb' 0 5 = enc.extractLsb' 0 5 := by
    bv_decide
  have hn : (enc.extractLsb' 0 10).extractLsb' 5 5 = enc.extractLsb' 5 5 := by
    bv_decide
  simp only [CLZ_64_dp_1src, hd, hn]
  simp [rd, rn]
  bv_decide

end A64
