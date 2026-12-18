import Isakit.Attr
import Isakit.Memory

/-!
The lemmas of `isakit_exec` that do not depend on a model. They reduce the
offset of the PC from the base of a program to a literal.
-/

namespace Isakit

@[isakit_exec] theorem add_sub_cancel_left {w : Nat} (a b : BitVec w) :
    a + b - a = b := by
  rw [BitVec.add_comm, BitVec.add_sub_cancel]

attribute [isakit_exec] BitVec.sub_self BitVec.add_assoc BitVec.reduceAdd
  BitVec.ofNat_eq_ofNat

end Isakit
