import Std.Tactic.BVDecide

/-!
A flat, byte-addressed memory with little-endian accesses, from which a model
answers the memory cuts of a program. Accesses take their width in bits, so
that the values read and written have literal widths, and the lemmas about
them assume widths that are multiples of 8.
-/

namespace Isakit

/-- Memory as a function from 64-bit addresses to bytes. -/
abbrev Memory := BitVec 64 → BitVec 8

namespace Memory

/-- The `n` bytes at `a`, with the byte at `a` least significant. -/
def bytes (m : Memory) (a : BitVec 64) : (n : Nat) → BitVec (8 * n)
  | 0 => 0#0
  | n + 1 => bytes m (a + 1#64) n ++ m a

/-- The `w` bits at `a`, with the byte at `a` least significant. -/
def read (m : Memory) (a : BitVec 64) (w : Nat) : BitVec w :=
  (m.bytes a (w / 8)).setWidth w

/-- The memory with the `w` bits of `v` at `a`, the least significant byte of
`v` at `a`. -/
def write (m : Memory) (a : BitVec 64) (w : Nat) (v : BitVec w) : Memory :=
  fun x => if (x - a).toNat < w / 8 then v.extractLsb' (8 * (x - a).toNat) 8
    else m x

theorem ofNat_add_ofNat (a : BitVec 64) (i j : Nat) :
    a + BitVec.ofNat 64 i + BitVec.ofNat 64 j =
      a + BitVec.ofNat 64 (i + j) := by
  rw [BitVec.add_assoc]
  congr 1
  apply BitVec.eq_of_toNat_eq
  simp only [BitVec.toNat_add, BitVec.toNat_ofNat, Nat.add_mod_mod,
    Nat.mod_add_mod]

theorem getLsbD_bytes (m : Memory) (a : BitVec 64) (n j : Nat) :
    (m.bytes a n).getLsbD j =
      (decide (j < 8 * n) &&
        (m (a + BitVec.ofNat 64 (j / 8))).getLsbD (j % 8)) := by
  induction n generalizing a j with
  | zero => simp [bytes]
  | succ n ih =>
    simp only [bytes, BitVec.getLsbD_append]
    by_cases h : j < 8
    · have h8 : j / 8 = 0 := by omega
      have hmod : j % 8 = j := by omega
      simp [h, h8, hmod]
      omega
    · have hj : (j - 8) / 8 = j / 8 - 1 := by omega
      have hm : (j - 8) % 8 = j % 8 := by omega
      have ha : a + 1#64 + BitVec.ofNat 64 (j / 8 - 1) =
          a + BitVec.ofNat 64 (j / 8) := by
        rw [show (1#64) = BitVec.ofNat 64 1 from rfl, ofNat_add_ofNat]
        congr 2
        omega
      simp only [h, ite_false, ih, hj, hm, ha]
      congr 1
      simp only [decide_eq_decide]
      omega

theorem getLsbD_read (m : Memory) (a : BitVec 64) (w j : Nat) :
    (m.read a w).getLsbD j =
      (decide (j < 8 * (w / 8)) &&
        (m (a + BitVec.ofNat 64 (j / 8))).getLsbD (j % 8)) := by
  simp only [read, BitVec.getLsbD_setWidth, getLsbD_bytes]
  by_cases h : j < 8 * (w / 8)
  · simp [h, show j < w by omega]
  · simp [h]

theorem write_apply_of_lt {m : Memory} {a x : BitVec 64} {w : Nat}
    {v : BitVec w} (h : (x - a).toNat < w / 8) :
    m.write a w v x = v.extractLsb' (8 * (x - a).toNat) 8 := by
  simp only [write]
  rw [ite_eq_left h]

/-- A write leaves the bytes it does not cover. -/
theorem write_apply_of_le {m : Memory} {a x : BitVec 64} {w : Nat}
    {v : BitVec w} (h : w / 8 ≤ (x - a).toNat) : m.write a w v x = m x := by
  simp only [write]
  rw [ite_eq_right (by omega)]

/-- Reading `w` bits depends only on the bytes they cover. -/
theorem read_congr {m m' : Memory} {a : BitVec 64} {w : Nat}
    (h : ∀ i < w / 8,
      m' (a + BitVec.ofNat 64 i) = m (a + BitVec.ofNat 64 i)) :
    m'.read a w = m.read a w := by
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  simp only [getLsbD_read]
  by_cases hw : j < 8 * (w / 8)
  · rw [h _ (by omega)]
  · simp [hw]

theorem read_write_same (m : Memory) (a : BitVec 64) (w : Nat) (v : BitVec w)
    (h8 : w % 8 = 0) (h : w ≤ 8 * 2 ^ 64) :
    (m.write a w v).read a w = v := by
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  have hd : ((a + BitVec.ofNat 64 (j / 8)) - a).toNat = j / 8 := by
    rw [BitVec.add_comm, BitVec.add_sub_cancel]
    simp only [BitVec.toNat_ofNat]
    omega
  simp only [getLsbD_read, show j < 8 * (w / 8) by omega, decide_true,
    Bool.true_and]
  rw [write_apply_of_lt (by omega), hd, BitVec.getLsbD_extractLsb']
  simp only [show j % 8 < 8 by omega, decide_true, Bool.true_and]
  congr 1
  omega

/-- Reading bits that a write does not cover. The `w` bits at `a` and the `k`
bits at `b` do not overlap when the distance from `a` to `b` is at least the
bytes of `w` and the distance from `b` to `a` at least the bytes of `k`. -/
theorem read_write_of_disjoint (m : Memory) {a b : BitVec 64} {w k : Nat}
    (v : BitVec w) (hab : w / 8 ≤ (b - a).toNat) (hba : k / 8 ≤ (a - b).toNat) :
    (m.write a w v).read b k = m.read b k := by
  apply read_congr
  intro i hi
  apply write_apply_of_le
  have hb := b.isLt
  have ha := a.isLt
  have hi' : i < 2 ^ 64 := by
    simp only [BitVec.toNat_sub] at hba
    omega
  simp only [BitVec.toNat_sub, BitVec.toNat_add, BitVec.toNat_ofNat]
    at hab hba ⊢
  rw [Nat.mod_eq_of_lt hi'] at *
  omega

/-- Reading `w2 + w1` bits is reading the `w1` bits at `a` and the `w2` bits
after them. -/
theorem read_append (m : Memory) (a : BitVec 64) (w1 w2 : Nat)
    (h : w1 % 8 = 0) :
    m.read a (w2 + w1) =
      m.read (a + BitVec.ofNat 64 (w1 / 8)) w2 ++ m.read a w1 := by
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  simp only [getLsbD_read, BitVec.getLsbD_append]
  by_cases hlo : j < w1
  · simp only [hlo, ite_true, show j < 8 * ((w2 + w1) / 8) by omega,
      show j < 8 * (w1 / 8) by omega, decide_true, Bool.true_and]
  · simp only [hlo, ite_false]
    have hj' : (j - w1) / 8 = j / 8 - w1 / 8 := by omega
    have hm : (j - w1) % 8 = j % 8 := by omega
    have ha : a + BitVec.ofNat 64 (w1 / 8) + BitVec.ofNat 64 (j / 8 - w1 / 8) =
        a + BitVec.ofNat 64 (j / 8) := by
      rw [ofNat_add_ofNat]
      congr 2
      omega
    rw [hj', hm, ha]
    congr 1
    simp only [decide_eq_decide]
    omega

end Memory

end Isakit
