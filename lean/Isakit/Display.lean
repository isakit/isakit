import Lean
import Isakit.Flags

/-!
How goals show states. A state after some instructions is an application of the
constructor to all of its fields, most of which are those of a state before. The
delaborators show such a state as the state before with the fields that differ, and
write `..` for fields that only record the instruction in progress. The option
`isakit.pp.fields` shows every field.
-/

register_option isakit.pp.fields : Bool := {
  defValue := false
  descr := "show every field of the states of a model"
}

namespace Isakit

open Lean PrettyPrinter Delaborator SubExpr

/-- Shows a structure as `{ b with f := v, .. }`, where `b` is the value that most of
the fields come from. Fields for which `hide` holds of the name and the value are
only `..`. A structure without such a `b` has the display of Lean, unless `always`. -/
def delabFields (hide : Name → Expr → Bool) (always : Bool := false) : Delab := do
  if (← getOptions).getBool `isakit.pp.fields false || (← getPPOption getPPAll) then failure
  let e ← getExpr
  let .const ctor _ := e.getAppFn | failure
  let struct := ctor.getPrefix
  let env ← getEnv
  let fields := getStructureFields env struct
  let args := e.getAppArgs
  unless args.size == fields.size do failure
  -- The structures whose fields the fields are.
  let source? (i : Nat) : Option Expr := do
    let info ← getProjFnForField? env struct fields[i]!
    match args[i]! with
    | .app (.const p _) b => if p == info then some b else none
    | _ => none
  let sources := (Array.range args.size).map source?
  let mut base : Option Expr := none
  let mut most := 0
  for b in sources.reduceOption do
    let n := (sources.filter (· == some b)).size
    if n > most then
      most := n
      base := some b
  if base.isNone && !always then failure
  let mut shown := #[]
  let mut hidden := false
  for i in [0:args.size] do
    if base.isSome && sources[i]! == base then continue
    if hide fields[i]! args[i]! then
      hidden := true
      continue
    let value ← withNaryArg i delab
    shown := shown.push (← `(Parser.Term.structInstField| $(mkIdent fields[i]!):ident := $value))
  let some b := base
    | if hidden then `({ $shown:structInstField,* .. }) else `({ $shown:structInstField,* })
  -- The position of the structure is that of the whole term.
  let b ← withReader ({ · with subExpr := { expr := b, pos := (← getPos).push 0 } }) delab
  if hidden then `({ $b with $shown:structInstField,* .. }) else `({ $b with $shown:structInstField,* })

/-- Shows a state of a model. `progress` are the fields that record the instruction
in progress, and `idle` those that show one in progress unless they are `false`. -/
def delabState (progress idle : List Name) : Delab :=
  delabFields fun field value =>
    progress.contains field || (idle.contains field && value.isConstOf ``Bool.false)

/-- Shows the status flags without the parity and the adjust flag, which few programs
use. -/
@[app_delab Isakit.X86.Flags.mk] def delabFlags : Delab :=
  delabFields (always := true) fun field _ => field == `PF || field == `AF

end Isakit
