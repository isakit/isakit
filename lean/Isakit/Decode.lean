import Lean

/-!
The tactic `isakit_decode`, which proves the equation of a definition that
selects among cases by conditions on literals, as `step` and `fetch` of a model
do. Its proof names the case of each condition, so that neither the elaborator
nor the kernel reduces the cases that the literals do not select.
-/

namespace Isakit

open Lean Meta Elab Tactic

/-- Returns the case that literals select in `e`, and a proof that `e` equals
it. A case that is `target` is not unfolded. -/
partial def selectCase (e target : Expr) : MetaM (Expr × Expr) := do
  if e == target then
    return (e, ← mkEqRefl e)
  match_expr e with
  | ite α c inst a b =>
    let decided ← ofExceptKernelException (Kernel.whnf (← getEnv) (← getLCtx)
      (mkApp2 (mkConst ``Decidable.decide) c inst))
    let lit (value : Bool) := mkApp2 (mkConst ``Eq.refl [1])
      (mkConst ``Bool) (toExpr value)
    let u ← getLevel α
    let (lemmaName, h, next) ←
      if decided.isConstOf ``Bool.true then
        pure (``ite_eq_left, mkApp3 (mkConst ``of_decide_eq_true) c inst (lit true), a)
      else if decided.isConstOf ``Bool.false then
        pure (``ite_eq_right, mkApp3 (mkConst ``of_decide_eq_false) c inst (lit false), b)
      else
        throwError "isakit_decode: the condition{indentExpr c}\nis not decided"
    let first := mkAppN (mkConst lemmaName [u]) #[c, inst, h, α, a, b]
    let (last, rest) ← selectCase next target
    return (last, mkApp6 (mkConst ``Eq.trans [u]) α e next last first rest)
  | _ =>
    if let some e' ← unfoldDefinition? e then
      let e' := e'.headBeta
      if e'.isAppOfArity ``ite 5 then
        return ← selectCase e' target
    return (e, ← mkEqRefl e)

/-- Proves an equation whose left side selects a case by conditions on
literals, when the kernel reduces the case to the right side. -/
elab "isakit_decode" : tactic => liftMetaTactic fun goal => do
  let target ← instantiateMVars (← goal.getType)
  let some (_, lhs, rhs) := target.eq?
    | throwError "isakit_decode: the goal is not an equation"
  let (_, proof) ← selectCase lhs rhs
  goal.assign (← mkExpectedTypeHint proof target)
  return []

end Isakit
