import Isakit.Attr
import Std.Tactic.BVDecide

/-!
The carries and borrows of sums and differences of several words. The simp set
`isakit_effect` states the flags of instructions that add with a carry in these
terms, and the theorems about natural numbers join the words of a long sum.
-/

namespace Isakit

variable {n : Nat}

/-- A flag as a word. -/
abbrev ofFlag (n : Nat) (c : Bool) : BitVec n := (BitVec.ofBool c).setWidth n

/-- The carry of `x + y + c`. -/
def addCarry (x y : BitVec n) (c : Bool) : Bool :=
  decide (x + y < x) || (x + y == BitVec.allOnes n && c)

/-- The borrow of `x - y - b`. -/
def subBorrow (x y : BitVec n) (b : Bool) : Bool :=
  decide (x < y) || (x == y && b)

/-- Whether the signed sum `x + y + c` overflows. -/
def addOverflow (x y : BitVec n) (c : Bool) : Bool :=
  x.msb == y.msb && (x + y + ofFlag n c).msb != x.msb

/-- Whether the signed difference `x - y - b` overflows. -/
def subOverflow (x y : BitVec n) (b : Bool) : Bool :=
  x.msb != y.msb && (x - y - ofFlag n b).msb != x.msb

theorem addCarry_eq (x y : BitVec n) (c : Bool) :
    addCarry x y c = decide (2 ^ n ≤ x.toNat + y.toNat + c.toNat) := by
  have hx := x.isLt
  have hy := y.isLt
  have hp := Nat.two_pow_pos n
  rw [Bool.eq_iff_iff]
  simp only [addCarry, Bool.or_eq_true, Bool.and_eq_true, decide_eq_true_eq, beq_iff_eq,
    BitVec.lt_def, ← BitVec.toNat_inj, BitVec.toNat_add, BitVec.toNat_allOnes]
  rcases Nat.lt_or_ge (x.toNat + y.toNat) (2 ^ n) with h | h
  · rw [Nat.mod_eq_of_lt h]
    cases c <;> simp <;> omega
  · rw [Nat.mod_eq_sub_mod h, Nat.mod_eq_of_lt (by omega)]
    cases c <;> simp <;> omega

theorem subBorrow_eq (x y : BitVec n) (b : Bool) :
    subBorrow x y b = decide (x.toNat < y.toNat + b.toNat) := by
  rw [Bool.eq_iff_iff]
  simp only [subBorrow, Bool.or_eq_true, Bool.and_eq_true, decide_eq_true_eq, beq_iff_eq,
    BitVec.lt_def, ← BitVec.toNat_inj]
  cases b <;> simp <;> omega

/-- A sum with a carry. The word has the form that the effects of instructions
have. -/
theorem toNat_add_carry (x y z : BitVec n) (c : Bool) (h : z.toNat = c.toNat) :
    (x + (y + z)).toNat + 2 ^ n * (addCarry x y c).toNat = x.toNat + y.toNat + c.toNat := by
  have hx := x.isLt
  have hy := y.isLt
  have hc := c.toNat_le
  rw [addCarry_eq, BitVec.toNat_add, BitVec.toNat_add, h, Nat.add_mod_mod]
  by_cases h : 2 ^ n ≤ x.toNat + y.toNat + c.toNat
  · rw [Nat.mod_eq_sub_mod (by omega), Nat.mod_eq_of_lt (by omega)]
    simp only [h, decide_true, Bool.toNat_true]
    omega
  · rw [Nat.mod_eq_of_lt (by omega)]
    simp only [h, decide_false, Bool.toNat_false]
    omega

/-- A difference with a borrow. -/
theorem toNat_sub_borrow (x y z : BitVec n) (b : Bool) (h : z.toNat = b.toNat) :
    (x - (y + z)).toNat + y.toNat + b.toNat = x.toNat + 2 ^ n * (subBorrow x y b).toNat := by
  have hx := x.isLt
  have hy := y.isLt
  have hb := b.toNat_le
  have hp := Nat.two_pow_pos n
  rw [subBorrow_eq, BitVec.toNat_sub, BitVec.toNat_add, h]
  rcases Nat.lt_or_ge (y.toNat + b.toNat) (2 ^ n) with hs | hs
  · rw [Nat.mod_eq_of_lt hs]
    by_cases h : x.toNat < y.toNat + b.toNat
    · rw [Nat.mod_eq_of_lt (by omega)]
      simp only [h, decide_true, Bool.toNat_true]
      omega
    · rw [Nat.mod_eq_sub_mod (by omega), Nat.mod_eq_of_lt (by omega)]
      simp only [h, decide_false, Bool.toNat_false]
      omega
  · have e : y.toNat + b.toNat = 2 ^ n := by omega
    rw [e, Nat.mod_self, Nat.sub_zero, Nat.add_mod_left, Nat.mod_eq_of_lt hx]
    simp only [hx, decide_true, Bool.toNat_true]
    omega

theorem toNat_flag (k : Nat) (c : Bool) : (0#k ++ BitVec.ofBool c).toNat = c.toNat := by
  cases c <;> simp

/-- The first sum of a chain, whose carry is a comparison. -/
theorem toNat_add_lt (x y : BitVec n) :
    (x + y).toNat + 2 ^ n * (decide (x + y < x)).toNat = x.toNat + y.toNat := by
  have h := toNat_add_carry x y 0#n false (by simp)
  simpa [addCarry] using h

/-- The first difference of a chain, whose borrow is a comparison. -/
theorem toNat_sub_lt (x y : BitVec n) :
    (x - y).toNat + y.toNat = x.toNat + 2 ^ n * (decide (x < y)).toNat := by
  have h := toNat_sub_borrow x y 0#n false (by simp)
  simpa [subBorrow] using h

theorem addCarry_false (x y : BitVec n) : addCarry x y false = decide (x + y < x) := by
  simp [addCarry]

theorem subBorrow_false (x y : BitVec n) : subBorrow x y false = decide (x < y) := by
  simp [subBorrow]

/-! The sum and the difference of two long values, whose high and low parts are sums
and differences with a carry. The parts may be long themselves, so the lemmas apply
once for each word. -/

variable {m : Nat}

/-- An append as a natural number. -/
theorem toNat_append' (x : BitVec m) (y : BitVec n) :
    (x ++ y).toNat = x.toNat * 2 ^ n + y.toNat := by
  rw [BitVec.toNat_append, ← Nat.shiftLeft_add_eq_or_of_lt y.isLt, Nat.shiftLeft_eq]

/-- An append whose width simp does not use to find a lemma, since that of long
values is a sum of literals. -/
local notation:65 x:65 " ++ᵥ " y:66 =>
  @HAppend.hAppend (BitVec _) (BitVec _) (BitVec (no_index _)) _ x y

/-- The carry of a sum of long values is that of the high parts with the carry of
the low parts. -/
theorem addCarry_append (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (c : Bool) :
    addCarry (x₁ ++ᵥ x₀) (y₁ ++ᵥ y₀) c = addCarry x₁ y₁ (addCarry x₀ y₀ c) := by
  have hx := x₀.isLt
  have hy := y₀.isLt
  have hc := c.toNat_le
  have hp := Nat.two_pow_pos n
  rw [addCarry_eq, addCarry_eq, addCarry_eq, toNat_append', toNat_append', Nat.pow_add, decide_eq_decide]
  generalize 2 ^ m = M
  generalize x₁.toNat = a, y₁.toNat = b, 2 ^ n = N, x₀.toNat = p, y₀.toNat = q, c.toNat = d at *
  have e : a * N + p + (b * N + q) + d = (a + b) * N + (p + q + d) := by
    rw [Nat.add_mul]; omega
  rw [e]
  by_cases h : N ≤ p + q + d
  · simp only [h, decide_true, Bool.toNat_true]
    constructor <;> intro h'
    · have : M * N < (a + b + 2) * N := by rw [Nat.add_mul (a + b)]; omega
      have := Nat.lt_of_mul_lt_mul_right this
      omega
    · have := Nat.mul_le_mul_right N h'
      rw [Nat.add_mul (a + b), Nat.one_mul] at this
      omega
  · simp only [h, decide_false, Bool.toNat_false, Nat.add_zero]
    constructor <;> intro h'
    · have : M * N < (a + b + 1) * N := by rw [Nat.add_mul (a + b)]; omega
      have := Nat.lt_of_mul_lt_mul_right this
      omega
    · have := Nat.mul_le_mul_right N h'
      omega

theorem subBorrow_append (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (b : Bool) :
    subBorrow (x₁ ++ᵥ x₀) (y₁ ++ᵥ y₀) b = subBorrow x₁ y₁ (subBorrow x₀ y₀ b) := by
  have hx := x₀.isLt
  have hy := y₀.isLt
  have hc := b.toNat_le
  rw [subBorrow_eq, subBorrow_eq, subBorrow_eq, toNat_append', toNat_append', decide_eq_decide]
  generalize x₁.toNat = a, y₁.toNat = b', 2 ^ n = N, x₀.toNat = p, y₀.toNat = q, b.toNat = d at *
  by_cases h : p < q + d
  · simp only [h, decide_true, Bool.toNat_true]
    constructor <;> intro h'
    · have : a * N < (b' + 1) * N := by rw [Nat.add_mul]; omega
      exact Nat.lt_of_mul_lt_mul_right this
    · have := Nat.mul_le_mul_right N (Nat.le_of_lt_succ h')
      omega
  · simp only [h, decide_false, Bool.toNat_false, Nat.add_zero]
    constructor <;> intro h'
    · have : a * N < b' * N := by omega
      exact Nat.lt_of_mul_lt_mul_right this
    · have := Nat.mul_le_mul_right N (Nat.succ_le_of_lt h')
      rw [Nat.succ_mul] at this
      omega

/-- A sum of long values in parts. The words `z`, `z₀`, and `z₁` hold the flag that
each sum adds. -/
theorem add_append_carry (x₁ y₁ z₁ : BitVec m) (x₀ y₀ z₀ : BitVec n)
    (z : BitVec (m + n)) (c : Bool)
    (h : z.toNat = c.toNat) (h₀ : z₀.toNat = c.toNat) (h₁ : z₁.toNat = (addCarry x₀ y₀ c).toNat) :
    (x₁ ++ x₀) + ((y₁ ++ y₀) + z) = (x₁ + (y₁ + z₁)) ++ (x₀ + (y₀ + z₀)) := by
  have e := toNat_add_carry (x₁ ++ x₀) (y₁ ++ y₀) z c h
  have e₀ := toNat_add_carry x₀ y₀ z₀ c h₀
  have e₁ := toNat_add_carry x₁ y₁ z₁ _ h₁
  rw [addCarry_append, toNat_append', toNat_append', Nat.pow_add] at e
  apply BitVec.eq_of_toNat_eq
  rw [toNat_append']
  generalize ((x₁ ++ x₀) + ((y₁ ++ y₀) + z)).toNat = r at *
  generalize (x₁ + (y₁ + z₁)).toNat = r₁ at *
  generalize (x₀ + (y₀ + z₀)).toNat = r₀ at *
  generalize (addCarry x₁ y₁ (addCarry x₀ y₀ c)).toNat = d at *
  generalize (addCarry x₀ y₀ c).toNat = d₀ at *
  have e' := congrArg (· * 2 ^ n) e₁
  simp only [Nat.add_mul] at e'
  have : 2 ^ m * d * 2 ^ n = 2 ^ m * 2 ^ n * d := by ac_rfl
  have : d₀ * 2 ^ n = 2 ^ n * d₀ := Nat.mul_comm ..
  omega

theorem sub_append_borrow (x₁ y₁ z₁ : BitVec m) (x₀ y₀ z₀ : BitVec n)
    (z : BitVec (m + n)) (b : Bool)
    (h : z.toNat = b.toNat) (h₀ : z₀.toNat = b.toNat) (h₁ : z₁.toNat = (subBorrow x₀ y₀ b).toNat) :
    (x₁ ++ x₀) - ((y₁ ++ y₀) + z) = (x₁ - (y₁ + z₁)) ++ (x₀ - (y₀ + z₀)) := by
  have e := toNat_sub_borrow (x₁ ++ x₀) (y₁ ++ y₀) z b h
  have e₀ := toNat_sub_borrow x₀ y₀ z₀ b h₀
  have e₁ := toNat_sub_borrow x₁ y₁ z₁ _ h₁
  rw [subBorrow_append, toNat_append', toNat_append', Nat.pow_add] at e
  apply BitVec.eq_of_toNat_eq
  rw [toNat_append']
  generalize ((x₁ ++ x₀) - ((y₁ ++ y₀) + z)).toNat = r at *
  generalize (x₁ - (y₁ + z₁)).toNat = r₁ at *
  generalize (x₀ - (y₀ + z₀)).toNat = r₀ at *
  generalize (subBorrow x₁ y₁ (subBorrow x₀ y₀ b)).toNat = d at *
  generalize (subBorrow x₀ y₀ b).toNat = d₀ at *
  have e' := congrArg (· * 2 ^ n) e₁
  simp only [Nat.add_mul] at e'
  have : 2 ^ m * d * 2 ^ n = 2 ^ m * 2 ^ n * d := by ac_rfl
  have : d₀ * 2 ^ n = 2 ^ n * d₀ := Nat.mul_comm ..
  omega

theorem toNat_ofFlag (w : Nat) (h : 0 < w) (c : Bool) : (ofFlag w c).toNat = c.toNat := by
  have : 2 ≤ 2 ^ w := Nat.pow_le_pow_right (n := 2) (by decide) h
  cases c <;> simp [ofFlag] <;> omega

theorem ofFlag_succ (k : Nat) (c : Bool) :
    ofFlag (k + 1) c = (0#k ++ BitVec.ofBool c : BitVec (k + 1)) := by
  apply BitVec.eq_of_toNat_eq
  rw [toNat_ofFlag _ (by omega), toNat_flag]

theorem add_words (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (hm : 0 < m) :
    @HAdd.hAdd (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _
      (x₁ ++ᵥ x₀) (y₁ ++ᵥ y₀) =
      (x₁ + (y₁ + ofFlag m (addCarry x₀ y₀ false))) ++ (x₀ + y₀) := by
  have h := add_append_carry x₁ y₁ (ofFlag m (addCarry x₀ y₀ false)) x₀ y₀ (0#n) (0#(m + n))
    false (by simp) (by simp) (toNat_ofFlag _ hm _)
  simpa only [BitVec.add_zero] using h

theorem add_words_carry (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (c : Bool) (hm : 0 < m)
    (hn : 0 < n) : @HAdd.hAdd (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _
      (x₁ ++ᵥ x₀) (@HAdd.hAdd (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _ (y₁ ++ᵥ y₀)
        (ofFlag (no_index (m + n)) c)) =
      (x₁ + (y₁ + ofFlag m (addCarry x₀ y₀ c))) ++ (x₀ + (y₀ + ofFlag n c)) :=
  add_append_carry x₁ y₁ _ x₀ y₀ _ _ c (toNat_ofFlag _ (by omega) _) (toNat_ofFlag _ hn _)
    (toNat_ofFlag _ hm _)

theorem sub_words (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (hm : 0 < m) :
    @HSub.hSub (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _
      (x₁ ++ᵥ x₀) (y₁ ++ᵥ y₀) =
      (x₁ - (y₁ + ofFlag m (subBorrow x₀ y₀ false))) ++ (x₀ - y₀) := by
  have h := sub_append_borrow x₁ y₁ (ofFlag m (subBorrow x₀ y₀ false)) x₀ y₀ (0#n) (0#(m + n))
    false (by simp) (by simp) (toNat_ofFlag _ hm _)
  simpa only [BitVec.add_zero] using h

theorem sub_words_borrow (x₁ y₁ : BitVec m) (x₀ y₀ : BitVec n) (b : Bool) (hm : 0 < m)
    (hn : 0 < n) : @HSub.hSub (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _
      (x₁ ++ᵥ x₀) (@HAdd.hAdd (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) (BitVec (no_index (m + n))) _ (y₁ ++ᵥ y₀)
        (ofFlag (no_index (m + n)) b)) =
      (x₁ - (y₁ + ofFlag m (subBorrow x₀ y₀ b))) ++ (x₀ - (y₀ + ofFlag n b)) :=
  sub_append_borrow x₁ y₁ _ x₀ y₀ _ _ b (toNat_ofFlag _ (by omega) _) (toNat_ofFlag _ hn _)
    (toNat_ofFlag _ hm _)

/-- Writes sums and differences of appends of words, and their carries, as the
effects of the instructions that compute them word by word. -/
macro "isakit_words" : tactic => `(tactic| (
  simp only [add_words, add_words_carry, sub_words, sub_words_borrow, ↓addCarry_append,
    ↓subBorrow_append, addCarry_false, subBorrow_false, Nat.reduceAdd, Nat.reduceLT,
    Bool.not_not]
  -- The width of a part may be that of a word until the part is divided.
  try simp only [ofFlag_succ 63, ofFlag_succ 31, Nat.reduceAdd]))

end Isakit
