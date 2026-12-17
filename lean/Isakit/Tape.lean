/-!
An environment for testing generated models. It answers cuts and choices
from a list of numbers and records every cut with its operands.
-/

namespace Isakit

/-- Conversion of the values of a model to and from lists of numbers. -/
class Encode (α : Type) where
  encode : α → List Nat
  decode : List Nat → α × List Nat

instance : Encode Bool where
  encode b := [if b then 1 else 0]
  decode
    | n :: rest => (n != 0, rest)
    | [] => (false, [])

instance {n : Nat} : Encode (BitVec n) where
  encode x := [x.toNat]
  decode
    | v :: rest => (BitVec.ofNat n v, rest)
    | [] => (0, [])

instance {α β : Type} [Encode α] [Encode β] : Encode (α × β) where
  encode p := Encode.encode p.1 ++ Encode.encode p.2
  decode l :=
    let (a, rest) := Encode.decode (α := α) l
    let (b, rest) := Encode.decode (α := β) rest
    ((a, b), rest)

/-- Decodes `n` values from a list of numbers. -/
def Encode.decodeList {α : Type} [Encode α] : Nat → List Nat → List α × List Nat
  | 0, l => ([], l)
  | n + 1, l =>
    let (a, rest) := Encode.decode (α := α) l
    let (as, rest) := decodeList n rest
    (a :: as, rest)

/-- An array encodes the elements at every index, from the lowest. -/
instance {k : Nat} {β : Type} [Encode β] [Inhabited β] : Encode (BitVec k → β) where
  encode f := (List.range (2 ^ k)).flatMap fun i => Encode.encode (f (BitVec.ofNat k i))
  decode l :=
    let (elements, rest) := Encode.decodeList (α := β) (2 ^ k) l
    (fun i => elements.getD i.toNat default, rest)

structure Tape where
  /-- The results of cuts and choices, in the order the model asks. -/
  answers : List Nat
  /-- The implementation choices by name. -/
  impdefs : List (String × List Nat) := []
  /-- The cuts the model made, with their operands. -/
  log : Array (String × List Nat) := #[]

def Tape.answer {α : Type} [Encode α] (t : Tape) : Tape × α :=
  let (a, rest) := Encode.decode t.answers
  ({ t with answers := rest }, a)

def Tape.record (t : Tape) (name : String) (operands : List Nat) : Tape :=
  { t with log := t.log.push (name, operands) }

def Tape.impdef {α : Type} [Encode α] (t : Tape) (name : String) : α :=
  (Encode.decode ((t.impdefs.lookup name).getD [])).1

end Isakit
