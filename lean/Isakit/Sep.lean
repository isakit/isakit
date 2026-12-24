import Isakit.MemEnv

/-!
Separation logic over the memory of an environment. A heap is a part of memory
that a program owns, with the bytes that it may only read marked as such. An
assertion describes a heap, and an environment satisfies an assertion when its
memory and permissions have a heap that the assertion describes and every access
so far was allowed. The notation is in the scope of the namespace `Isakit`.
-/

namespace Isakit

structure Cell where
  value : BitVec 8
  writable : Bool

abbrev Heap := BitVec 64 → Option Cell

namespace Heap

def union (h k : Heap) : Heap := fun a => (h a).or (k a)

def Disjoint (h k : Heap) : Prop := ∀ a, h a = none ∨ k a = none

theorem Disjoint.symm {h k : Heap} (d : h.Disjoint k) : k.Disjoint h :=
  fun a => (d a).symm

theorem union_comm {h k : Heap} (d : h.Disjoint k) : h.union k = k.union h := by
  funext a
  rcases d a with e | e <;> simp [union, e]

theorem union_assoc (h k l : Heap) : (h.union k).union l = h.union (k.union l) := by
  funext a
  simp [union, Option.or_assoc]

theorem disjoint_union_left {h k l : Heap} :
    (h.union k).Disjoint l ↔ h.Disjoint l ∧ k.Disjoint l := by
  constructor
  · intro d
    constructor <;> intro a <;> rcases d a with e | e <;>
      simp_all [union, Option.or_eq_none_iff]
  · rintro ⟨d, d'⟩ a
    rcases d a with e | e <;> rcases d' a with e' | e' <;> simp_all [union]

/-- The `n` bytes at `a` from `f`. -/
def range (a : BitVec 64) (n : Nat) (writable : Bool) (f : Nat → BitVec 8) : Heap :=
  fun x => if (x - a).toNat < n then some ⟨f (x - a).toNat, writable⟩ else none

theorem range_of_lt {a x : BitVec 64} {n : Nat} {writable : Bool}
    {f : Nat → BitVec 8} (h : (x - a).toNat < n) :
    range a n writable f x = some ⟨f (x - a).toNat, writable⟩ := ite_eq_left h

theorem range_of_le {a x : BitVec 64} {n : Nat} {writable : Bool}
    {f : Nat → BitVec 8} (h : ¬ (x - a).toNat < n) :
    range a n writable f x = none := ite_eq_right h

theorem union_of_some {h k : Heap} {x : BitVec 64} {c : Cell} (e : h x = some c) :
    h.union k x = some c := by
  rw [union, e, Option.some_or]

theorem union_of_none {h k : Heap} {x : BitVec 64} (e : h x = none) :
    h.union k x = k x := by
  rw [union, e, Option.none_or]

end Heap

abbrev Assertion := Heap → Prop

namespace Assertion

/-- The separating conjunction: a heap divides into one for each side. -/
def sep (P Q : Assertion) : Assertion := fun h =>
  ∃ h₁ h₂, h₁.Disjoint h₂ ∧ h = h₁.union h₂ ∧ P h₁ ∧ Q h₂

/-- The empty heap. -/
def emp : Assertion := fun h => h = fun _ => none

/-- The empty heap, when `p` holds. -/
def pure (p : Prop) : Assertion := fun h => p ∧ emp h

end Assertion

@[inherit_doc] scoped infixr:52 " ⋆ " => Assertion.sep

namespace Assertion

theorem sep_comm (P Q : Assertion) : (P ⋆ Q) = (Q ⋆ P) := by
  have h : ∀ P Q : Assertion, ∀ h, (P ⋆ Q) h → (Q ⋆ P) h := by
    rintro P Q _ ⟨h₁, h₂, d, rfl, p, q⟩
    exact ⟨h₂, h₁, d.symm, Heap.union_comm d, q, p⟩
  funext k
  exact propext ⟨h P Q k, h Q P k⟩

theorem sep_assoc (P Q R : Assertion) : ((P ⋆ Q) ⋆ R) = (P ⋆ Q ⋆ R) := by
  funext k
  apply propext
  constructor
  · rintro ⟨_, h₃, d, rfl, ⟨h₁, h₂, d', rfl, p, q⟩, r⟩
    have ⟨d₁, d₂⟩ := Heap.disjoint_union_left.mp d
    exact ⟨h₁, h₂.union h₃,
      (Heap.disjoint_union_left.mpr ⟨d'.symm, d₁.symm⟩).symm,
      Heap.union_assoc .., p, h₂, h₃, d₂, rfl, q, r⟩
  · rintro ⟨h₁, _, d, rfl, p, h₂, h₃, d', rfl, q, r⟩
    have ⟨d₁, d₂⟩ := Heap.disjoint_union_left.mp d.symm
    exact ⟨h₁.union h₂, h₃, Heap.disjoint_union_left.mpr ⟨d₂.symm, d'⟩,
      (Heap.union_assoc ..).symm, ⟨h₁, h₂, d₁.symm, rfl, p, q⟩, r⟩

theorem emp_sep (P : Assertion) : (emp ⋆ P) = P := by
  funext k
  apply propext
  constructor
  · rintro ⟨_, h₂, -, rfl, rfl, p⟩
    exact p
  · intro p
    exact ⟨fun _ => none, k, fun _ => .inl rfl, by funext a; simp [Heap.union], rfl, p⟩

theorem sep_emp (P : Assertion) : (P ⋆ emp) = P := by
  rw [sep_comm, emp_sep]

instance : Std.Commutative sep := ⟨sep_comm⟩
instance : Std.Associative sep := ⟨sep_assoc⟩
instance : Std.LawfulIdentity sep emp where
  left_id := emp_sep
  right_id := sep_emp

theorem sep_mono {P P' Q Q' : Assertion} (hp : ∀ h, P h → P' h)
    (hq : ∀ h, Q h → Q' h) : ∀ h, (P ⋆ Q) h → (P' ⋆ Q') h :=
  fun _ ⟨h₁, h₂, d, e, p, q⟩ => ⟨h₁, h₂, d, e, hp _ p, hq _ q⟩

theorem pure_sep {p : Prop} {P : Assertion} {h : Heap} :
    (pure p ⋆ P) h ↔ p ∧ P h := by
  constructor
  · rintro ⟨h₁, h₂, d, e, ⟨hp, he⟩, hP⟩
    exact ⟨hp, by rw [← emp_sep P]; exact ⟨h₁, h₂, d, e, he, hP⟩⟩
  · rintro ⟨hp, hP⟩
    rw [← emp_sep P] at hP
    obtain ⟨h₁, h₂, d, e, he, hP⟩ := hP
    exact ⟨h₁, h₂, d, e, ⟨hp, he⟩, hP⟩

end Assertion

/-- The heap of the `n` bytes at `a`, which are those of `f`. -/
def range (a : BitVec 64) (n : Nat) (writable : Bool) (f : Nat → BitVec 8) :
    Assertion := fun h => h = Heap.range a n writable f

/-- The `w` bits at `a` are `v`, for a multiple `w` of 8. The program may read
them, and write them when `writable` holds. -/
def pointsTo (a : BitVec 64) (w : Nat) (v : BitVec w) (writable : Bool := true) :
    Assertion :=
  range a (w / 8) writable fun i => v.extractLsb' (8 * i) 8

@[inherit_doc] scoped notation:53 a:54 " ↦[" w "] " v:54 => pointsTo a w v true
/-- The `w` bits at `a` are `v`, which the program may only read. -/
scoped notation:53 a:54 " ↦ᵣ[" w "] " v:54 => pointsTo a w v false

/-- The bytes at `a` are those of `l`, which the program may also write when
`writable` holds. -/
def bytes (a : BitVec 64) (l : List (BitVec 8)) (writable : Bool := true) :
    Assertion :=
  range a l.length writable fun i => l.getD i 0#8

/-- The program may read and write the `n` bytes at `a`, which hold any
values. -/
def owned (a : BitVec 64) (n : Nat) : Assertion := fun h =>
  ∃ f, range a n true f h

theorem range_congr {a : BitVec 64} {n : Nat} {writable : Bool}
    {f g : Nat → BitVec 8} (h : ∀ i < n, f i = g i) :
    range a n writable f = range a n writable g := by
  unfold range Heap.range
  congr 1
  funext k
  congr 2
  funext x
  split
  · next hx => rw [h _ hx]
  · rfl

/-- A range divides into its first `m` bytes and the `n` bytes after them. -/
theorem range_add (a : BitVec 64) (m n : Nat) (writable : Bool)
    (f : Nat → BitVec 8) (h : m + n ≤ 2 ^ 64) :
    range a (m + n) writable f =
      (range a m writable f ⋆
        range (a + BitVec.ofNat 64 m) n writable fun i => f (m + i)) := by
  have key : ∀ x : BitVec 64, m ≤ (x - a).toNat → m < 2 ^ 64 →
      (x - (a + BitVec.ofNat 64 m)).toNat = (x - a).toNat - m := by
    intro x hx hm
    rw [← BitVec.sub_sub, BitVec.toNat_sub_of_le]
    · rw [BitVec.toNat_ofNat, Nat.mod_eq_of_lt hm]
    · rw [BitVec.le_def, BitVec.toNat_ofNat, Nat.mod_eq_of_lt hm]
      exact hx
  have low : ∀ x : BitVec 64, (x - a).toNat < m →
      ¬ (x - (a + BitVec.ofNat 64 m)).toNat < n := by
    intro x hx
    rw [← BitVec.sub_sub]
    have := (x - a).isLt
    rcases Nat.lt_or_ge m (2 ^ 64) with hm | hm
    · simp only [BitVec.toNat_sub (x - a), BitVec.toNat_ofNat, Nat.mod_eq_of_lt hm]
      omega
    · omega
  have union : Heap.range a (m + n) writable f =
      (Heap.range a m writable f).union
        (Heap.range (a + BitVec.ofNat 64 m) n writable fun i => f (m + i)) := by
    funext x
    simp only [Heap.range, Heap.union]
    by_cases hx : (x - a).toNat < m
    · rw [ite_eq_left hx, ite_eq_left (by omega), Option.some_or]
    · have hm : m < 2 ^ 64 := Nat.lt_of_le_of_lt (Nat.le_of_not_lt hx) (x - a).isLt
      rw [ite_eq_right hx, key x (by omega) hm, Option.none_or]
      by_cases hn : (x - a).toNat < m + n
      · rw [ite_eq_left hn, ite_eq_left (by omega),
          show m + ((x - a).toNat - m) = (x - a).toNat by omega]
      · rw [ite_eq_right hn, ite_eq_right (by omega)]
  funext k
  apply propext
  constructor
  · rintro rfl
    refine ⟨_, _, fun x => ?_, union, rfl, rfl⟩
    simp only [Heap.range]
    by_cases hx : (x - a).toNat < m
    · exact .inr (ite_eq_right (low x hx))
    · exact .inl (ite_eq_right hx)
  · rintro ⟨_, _, -, rfl, rfl, rfl⟩
    exact union.symm

theorem bytes_nil (a : BitVec 64) (writable : Bool) :
    bytes a [] writable = Assertion.emp := by
  have h : Heap.range a 0 writable (fun i => [].getD i 0#8) = fun _ => none :=
    funext fun _ => Heap.range_of_le (Nat.not_lt_zero _)
  funext k
  simp only [bytes, range, List.length_nil, h, Assertion.emp]

theorem bytes_append (a : BitVec 64) (l l' : List (BitVec 8)) (writable : Bool)
    (h : l.length + l'.length ≤ 2 ^ 64) :
    bytes a (l ++ l') writable =
      (bytes a l writable ⋆ bytes (a + BitVec.ofNat 64 l.length) l' writable) := by
  unfold bytes
  rw [List.length_append, range_add _ _ _ _ _ h]
  congr 1
  · exact range_congr fun i hi => by simp [List.getD, List.getElem?_append, hi]
  · exact range_congr fun i _ => by
      simp [List.getD, List.getElem?_append,
        show ¬ l.length + i < l.length by omega]

theorem bytes_cons (a : BitVec 64) (b : BitVec 8) (l : List (BitVec 8))
    (writable : Bool) (h : l.length + 1 ≤ 2 ^ 64) :
    bytes a (b :: l) writable =
      (bytes a [b] writable ⋆ bytes (a + 1#64) l writable) := by
  simpa using bytes_append a [b] l writable (by simp; omega)

theorem bytes_singleton (a : BitVec 64) (b : BitVec 8) (writable : Bool) :
    bytes a [b] writable = pointsTo a 8 b writable :=
  range_congr fun i hi => by
    obtain rfl : i = 0 := by simpa using hi
    simp

/-- The bits of an append are its low bits and, after them, the others. -/
theorem pointsTo_append (a : BitVec 64) {w₁ w₂ : Nat} (lo : BitVec w₁)
    (hi : BitVec w₂) (writable : Bool) (h : w₁ % 8 = 0)
    (h' : w₂ + w₁ ≤ 8 * 2 ^ 64) :
    pointsTo a (w₂ + w₁) (hi ++ lo) writable =
      (pointsTo a w₁ lo writable ⋆
        pointsTo (a + BitVec.ofNat 64 (w₁ / 8)) w₂ hi writable) := by
  unfold pointsTo
  rw [show (w₂ + w₁) / 8 = w₁ / 8 + w₂ / 8 by omega, range_add _ _ _ _ _ (by omega)]
  congr 1
  · exact range_congr fun i hi => by
      apply BitVec.eq_of_getLsbD_eq
      intro j hj
      simp [BitVec.getLsbD_append, hj, show 8 * i + j < w₁ by omega]
  · exact range_congr fun i _ => by
      apply BitVec.eq_of_getLsbD_eq
      intro j hj
      simp [BitVec.getLsbD_append, hj, show ¬ 8 * (w₁ / 8 + i) + j < w₁ by omega,
        show 8 * (w₁ / 8 + i) + j - w₁ = 8 * i + j by omega]

theorem owned_add (a : BitVec 64) (m n : Nat) (h : m + n ≤ 2 ^ 64) :
    owned a (m + n) = (owned a m ⋆ owned (a + BitVec.ofNat 64 m) n) := by
  funext k
  apply propext
  constructor
  · rintro ⟨f, hf⟩
    rw [range_add _ _ _ _ _ h] at hf
    exact Assertion.sep_mono (fun _ h => ⟨_, h⟩) (fun _ h => ⟨_, h⟩) _ hf
  · rintro ⟨h₁, h₂, d, e, ⟨f, hf⟩, g, hg⟩
    refine ⟨fun i => if i < m then f i else g (i - m), ?_⟩
    rw [range_add _ _ _ _ _ h]
    refine ⟨h₁, h₂, d, e, ?_, ?_⟩
    · rw [range_congr (g := f) fun i hi => by simp [hi]]
      exact hf
    · rw [range_congr (g := g) fun i _ => by
        simp [show ¬ m + i < m by omega]]
      exact hg

/-- No bytes are the empty heap. -/
theorem owned_zero (a : BitVec 64) : owned a 0 = Assertion.emp := by
  have h (f : Nat → BitVec 8) : Heap.range a 0 true f = fun _ => none :=
    funext fun _ => Heap.range_of_le (Nat.not_lt_zero _)
  funext k
  simp only [owned, range, h, exists_const, Assertion.emp]

/-- The stack of `k` bytes below `a` is that of `n` bytes and the bytes below
it. -/
theorem stack_split (a : BitVec 64) {n k : Nat} (h : n ≤ k) (h' : k ≤ 2 ^ 64) :
    owned (a - BitVec.ofNat 64 k) k =
      (owned (a - BitVec.ofNat 64 k) (k - n) ⋆ owned (a - BitVec.ofNat 64 n) n) := by
  have e : a - BitVec.ofNat 64 n =
      a - BitVec.ofNat 64 k + BitVec.ofNat 64 (k - n) := by
    apply BitVec.eq_of_toNat_eq
    have := a.isLt
    simp only [BitVec.toNat_sub, BitVec.toNat_add, BitVec.toNat_ofNat]
    omega
  rw [e, ← owned_add _ _ _ (by omega), Nat.sub_add_cancel h]

/-- Bytes with known values are bytes with any values. -/
theorem owned_of_pointsTo {a : BitVec 64} {w : Nat} {v : BitVec w} :
    ∀ h, (a ↦[w] v) h → owned a (w / 8) h := fun _ h => ⟨_, h⟩

theorem owned_of_bytes {a : BitVec 64} {l : List (BitVec 8)} :
    ∀ h, bytes a l true h → owned a l.length h := fun _ h => ⟨_, h⟩

/-- Bits as the list of their bytes, the least significant first. -/
theorem pointsTo_eq_bytes (a : BitVec 64) (w : Nat) (v : BitVec w)
    (writable : Bool) :
    pointsTo a w v writable =
      bytes a ((List.range (w / 8)).map fun i => v.extractLsb' (8 * i) 8)
        writable := by
  unfold pointsTo bytes
  rw [List.length_map, List.length_range]
  exact range_congr fun i hi => by simp [List.getD, hi]

/-- Bytes with any values hold some value. -/
theorem owned_eq_exists (a : BitVec 64) (w : Nat) (h : w % 8 = 0)
    (h' : w ≤ 8 * 2 ^ 64) (k : Heap) :
    owned a (w / 8) k ↔ ∃ v : BitVec w, (a ↦[w] v) k := by
  constructor
  · rintro ⟨f, hf⟩
    refine ⟨Memory.read (fun x => f x.toNat) 0#64 w, ?_⟩
    unfold pointsTo
    rw [range_congr (g := f) fun i hi => ?_]
    · exact hf
    · apply BitVec.eq_of_getLsbD_eq
      intro j hj
      have e1 : (8 * i + j) / 8 = i := by omega
      have e2 : (8 * i + j) % 8 = j := by omega
      simp only [BitVec.getLsbD_extractLsb', hj, decide_true, Bool.true_and,
        Memory.getLsbD_read, e1, e2, show 8 * i + j < 8 * (w / 8) by omega]
      rw [BitVec.zero_add, BitVec.toNat_ofNat, Nat.mod_eq_of_lt (by omega)]
  · rintro ⟨v, hv⟩
    exact ⟨_, hv⟩

/-- `e` has a heap that `P` describes, and every access so far was allowed. -/
def MemEnv.Satisfies (e : MemEnv) (P : Assertion) : Prop :=
  e.safe ∧ ∃ h, P h ∧ ∀ a c, h a = some c →
    e.mem a = c.value ∧ e.readable a ∧ (c.writable = true → e.writable a)

@[inherit_doc] scoped infix:45 " ⊨ " => MemEnv.Satisfies

namespace MemEnv.Satisfies

variable {e : MemEnv} {P Q R : Assertion} {a : BitVec 64} {w : Nat}
  {v : BitVec w}

theorem safe (h : e ⊨ P) : e.safe := h.1

theorem mono (h : e ⊨ P) (h' : ∀ k, P k → Q k) : e ⊨ Q :=
  let ⟨s, k, hk, m⟩ := h
  ⟨s, k, h' k hk, m⟩

/-- Assertions that are equal up to the order of their parts. -/
theorem cast (h : e ⊨ P) (h' : P = Q) : e ⊨ Q := h' ▸ h

theorem pure_iff {p : Prop} : (e ⊨ Assertion.pure p ⋆ P) ↔ p ∧ (e ⊨ P) := by
  simp only [MemEnv.Satisfies, Assertion.pure_sep]
  constructor
  · rintro ⟨s, k, ⟨hp, hk⟩, m⟩
    exact ⟨hp, s, k, hk, m⟩
  · rintro ⟨hp, s, k, hk, m⟩
    exact ⟨s, k, ⟨hp, hk⟩, m⟩

theorem pure_iff_safe {p : Prop} : e ⊨ .pure p ↔ p ∧ e.safe := by
  rw [← Assertion.sep_emp (.pure p), pure_iff]
  refine and_congr_right fun _ => ⟨safe, fun h => ⟨h, _, rfl, nofun⟩⟩

theorem exists_iff {α : Type} {P : α → Assertion} :
    (e ⊨ (fun k => ∃ x, P x k) ⋆ R) ↔ ∃ x, e ⊨ P x ⋆ R := by
  constructor
  · rintro ⟨s, _, ⟨h₁, h₂, d, rfl, ⟨x, p⟩, r⟩, m⟩
    exact ⟨x, s, _, ⟨h₁, h₂, d, rfl, p, r⟩, m⟩
  · rintro ⟨x, s, _, ⟨h₁, h₂, d, rfl, p, r⟩, m⟩
    exact ⟨s, _, ⟨h₁, h₂, d, rfl, ⟨x, p⟩, r⟩, m⟩

/-- Memory the program owns with any values holds some value. -/
theorem of_owned (h : e ⊨ owned a (w / 8) ⋆ R) (hw : w % 8 = 0)
    (hw' : w ≤ 8 * 2 ^ 64) : ∃ v : BitVec w, e ⊨ (a ↦[w] v) ⋆ R :=
  exists_iff.mp (h.mono (Assertion.sep_mono
    (fun k => (owned_eq_exists a w hw hw' k).mp) fun _ => id))

theorem to_owned (h : e ⊨ (a ↦[w] v) ⋆ R) : e ⊨ owned a (w / 8) ⋆ R :=
  h.mono (Assertion.sep_mono owned_of_pointsTo fun _ => id)

private theorem range_facts {n : Nat} {writable : Bool} {f : Nat → BitVec 8}
    (h : e ⊨ range a n writable f ⋆ R) (hn : n ≤ 2 ^ 64) :
    ∀ i < n, e.mem (a + BitVec.ofNat 64 i) = f i ∧
      e.readable (a + BitVec.ofNat 64 i) ∧
      (writable = true → e.writable (a + BitVec.ofNat 64 i)) := by
  obtain ⟨-, _, ⟨_, h₂, -, rfl, rfl, -⟩, m⟩ := h
  intro i hi
  have hx : (a + BitVec.ofNat 64 i - a).toNat = i := by
    rw [BitVec.add_comm, BitVec.add_sub_cancel, BitVec.toNat_ofNat,
      Nat.mod_eq_of_lt (by omega)]
  have := m _ _ (Heap.union_of_some (Heap.range_of_lt (by rw [hx]; exact hi)))
  rwa [hx] at this

/-- A read of memory the program owns gives its value and leaves the
environment. -/
theorem load {writable : Bool} (h : e ⊨ pointsTo a w v writable ⋆ R)
    (hw : w % 8 = 0 := by decide) (hw' : w ≤ 8 * 2 ^ 64 := by decide) :
    e.mem.read a w = v ∧ e.loaded a w = e := by
  have facts := range_facts h (by omega)
  refine ⟨?_, MemEnv.loaded_of_covers fun i hi => (facts i hi).2.1⟩
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  rw [Memory.getLsbD_read, (facts (j / 8) (by omega)).1]
  simp only [show j < 8 * (w / 8) by omega, decide_true, Bool.true_and,
    BitVec.getLsbD_extractLsb', show j % 8 < 8 by omega,
    show 8 * (j / 8) + j % 8 = j by omega]

/-- Memory that the program may write is memory that it may read. A caller that
needs the write permission after a call passes the memory to a specification
for every value of the flag instead. -/
theorem read_only {n : Nat} {f : Nat → BitVec 8} (h : e ⊨ range a n true f ⋆ R) :
    e ⊨ range a n false f ⋆ R := by
  obtain ⟨s, _, ⟨_, h₂, d, rfl, rfl, r⟩, m⟩ := h
  refine ⟨s, _, ⟨_, h₂, fun x => ?_, rfl, rfl, r⟩, fun x c hc => ?_⟩
  · by_cases hx : (x - a).toNat < n
    · refine .inr ((d x).resolve_left ?_)
      rw [Heap.range_of_lt hx]
      nofun
    · exact .inl (Heap.range_of_le hx)
  · by_cases hx : (x - a).toNat < n
    · have old := m x _ (Heap.union_of_some (Heap.range_of_lt hx))
      rw [Heap.union_of_some (Heap.range_of_lt hx)] at hc
      obtain rfl := Option.some.inj hc
      exact ⟨old.1, old.2.1, nofun⟩
    · rw [Heap.union_of_none (Heap.range_of_le hx)] at hc
      exact m x c (by rw [Heap.union_of_none (Heap.range_of_le hx)]; exact hc)

/-- A write of memory the program owns changes its value and leaves the rest. -/
theorem store (h : e ⊨ (a ↦[w] v) ⋆ R) (v' : BitVec w)
    (hw' : w ≤ 8 * 2 ^ 64 := by decide) :
    e.stored a w v' ⊨ (a ↦[w] v') ⋆ R := by
  have facts := range_facts h (by omega)
  obtain ⟨s, _, ⟨_, h₂, d, rfl, rfl, r⟩, m⟩ := h
  refine ⟨⟨s, fun i hi => (facts i hi).2.2 rfl⟩, _,
    ⟨_, h₂, fun x => ?_, rfl, rfl, r⟩, fun x c hc => ?_⟩
  · by_cases hx : (x - a).toNat < w / 8
    · refine .inr ((d x).resolve_left ?_)
      rw [Heap.range_of_lt hx]
      nofun
    · exact .inl (Heap.range_of_le hx)
  · by_cases hx : (x - a).toNat < w / 8
    · have old := m x _ (Heap.union_of_some (Heap.range_of_lt hx))
      rw [Heap.union_of_some (Heap.range_of_lt hx)] at hc
      obtain rfl := Option.some.inj hc
      exact ⟨Memory.write_apply_of_lt hx, old.2⟩
    · rw [Heap.union_of_none (Heap.range_of_le hx)] at hc
      have old := m x c (by rw [Heap.union_of_none (Heap.range_of_le hx)]; exact hc)
      exact ⟨(Memory.write_apply_of_le (Nat.le_of_not_lt hx)).trans old.1, old.2⟩

/-- A choice leaves the memory. -/
theorem chosen (h : e ⊨ P) : e.chosen ⊨ P := h

end MemEnv.Satisfies

/-- Proves that an environment satisfies an assertion from a hypothesis with the
same parts in another order. -/
macro "sep_exact " h:term : tactic =>
  `(tactic| exact MemEnv.Satisfies.cast $h (by
    first | ac_rfl | (dsimp only; ac_rfl)))

end Isakit
