import Isakit.Arith
import Isakit.Flags
import Isakit.Link
import Isakit.X86

/-!
The command `isakit_effects`, which proves the effect of every instruction of a
model on the state. It reduces the root of an instruction with the simp sets
`isakit_exec` and `isakit_effect`, and assumes the conditions under which the
instruction retires, which become the hypotheses of the theorem.
-/

namespace Isakit.Effect

open Lean Meta Elab Command

/-- A branch target without a tag, which the specification leaves as it is
whether or not the translation control enables tags. The widths of the appends
are literals, by which simp finds the lemma. -/
@[isakit_assume ↓] theorem branch_target (t : BitVec 64) (b₀ b₁ : Bool)
    (h : t.extractLsb' 55 9 = 0#9) :
    (if (if t.getLsbD 55 = true then b₁ else b₀) = false then t
      else if (t >>> (@HAppend.hAppend (BitVec 57) (BitVec 7) (BitVec 64) _ 0#57
          (if (if t.getLsbD 55 = true then b₁ else b₀) = true then 55#7 else 63#7))).getLsbD 0 = true
        then @HAppend.hAppend (BitVec 8) (BitVec 56) (BitVec 64) _
          (BitVec.replicate 8 (BitVec.ofBool (t.getLsbD 55))) (t.extractLsb' 0 56)
        else @HAppend.hAppend (BitVec 8) (BitVec 56) (BitVec 64) _ 0#8 (t.extractLsb' 0 56)) = t := by
  bv_decide

/-- The theorems about the effect of each root, for the words that it runs. -/
initialize effectExt :
    SimplePersistentEnvExtension (Name × Name) (NameMap (Array Name)) ←
  let add := fun (m : NameMap (Array Name)) (root, thm) =>
    m.insert root ((m.find? root).getD #[] |>.push thm)
  registerSimplePersistentEnvExtension {
    addEntryFn := add
    addImportedFn := fun es => es.foldl (init := {}) fun m es => es.foldl (init := m) add }

/-- The theorem about the effect of `x`, a root with its arguments, applied to the
arguments of the theorem that `x` determines. -/
def effectOf? (x : Expr) : MetaM (Option Expr) := do
  let some root := x.getAppFn.constName? | return none
  unless x.getAppNumArgs == 5 do return none
  for name in ((effectExt.getState (← getEnv)).find? root).getD #[] do
    let thm := mkConst name
    let (args, _, type) ← forallMetaTelescope (← inferType thm)
    let some (_, lhs, _) := type.eq? | continue
    if ← withReducible <| (lhs.getAppArgs.zip x.getAppArgs).allM fun (a, b) => isDefEq a b then
      let args ← args.mapM (instantiateMVars ·)
      return some (mkAppN thm (args.takeWhile (!·.isMVar)))
  return none

/-- Adds the theorem `name` about the effect of `root`, for the tactics that run code. -/
def addEffect (root name : Name) : MetaM Unit := do
  let some ext ← getSimpExtension? `isakit_exec | throwError "no simp set"
  addSimpTheorem ext name (post := true) (inv := false) .global 1000
  modifyEnv (effectExt.addEntry · (root, name))

/-- The root whose effect the theorem `name` states. -/
def rootOfEffect (name : Name) : MetaM Name := do
  let info ← getConstInfo name
  forallTelescope info.type fun xs type => do
    let some (_, lhs, _) := type.eq? | fail
    let some root := lhs.getAppFn.constName? | fail
    let args := lhs.getAppArgs
    unless info.levelParams.isEmpty && xs.size ≥ 2 && args.size == 5 &&
      args[0]!.isConstOf ``MemEnv && args[2]! == xs[0]! && args[3]! == xs[1]! do fail
    return root
where
  fail {α : Type} : MetaM α := throwError "{name} does not have the form \
    `∀ (s : State) (e : MemEnv), .. → root s e word = result`"

/-- `@[isakit_effect_of]` gives an instruction the effect that a theorem states.
`isakit_effects` does not derive an effect for the instruction, so the theorem comes
before that command. It has the form of the theorems that the command proves. -/
initialize registerBuiltinAttribute {
  name := `isakit_effect_of
  descr := "the effect of an instruction, in place of the one that isakit_effects derives"
  applicationTime := .afterTypeChecking
  add := fun name _ kind => do
    unless kind == .global do throwError "the attribute `isakit_effect_of` is global"
    MetaM.run' do
      let root ← rootOfEffect name
      let lhs (name : Name) := return (← getConstInfo name).type.getForallBody.appFn!.appArg!
      for other in ((effectExt.getState (← getEnv)).find? root).getD #[] do
        if (← lhs other) == (← lhs name) then throwError "{root} has the effect {other} already"
      addEffect root name }

attribute [isakit_assume] eq_self not_false_eq_true Bool.false_eq_true

/-- What the reduction of the roots of a model uses. -/
structure Context where
  model : Name
  simp : Simp.Context
  simprocs : Simp.SimprocsArray
  /-- The simp context of the lemmas whose hypotheses are assumed. -/
  assume : Simp.Context

def isOutcome (c : Context) (n : Name) : Bool :=
  n.getPrefix == c.model ++ `Outcome

def retired (c : Context) : Name := c.model ++ `Outcome ++ `Retired

/-- Whether `e` has an outcome other than that of an instruction that retires. -/
def fails (c : Context) (e : Expr) : Bool :=
  (e.find? fun
    | .const n _ => isOutcome c n && n != retired c
    | _ => false).isSome

/-- Whether an instruction with the outcome `e` cannot retire. -/
def isDead (c : Context) (e : Expr) : Bool :=
  fails c e && (e.find? (·.isConstOf (retired c))).isNone

/-- A condition on which the outcome `e` depends. -/
inductive Condition where
  /-- The instruction retires only when the proposition holds. -/
  | needed (p : Expr)
  /-- The instruction needs a condition only when the proposition holds, or only
  when it does not. -/
  | split (p : Expr)

/-- A proposition on which the meaning of the proposition `p` depends. -/
partial def decides? (p : Expr) : Option Expr :=
  if p.isArrow then some p.bindingDomain! else
  match_expr p with
  | ite _ q _ _ _ => some q
  | Not p => decides? p
  | _ => none

/-- The first condition of `e`, from the outside. -/
partial def condition? (c : Context) (e : Expr) : Option Condition :=
  if !fails c e then none else
  match_expr e with
  | ite _ p _ a b =>
    if p.hasLooseBVars then none
    else if let some q := decides? p then some (.split q)
    else if isDead c a && !isDead c b then some (.needed (mkNot p))
    else if isDead c b && !isDead c a then some (.needed p)
    else some (.split p)
  | _ => e.getAppArgs.findSome? (condition? c)

def Context.modify (c : Context) (f : SimpTheoremsArray → MetaM SimpTheoremsArray) :
    MetaM Context := do
  return { c with simp := c.simp.setSimpTheorems (← f c.simp.simpTheorems) }

/-- Adds a proof to the simp theorems. -/
def Context.add (c : Context) (h : Expr) : MetaM Context :=
  c.modify (·.addTheorem (.other `isakit) h)

/-- The context for the roots of a model. -/
def mkContext (model : Name) : MetaM Context := do
  let mut thms := #[]
  let mut simprocs := #[]
  for set in [`isakit_exec, `isakit_effect] do
    let some ext ← getSimpExtension? set | throwError "no simp set {set}"
    thms := thms.push (← ext.getTheorems)
    let some ext ← Simp.getSimprocExtension? set | throwError "no simprocs {set}"
    simprocs := simprocs.push (← ext.getSimprocs)
  let congr := addSimpCongrTheoremEntry {}
    (← mkSimpCongrTheorem ``ite_congr (eval_prio default))
  let config := { failIfUnchanged := false, maxSteps := 1000000 }
  -- The congruence lemma of core for conditions compares the types of its proofs by
  -- unfolding the cases, which is slow for the values that a store writes.
  let simp ← Simp.mkContext config (simpTheorems := thms) (congrTheorems := {})
  -- A case may use its condition, so that the hypothesis of a lemma is assumed
  -- only for the case that needs it.
  let config := { config with contextual := true }
  let some ext ← getSimpExtension? `isakit_assume | throwError "no simp set"
  let assume ← Simp.mkContext config (simpTheorems := #[← ext.getTheorems])
    (congrTheorems := congr)
  return { model, simp, simprocs, assume }

theorem not_le_of_lt {n : Nat} {x y : BitVec n} (h : x < y) : ¬ y ≤ x := BitVec.not_le.mpr h
theorem not_lt_of_le {n : Nat} {x y : BitVec n} (h : x ≤ y) : ¬ y < x := BitVec.not_lt.mpr h
theorem not_lt_of_lt {n : Nat} {x y : BitVec n} (h : x < y) : ¬ y < x :=
  not_lt_of_le (BitVec.le_of_lt h)
theorem ne_of_lt {n : Nat} {x y : BitVec n} (h : x < y) : ¬ x = y := BitVec.ne_of_lt h
theorem ne_of_lt' {n : Nat} {x y : BitVec n} (h : x < y) : ¬ y = x :=
  fun e => BitVec.ne_of_lt h e.symm
theorem ne_symm {α : Type} {x y : α} (h : ¬ x = y) : ¬ y = x := fun e => h e.symm

/-- Adds a proof of `type` and what it says of the other comparisons of the same
values, which simp does not derive. -/
def Context.addFact (c : Context) (fact type : Expr) : MetaM Context := do
  let implied ← match_expr type with
    | LT.lt ty _ _ _ => pure <| if ty.isAppOf ``BitVec then
        #[``not_le_of_lt, ``not_lt_of_lt, ``BitVec.le_of_lt, ``ne_of_lt, ``ne_of_lt'] else #[]
    | LE.le ty _ _ _ => pure <| if ty.isAppOf ``BitVec then #[``not_lt_of_le] else #[]
    | Not p => pure <| if p.isAppOf ``Eq then #[``ne_symm] else #[]
    | _ => pure #[]
  let mut c ← c.add fact
  for thm in implied do
    if let some h ← observing? (mkAppM thm #[fact]) then c ← c.add h
  return c

def reduce (c : Context) (e : Expr) : MetaM Simp.Result :=
  return (← Meta.simp e c.simp c.simprocs).1

/-- The result of an instruction under hypotheses. -/
structure Solved where
  hyps : Array Expr
  result : Expr
  /-- The equation of the instruction and the result, from the hypotheses. -/
  proof : Expr
  deriving Inhabited

/-- Rewrites the result `r` of an instruction that retires with the lemmas of
`isakit_assume`, whose hypotheses it assumes. -/
def finish (c : Context) (r : Simp.Result) : MetaM Solved := do
  let props ← IO.mkRef (#[] : Array Expr)
  let outer ← getLCtx
  let discharge (p : Expr) : SimpM (Option Expr) := do
    -- The conditions that lead to the term.
    let path ← (← getLCtx).foldlM (init := #[]) fun path d => do
      if outer.contains d.fvarId || !(← isProp d.type) then return path
      return path.push d.toExpr
    let p ← mkForallFVars path (← instantiateMVars p)
    unless p.hasLooseBVars do
      props.modify fun props => if props.contains p then props else props.push p
    return none
  discard <| Meta.simp r.expr c.assume (discharge? := some discharge)
  let props ← (← props.get).filterMapM fun p => do
    let r ← reduce c p
    return if r.expr.isTrue then none else some (p, r)
  let hyps := props.map (·.2.expr)
  withLocalDeclsDND (hyps.map fun p => (`h, p)) fun hs => do
    let mut thms := c.assume.simpTheorems
    -- The hypotheses as the lemmas state them.
    for (p, r) in props, h in hs do
      let fact ← mkEqMPR (← mkExpectedTypeHint (← r.getProof) (← mkEq p r.expr)) h
      thms ← thms.addTheorem (.other `isakit) fact
    let (r', _) ← Meta.simp r.expr (c.assume.setSimpTheorems thms)
    let r ← r.mkEqTrans r'
    let r ← r.mkEqTrans (← reduce c r.expr)
    return { hyps, result := r.expr, proof := ← mkLambdaFVars hs (← r.getProof) }

/-- The term that is `a` when `q` holds and `b` when it does not, with a condition
for each part that differs, and its equations with the two. The contexts `cq` and
`cn` have the proofs `hq` of `q` and `hn` of its negation. -/
partial def merge (cq cn : Context) (q hq hn a b : Expr) : MetaM (Expr × Expr × Expr) := do
  if a == b then return (a, ← mkEqRefl a, ← mkEqRefl a)
  let f := a.getAppFn
  if let .const n _ := f then
    if (n == ``update || (← getEnv).find? n matches some (.ctorInfo _)) && f == b.getAppFn &&
        a.getAppNumArgs == b.getAppNumArgs && (← isDefEq (← inferType a) (← inferType b)) then
      let mut m := f
      let mut ha ← mkEqRefl f
      let mut hb := ha
      let mut same := true
      for x in a.getAppArgs, y in b.getAppArgs do
        if x == y then
          m := mkApp m x
          ha ← mkCongrFun ha x
          hb ← mkCongrFun hb x
        else if (← whnf (← inferType m)).isArrow then
          let (z, hx, hy) ← merge cq cn q hq hn x y
          m := mkApp m z
          ha ← mkCongr ha hx
          hb ← mkCongr hb hy
        else same := false; break
      if same then return (m, ha, hb)
  -- A part whose value the condition only rewrites needs no case.
  let equation (r : Simp.Result) (x y : Expr) := do
    mkExpectedTypeHint (← r.getProof) (← mkEq x y)
  let rb ← reduce cq b
  if rb.expr == a then return (b, ← equation rb b a, ← mkEqRefl b)
  let ra ← reduce cn a
  if ra.expr == b then return (a, ← mkEqRefl a, ← equation ra a b)
  let m ← mkAppM ``ite #[q, a, b]
  let inst := m.getArg! 2
  let left ← mkAppOptM ``ite_eq_left #[q, inst, hq, none, a, b]
  let right ← mkAppOptM ``ite_eq_right #[q, inst, hn, none, a, b]
  return (m, left, right)

/-- Finds the hypotheses under which an instruction with the result `r` retires, or
returns `none` when it cannot retire. A condition that only one case of another
needs is a hypothesis for that case. `splits` limits the depth of the cases, whose
number it doubles, and `fuel` the number of hypotheses. -/
partial def solve (c : Context) (r : Simp.Result) (splits : Nat := 4) (fuel : Nat := 32) :
    MetaM (Option Solved) := do
  let r ← r.mkEqTrans (← reduce c r.expr)
  let some outcome := r.expr.getAppArgs[1]? | throwError "the result is{indentExpr r.expr}"
  if outcome.isConstOf (retired c) then return some (← finish c r)
  if isDead c outcome then return none
  let stuck {β : Type} : MetaM β :=
    throwError "no condition was found under which the outcome is Retired in{indentExpr outcome}"
  if fuel == 0 then stuck
  -- The context with the hypothesis `h` that `p` holds.
  let under (p h : Expr) : MetaM Context := do
    let q ← reduce c p
    c.addFact (← mkExpectedTypeHint (← q.mkCast h) q.expr) q.expr
  let after (p : Expr) (splits : Nat) : MetaM (Option (Solved × Expr)) :=
    withLocalDeclD `h p fun h => do
      let some s ← solve (← under p h) { expr := r.expr } splits (fuel - 1) | return none
      return some (s, ← mkLambdaFVars #[h] s.proof)
  let need (p : Expr) (s : Solved) (proof : Expr) : MetaM Solved := do
    let hyps := #[p] ++ s.hyps
    let proof ← withLocalDeclsDND (hyps.map fun p => (`h, p)) fun hs => do
      mkLambdaFVars hs (← mkEqTrans (← r.getProof) (mkAppN proof hs).headBeta)
    return { hyps, result := s.result, proof }
  match condition? c outcome with
  | none => stuck
  | some (.needed p) =>
    let p := (← reduce c p).expr
    if p.isFalse then return none
    if p.isTrue then stuck
    let some (s, proof) ← after p splits | return none
    return some (← need p s proof)
  | some (.split q) =>
    if splits == 0 then stuck
    -- A case that cannot retire makes the other one a hypothesis.
    match ← after q (splits - 1), ← after (mkNot q) (splits - 1) with
    | none, none => return none
    | some (s, proof), none => return some (← need q s proof)
    | none, some _ =>
      let q := (← reduce c (mkNot q)).expr
      let some (s, proof) ← after q (splits - 1) | return none
      return some (← need q s proof)
    | some (sa, ha), some (sb, hb) =>
    -- A hypothesis of both cases is one of the instruction.
    let both := sa.hyps.filter sb.hyps.contains
    let only (hs : Array Expr) := hs.filter (!both.contains ·)
    let hyps := both ++ (only sa.hyps).map (.forallE `h q · .default)
      ++ (only sb.hyps).map (.forallE `h (mkNot q) · .default)
    withLocalDeclsDND (hyps.map fun p => (`h, p)) fun hs => do
      let proofs (hq : Expr) (wanted : Array Expr) (first : Nat) : Array Expr :=
        let mine := only wanted
        wanted.map fun p => match both.findIdx? (· == p) with
          | some i => hs[i]!
          | none => .app hs[first + (mine.findIdx? (· == p)).getD 0]! hq
      let (result, whole) ← withLocalDeclD `h q fun hq => withLocalDeclD `h (mkNot q) fun hn => do
        let (m, ea, eb) ← merge (← under q hq) (← under (mkNot q) hn) q hq hn
          sa.result sb.result
        let a ← mkEqTrans (mkAppN ha (#[hq] ++ proofs hq sa.hyps both.size)).headBeta (← mkEqSymm ea)
        let b ← mkEqTrans (mkAppN hb (#[hn] ++ proofs hn sb.hyps (both.size + (only sa.hyps).size))).headBeta
          (← mkEqSymm eb)
        return (m, ← mkAppM ``Classical.byCases
          #[← mkLambdaFVars #[hq] a, ← mkLambdaFVars #[hn] b])
      return some { hyps, result, proof := ← mkLambdaFVars hs (← mkEqTrans (← r.getProof) whole) }

/-- Equations that state parts of `x` in terms of `v`, the value of a field that a linker
writes, from the hypotheses `hs`. A part is the value or its offset in a page. -/
def linkedParts (x v : Expr) (hs : Array Expr) : TermElabM (Array Expr) := do
  let type ← inferType v
  let mut proofs := #[]
  let mut todo := #[x]
  let mut seen : Std.HashSet Expr := {}
  while !todo.isEmpty do
    let y := todo.back!
    todo := todo.pop
    if seen.contains y || !y.containsFVar v.fvarId! || y.hasLooseBVars then continue
    seen := seen.insert y
    if y.isAppOf ``HAppend.hAppend && !y.hasAnyFVar (· != v.fvarId!) &&
        (← isDefEq (← inferType y) type) then
      for value in [v, mkApp (mkConst ``pageOffset) v] do
        let goal ← mkFreshExprSyntheticOpaqueMVar (← mkForallFVars hs (← mkEq y value))
        let tac ← `(tactic| (intros; (try simp only [Fits, pageOffset] at *) <;> bv_decide))
        if let some [] ← observing? (Tactic.run goal.mvarId!
            (Tactic.withoutRecover (Tactic.evalTactic tac))) then
          proofs := proofs.push (← mkExpectedTypeHint (mkAppN (← instantiateMVars goal) hs)
            (← mkEq y value))
          break
    else if y.isApp then todo := todo ++ y.getAppArgs
  return proofs

/-- Proves the effect of the root in the theorem `step` of a model with the
constants `names`. The result must satisfy `check`, a predicate of the state. -/
def prove (c : Context) (names : Array Name) (assumptions : Array Expr)
    (check : Option Expr) (step : Name) : TermElabM Bool := do
  let effect := c.model ++ .mkSimple s!"effect_{step.getString!.drop 5}"
  let info ← getConstInfo step
  let env := mkConst ``MemEnv
  let inst ← synthInstance (mkApp (mkConst (c.model ++ `Env)) env)
  let type ← instantiateForall info.type #[env, inst]
  forallTelescope type fun xs eq => do
    let some (_, _, root) := eq.eq? | throwError "not an equation"
    let some name := root.getAppFn.constName? | throwError "no root"
    if (← effectOf? root).isSome then return true
    let mut thms := c.simp.simpTheorems
    for n in names.filter name.isPrefixOf do
      if (← getConstInfo n).isDefinition && !n.isInternal then
        thms ← thms.modifyM 0 (·.addDeclToUnfold n)
    let c ← c.modify fun _ => return thms
    let props := assumptions.map fun a => a.beta #[xs[0]!]
    let decls := props.mapIdx fun i p => (Name.mkSimple s!"a{i + 1}", p)
    withLocalDeclsDND decls fun as => do
      let mut c := c
      for a in as do
        let r ← reduce c (← inferType a)
        c ← c.add (← mkExpectedTypeHint (← r.mkCast a) r.expr)
      -- The value of a field that a linker writes follows the state and the environment.
      if let some v := xs[2]? then
        let parts ← Term.withDeclName effect (linkedParts (← reduce c root).expr v xs[3:])
        for h in parts do c ← c.add h
      let some solved ← solve c { expr := root }
        | throwError "the instruction does not retire in any case"
      let last ← reduce c solved.result
      if let some check := check then
        let state := last.expr.getAppArgs[2]!
        unless (← reduce c (check.beta #[state])).expr.isTrue do return false
      let decls := solved.hyps.mapIdx fun i p => (Name.mkSimple s!"h{i + 1}", p)
      withLocalDeclsDND decls fun hyps => do
        let binders := xs ++ as ++ hyps
        let eq ← mkEq root last.expr
        let type ← mkForallFVars binders eq
        let proof ← mkEqTrans (mkAppN solved.proof hyps).headBeta (← last.getProof)
        let value ← mkLambdaFVars binders (← mkExpectedTypeHint proof eq)
        addDecl <| .thmDecl { name := effect, levelParams := [],
                              type := ← instantiateMVars type, value := ← instantiateMVars value }
        addEffect name effect
        return true

/-- Checks that every effect of the model has the root and the word of an instruction. -/
def checkStated (model : Name) (steps : Array Name) : MetaM Unit := do
  let env ← getEnv
  let roots ← steps.filterMapM fun step => do
    let some (_, _, root) := (← getConstInfo step).type.getForallBody.eq? | return none
    return some root
  for (root, names) in effectExt.getState env do
    unless root.getPrefix == model do continue
    for name in names do
      let some (_, lhs, _) := (← getConstInfo name).type.getForallBody.eq? | continue
      let word := lhs.appArg!
      unless roots.any fun r => r.getAppFn.isConstOf root &&
          (word.hasLooseBVars || word == r.appArg!) do
        throwError "{name} does not state the effect of an instruction of {model}"

/-- `isakit_effects M` proves a theorem `M.effect_<instruction>` for every
instruction of the model `M` that can retire, and adds it to `isakit_exec`. An
instruction that has an effect already keeps it, without the predicates of `assuming`.
`assuming` gives predicates of the state that become hypotheses of every theorem,
as `X86.Running` does for a state with the registers of the System V calling
convention. An instruction that may stay in progress, as a repeated string
instruction does between its iterations, has `X86.Repeating` in its place. -/
syntax (name := effects) "isakit_effects " ident (" assuming " term,+)? : command

elab_rules : command
  | `(isakit_effects $model $[assuming $as?,*]?) => do
  let model := model.getId
  let assumptions : Array Term := (as?.map (·.getElems)).getD #[]
  liftTermElabM do
    let state ← do
      let step ← getConstInfo (model ++ `step)
      forallTelescope step.type fun xs _ => inferType xs[2]!
    let registers ← synthInstance? (mkApp (mkConst ``X86.Registers) state)
    let predicate (n : Name) := registers.map fun inst => mkApp2 (mkConst n) state inst
    let assumptions ← assumptions.mapM fun a => do
      let e ← Term.elabTermEnsuringType a (← mkArrow state (mkSort 0))
      Term.synthesizeSyntheticMVarsNoPostponing
      instantiateMVars e
    let prefixes := #[model, state.getAppFn.constName!.getPrefix]
    let names := (← getEnv).constants.fold (init := #[]) fun names n _ =>
      if prefixes.any (·.isPrefixOf n) then names.push n else names
    -- The instructions that have accesses other than those to a flat memory.
    if (← synthInstance? (mkApp (mkConst (model ++ `Env)) (mkConst ``MemEnv))).isNone then
      throwError "{model} has no instance {model ++ `Env} MemEnv, because it has cuts \
        other than memory accesses"
    -- The defaults of the types of the model are values, such as outcomes.
    let mut c ← mkContext model
    for n in names do
      let .str p "default" := n | continue
      unless p.getString!.startsWith "instInhabited" && (← getEnv).contains p do continue
      let info ← getConstInfo n
      let some value := info.value? | continue
      let lhs ← mkAppOptM ``Inhabited.default #[info.type, mkConst p]
      c ← c.add (← mkExpectedTypeHint (← mkEqRefl lhs) (← mkEq lhs value))
    let steps := names.filter fun n => n.getPrefix == model &&
      n.getString!.startsWith "step_" && !n.getString!.startsWith "step_node"
    checkStated model steps
    let run (step : Name) := do
      let running := (predicate ``X86.Running).toArray ++ assumptions
      if ← prove c names running (predicate ``X86.Registers.ready) step then return
      let repeating := (predicate ``X86.Repeating).toArray ++ assumptions
      discard <| prove c names repeating none step
    for step in steps do
      -- Every instruction has the limit of a declaration.
      tryCatchRuntimeEx (withCurrHeartbeats (run step)) fun e =>
        logWarning m!"{step} has no effect theorem: {e.toMessageData}"

end Isakit.Effect
