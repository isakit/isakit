import Isakit.AArch64
import Isakit.Effect
import Isakit.X86

/-!
The tactic `isakit_step`, which runs an instruction in a goal of `Reaches`. It
uses the theorems of `isakit_effects` about the model and the hypotheses of the
goal, and keeps the assertion about the memory up to date.
-/

namespace Isakit

theorem Reaches.step_code {σ : Type} {c f : Code σ} {post : σ × MemEnv → Prop}
    {x y : σ × MemEnv} (hc : c.Contains f) (h : f x = some y)
    (h' : Reaches c post y) : Reaches c post x :=
  .step (hc _ _ h) h'

theorem X86.canonical_of_lt {a : BitVec 64} (h : a < 0x800000000000#64) :
    canonical a = true := by
  unfold canonical
  bv_decide

theorem MemEnv.Satisfies.ite {c : Prop} [Decidable c] {e e' : MemEnv} {P : Assertion}
    (h : e ⊨ P) (h' : e' ⊨ P) : (if c then e else e') ⊨ P := by
  split
  · exact h
  · exact h'

section
variable {e : MemEnv} {a : BitVec 64} {w : Nat} {R : Assertion}

theorem MemEnv.Satisfies.load' {v : BitVec w} {writable : Bool}
    (h : e ⊨ pointsTo a w v writable ⋆ R) (hw : w % 8 = 0) (hw' : w ≤ 8 * 2 ^ 64) :
    e.mem.read a w = v ∧ e.loaded a w = e := h.load hw hw'

theorem MemEnv.Satisfies.store' {v : BitVec w} (h : e ⊨ (a ↦[w] v) ⋆ R)
    (v' : BitVec w) (hw' : w ≤ 8 * 2 ^ 64) : e.stored a w v' ⊨ (a ↦[w] v') ⋆ R :=
  h.store v' hw'

theorem MemEnv.Satisfies.of_owned' {n : Nat} (h : e ⊨ owned a n ⋆ R)
    (hn : 8 * n = w) (hw' : w ≤ 8 * 2 ^ 64) : ∃ v : BitVec w, e ⊨ (a ↦[w] v) ⋆ R := by
  obtain rfl : w / 8 = n := by omega
  exact h.of_owned (by omega) hw'

theorem MemEnv.Satisfies.load_owned {n : Nat} (h : e ⊨ owned a n ⋆ R) (w : Nat)
    (hn : 8 * n = w) (hw' : w ≤ 8 * 2 ^ 64) : e.loaded a w = e :=
  let ⟨_, h⟩ := h.of_owned' hn hw'
  (h.load (by omega) hw').2

theorem MemEnv.Satisfies.store_owned {n : Nat} (h : e ⊨ owned a n ⋆ R) (v : BitVec w)
    (hn : 8 * n = w) (hw' : w ≤ 8 * 2 ^ 64) : e.stored a w v ⊨ (a ↦[w] v) ⋆ R :=
  let ⟨_, h⟩ := h.of_owned' hn hw'
  h.store v hw'

end

/-- Proves a condition of an instruction. `macro_rules` add ways to prove one. -/
syntax "isakit_side" : tactic

macro_rules
  | `(tactic| isakit_side) => `(tactic| first
      | assumption
      | (intros; repeat' apply And.intro) <;> first
        | assumption
        | (apply X86.canonical_of_lt; simp only [X86.User] at *; bv_omega)
        | bv_omega
        | bv_decide (config := { timeout := 5 }))

/-- Proves that two addresses are equal, as those of a scaled index and a shift. -/
macro "isakit_address" : tactic => `(tactic| bv_decide (config := { timeout := 2 }))

namespace Step

open Lean Meta Elab Tactic

/-- The result of `x`, or none if it fails or reaches the recursion limit, which
`observing?` does not catch. -/
def attempt? {α : Type} (x : TacticM α) : TacticM (Option α) := do
  let saved ← saveState
  tryCatchRuntimeEx (some <$> x) fun e => do
    if e.isMaxHeartbeat then throw e
    saved.restore
    return none

/-- Whether `e` is a register of a state, an element of an array of registers, or a
value in memory. -/
def isRegister (env : Environment) (e : Expr) : Bool :=
  e.isAppOf ``Memory.read || match e.getAppFn.constName?.bind env.getProjectionFnInfo? with
  | some info => !info.fromClass
  | none => false

/-- The simp context of the lemmas that run the code of a model, and of the
hypotheses other than `skip`. -/
def context (model : Name) (skip : FVarId := ⟨.anonymous⟩) : MetaM Effect.Context := do
  let c ← Effect.mkContext model
  let mut thms := c.simp.simpTheorems
  for n in [`code, `stepi, `stepAdvance] do
    if (← getEnv).contains (model ++ n) then
      thms ← thms.modifyM 0 (·.addDeclToUnfold (model ++ n))
  let mut c ← c.modify fun _ => return thms
  let base := c
  for d in ← getLCtx do
    if d.isImplementationDetail || d.fvarId == skip then continue
    let type ← instantiateMVars d.type
    unless ← isProp type do continue
    if type.isForall || [``MemEnv.Satisfies, ``Code.Contains].any type.isAppOf then continue
    let mut type := type
    let mut proof := d.toExpr
    -- An equation rewrites a register, and otherwise its left side.
    if let some (_, lhs, rhs) := type.eq? then
      if isRegister (← getEnv) rhs && !isRegister (← getEnv) lhs then
        type ← mkEq rhs lhs
        proof ← mkEqSymm proof
      else if lhs.isFVar && (rhs.isFVar || rhs.containsFVar lhs.fvarId!) then continue
    let r ← Effect.reduce base type
    if r.expr.isTrue then continue
    c ← c.addFact (← mkExpectedTypeHint (← r.mkCast proof) r.expr) r.expr
  -- The conditions of the linker, in the form that the other hypotheses give them.
  for d in ← getLCtx do
    let some name := (← instantiateMVars d.type).getAppFn.constName? | continue
    unless name.isStr && name.getString! == "Linked" && isStructure (← getEnv) name do continue
    for field in getStructureFields (← getEnv) name do
      let proof ← mkProjection d.toExpr field
      let r ← Effect.reduce c (← inferType proof)
      c ← c.addFact (← mkExpectedTypeHint (← r.mkCast proof) r.expr) r.expr
  return c

/-- The parts of a separating conjunction. -/
partial def parts (p : Expr) : Array Expr :=
  match_expr p with
  | Assertion.sep a b => parts a ++ parts b
  | Assertion.emp => #[]
  | _ => #[p]

/-- Reduces `x`, with an error that explains hypotheses that do not simplify. -/
def reduce (c : Effect.Context) (x : Expr) : MetaM Simp.Result :=
  tryCatchRuntimeEx (Effect.reduce c x) fun ex => do
    let text ← ex.toMessageData.toString
    if (text.splitOn "maximum recursion depth").length > 1 then
      throwError "isakit_step: simp does not terminate, and equations among the hypotheses \
        may rewrite in a circle"
    throw ex

/-- The equation that `simp` proves of `x`, with the type that it states. -/
def normal (c : Effect.Context) (x : Expr) : MetaM (Expr × Expr) := do
  let r ← Step.reduce c x
  return (r.expr, ← mkExpectedTypeHint (← r.getProof) (← mkEq x r.expr))

/-- A part of the memory of an environment at the front of its assertion. -/
structure Front where
  /-- The hypothesis that describes the memory. -/
  hyp : FVarId
  /-- A proof that the environment satisfies the part and a rest. -/
  proof : Expr
  /-- Whether the value of the part is known. -/
  valued : Bool

/-- Proves `type` with a tactic. An error of the tactic is an error here and does
not leave the goal admitted. -/
def proveBy (type : Expr) (tac : TSyntax `tactic) : TacticM Expr := do
  let g ← mkFreshExprSyntheticOpaqueMVar type
  let [] ← Tactic.run g.mvarId! (Tactic.withoutRecover (evalTactic tac))
    | throwError "isakit_step: cannot prove {type}"
  let g ← instantiateMVars g
  if g.hasSorry then throwError "isakit_step: cannot prove {type}"
  return g

/-- Finds the part of the memory of `e` that holds the `w` bits at `a`, which a
store may change when `write` holds. -/
def focus (c : Effect.Context) (e a w : Expr) (write : Bool) : TacticM Front :=
  withMainContext do
  let some width ← getNatValue? (← instantiateMVars w)
    | throwError "isakit_step: the width {w} is not a literal"
  let hyps ← (← getLCtx).foldlM (init := #[]) fun hyps d => do
    let type ← instantiateMVars d.type
    return if type.isAppOfArity ``MemEnv.Satisfies 2 && type.getArg! 0 == e then
      hyps.push (d, type.getArg! 1) else hyps
  if hyps.isEmpty then
    throwError "isakit_step: no hypothesis describes the memory of {e}"
  let (a', ha) ← normal c a
  let address? (p : Expr) : MetaM (Option Expr) := do
    let is (n : Expr) (k : Nat) := return (← getNatValue? (← whnfR n)) == some k
    match_expr p with
    | pointsTo b n _ _ => return if ← is n width then some b else none
    | owned b n => return if ← is n (width / 8) then some b else none
    | _ => return none
  -- An address with the same normal form comes before one that arithmetic shows
  -- to be equal.
  let mut readOnly : Option Expr := none
  for way in [`simp, `omega, `decide] do
    for (h, assertion) in hyps do
      let ps := parts assertion
      for i in [0:ps.size] do
        let some b ← address? ps[i]! | continue
        let (b', hb) ← normal c b
        let eq? ← if b' == a' then some <$> (do mkEqTrans ha (← mkEqSymm hb))
          else match way with
            | `simp => pure none
            | `omega => observing? (do proveBy (← mkEq a b) (← `(tactic| bv_omega)))
            | _ => observing? (do proveBy (← mkEq a b) (← `(tactic| isakit_address)))
        let some eq := eq? | continue
        let mut part := ps[i]!
        if write && part.isAppOf ``pointsTo then
          let (flag, _) ← normal c (part.getArg! 3)
          unless flag.isConstOf ``Bool.true do
            readOnly := readOnly <|> some part
            continue
          part := mkAppN part.getAppFn (part.getAppArgs.set! 3 flag)
        let rest ← match (ps.eraseIdxIfInBounds i).toList with
          | [] => pure (mkConst ``Assertion.emp)
          | p :: l => l.foldlM (init := p) fun q p => mkAppM ``Assertion.sep #[q, p]
        let front (p x : Expr) := mkAppM ``Assertion.sep
          #[mkAppN p.getAppFn (p.getAppArgs.set! 0 x), rest]
        let order ← proveBy (← mkEq assertion (← front ps[i]! b)) (← `(tactic| ac_rfl))
        let mut moved ← mkAppM ``MemEnv.Satisfies.cast #[h.toExpr, order]
        if part != ps[i]! then
          let (_, hf) ← normal c (ps[i]!.getArg! 3)
          let motive ← withLocalDeclD `x (mkConst ``Bool) fun x => do
            let p := mkAppN part.getAppFn (part.getAppArgs.set! 3 x)
            mkLambdaFVars #[x] (← mkAppM ``MemEnv.Satisfies #[e, ← front p b])
          moved ← mkEqMP (← mkCongrArg motive hf) moved
        let motive ← withLocalDeclD `x (← inferType a) fun x => do
          mkLambdaFVars #[x] (← mkAppM ``MemEnv.Satisfies #[e, ← front part x])
        let proof ← mkEqMPR (← mkCongrArg motive eq) moved
        let proof ← mkExpectedTypeHint proof (motive.beta #[a])
        return { hyp := h.fvarId, proof, valued := part.isAppOf ``pointsTo }
  if let some part := readOnly then
    throwError "isakit_step: a store writes{indentExpr part}\nwhich is not writable"
  let assertions := MessageData.joinSep (hyps.toList.map fun (_, a) => indentExpr a) "\nand"
  throwError "isakit_step: no part of{assertions}\nholds the {width} bits at{indentExpr a'}"

/-- The accesses `name e a w ...` in `x` to the memory of a variable `e`. -/
def accesses (name : Name) (arity : Nat) (x : Expr) : Array Expr := Id.run do
  let mut found := #[]
  let mut todo := #[x]
  let mut seen : Std.HashSet Expr := {}
  while !todo.isEmpty do
    let y := todo.back!
    todo := todo.pop
    if seen.contains y then continue
    seen := seen.insert y
    if y.isAppOfArity name arity && !y.hasLooseBVars then
      found := found.push y
    todo := match y with
      | .app f a => todo.push f |>.push a
      | .lam _ t b _ | .forallE _ t b _ => todo.push t |>.push b
      | .letE _ t v b _ => todo.push t |>.push v |>.push b
      | .mdata _ b | .proj _ _ b => todo.push b
      | _ => todo
  return found

/-- The name of the hypotheses about loads, which the step clears. -/
def factName : Name := `_isakit_load

def note (name : Name) (proof : Expr) (type? : Option Expr := none) : TacticM FVarId := do
  let type ← withMainContext do match type? with
    | some t => pure t
    | none => instantiateMVars (← inferType proof)
  let (h, goal) ← (← (← getMainGoal).assert name type proof).intro1P
  replaceMainGoal [goal]
  return h

/-- Proves that the bytes of an access have its width. -/
def bytes (width : Nat) : MetaM Expr := do
  mkDecideProof (← mkEq (← mkAppM ``HMul.hMul #[mkNatLit 8, mkNatLit (width / 8)]) (mkNatLit width))

/-- Adds what the hypotheses tell about the loads in `x`. -/
def loads (c : Effect.Context) (x : Expr) (done : Array Expr) : TacticM (Array Expr) := do
  let mut done := done
  let reads := (accesses ``Memory.read 3 x).filterMap fun r =>
    match_expr r with
    | Memory.read m a w => match_expr m with
      | MemEnv.mem e => some (mkApp3 (mkConst ``MemEnv.loaded) e a w)
      | _ => none
    | _ => none
  for l in reads ++ accesses ``MemEnv.loaded 3 x do
    if done.contains l then continue
    done := done.push l
    let #[e, a, w] := l.getAppArgs | continue
    unless e.isFVar do continue
    let f ← focus c e a w false
    let side ← withMainContext do
      let some width ← getNatValue? w | throwError "isakit_step: the width {w} is not a literal"
      return (← if f.valued then mkDecideProof (← mkEq (← mkAppM ``HMod.hMod #[w, mkNatLit 8]) (mkNatLit 0))
          else bytes width,
        ← mkDecideProof (← mkAppM ``LE.le #[mkNatLit width, toExpr (8 * 2 ^ 64)]))
    if f.valued then
      let both ← withMainContext do mkAppM ``MemEnv.Satisfies.load' #[f.proof, side.1, side.2]
      discard <| note factName (← withMainContext do mkAppM ``And.left #[both])
      discard <| note factName (← withMainContext do mkAppM ``And.right #[both])
    else
      discard <| note factName (← withMainContext do
        mkAppM ``MemEnv.Satisfies.load_owned #[f.proof, w, side.1, side.2])
  return done

/-- The subterms of `x`, from the outside. -/
def subterms (x : Expr) : Array Expr := Id.run do
  let mut found := #[]
  let mut todo := #[x]
  let mut seen : Std.HashSet Expr := {}
  while !todo.isEmpty do
    let y := todo.back!
    todo := todo.pop
    if seen.contains y then continue
    seen := seen.insert y
    if y.isApp && !y.hasLooseBVars then found := found.push y
    todo := match y with
      | .app f a => todo.push f |>.push a
      | .mdata _ b | .proj _ _ b => todo.push b
      | _ => todo
  return found

/-- Proves that an environment that differs from the one of `h` by choices has the
same memory. -/
partial def sameMemory (env : Expr) (h : Expr) : MetaM (Option Expr) := do
  match_expr env with
  | MemEnv.chosen e =>
    let some h ← sameMemory e h | return none
    mkAppM ``MemEnv.Satisfies.chosen #[h]
  | ite _ c i a b =>
    let some ha ← sameMemory a h | return none
    let some hb ← sameMemory b h | return none
    mkAppOptM ``MemEnv.Satisfies.ite #[c, i, none, none, none, ha, hb]
  | _ => return if (← instantiateMVars (← inferType h)).getArg! 0 == env then some h else none

/-- Rewrites the environment of the goal, which stores and choices change, to a
variable whose memory the hypotheses describe. -/
partial def settle (ctx : Effect.Context) : TacticM Unit := do
  let goal ← getMainGoal
  let some env ← goal.withContext do
      let target ← instantiateMVars (← goal.getType)
      let_expr Prod.mk _ _ _ e := target.appArg! | return none
      return some e
    | return
  if env.isFVar then return
  -- The first change of a variable.
  let ops := (subterms env).filter fun x =>
    [``MemEnv.stored, ``MemEnv.loaded, ``MemEnv.chosen].any x.isAppOf && x.getAppArgs[0]!.isFVar
  let choices := (subterms env).all fun x =>
    ![``MemEnv.stored, ``MemEnv.loaded].any x.isAppOf
  let op ← if choices then pure env else match ops[0]? with
    | some op => pure op
    | none => goal.withContext do throwError "isakit_step: the environment is{indentExpr env}"
  if !choices && (subterms env).any fun x =>
      x.isAppOfArity ``ite 5 && x.appFn!.appFn!.appFn!.appFn!.appArg!.isConstOf ``MemEnv then
    goal.withContext do
      throwError "isakit_step: the memory after the instruction depends on a condition, \
        which a case split decides{indentExpr env}"
  let some e ← if choices then goal.withContext (variable? op) else pure op.getAppArgs[0]?
    | goal.withContext do throwError "isakit_step: the environment is{indentExpr env}"
  -- A hypothesis may describe the changed environment already.
  let described ← goal.withContext do
    (← getLCtx).foldlM (init := #[]) fun facts d => do
      let type ← instantiateMVars d.type
      unless type.isAppOfArity ``MemEnv.Satisfies 2 && type.getArg! 0 == op do return facts
      return facts.push (d.fvarId, d.toExpr)
  let facts ← if !described.isEmpty then pure described else
    if choices then goal.withContext do
      (← getLCtx).foldlM (init := #[]) fun facts d => do
        let type ← instantiateMVars d.type
        unless type.isAppOfArity ``MemEnv.Satisfies 2 && type.getArg! 0 == e do return facts
        let some new ← sameMemory op d.toExpr | return facts
        return facts.push (d.fvarId, new)
    else match op.getAppFn.constName! with
    | ``MemEnv.stored => do
      let #[_, a, w, v] := op.getAppArgs | failure
      let f ← focus ctx e a w true
      goal.withContext do
        let some width ← getNatValue? w | throwError "isakit_step: the width {w} is not a literal"
        let le ← mkDecideProof (← mkAppM ``LE.le #[mkNatLit width, toExpr (8 * 2 ^ 64)])
        let new ← if f.valued then mkAppM ``MemEnv.Satisfies.store' #[f.proof, v, le]
          else mkAppM ``MemEnv.Satisfies.store_owned #[f.proof, v, ← bytes width, le]
        -- A part that is all of the memory has no empty rest.
        let_expr Assertion.sep part rest := (← instantiateMVars (← inferType new)).appArg!
          | return #[(f.hyp, new)]
        unless rest.isConstOf ``Assertion.emp do return #[(f.hyp, new)]
        return #[(f.hyp, ← mkAppM ``MemEnv.Satisfies.cast #[new, ← mkAppM ``Assertion.sep_emp #[part]])]
    | _ =>
      throwError "isakit_step: the hypotheses do not describe the load{indentExpr op}"
  -- The new environment is a variable with the name of the one before it.
  let (next, names) ← goal.withContext do
    let mut type ← instantiateMVars (← goal.getType)
    for (_, new) in facts.reverse do
      type ← mkArrow (← instantiateMVars (← inferType new)) type
    let name ← e.fvarId!.getUserName
    let next ← mkFreshExprSyntheticOpaqueMVar
      (mkForall name .default (← inferType op) (← kabstract type op))
    goal.assign (mkAppN next (#[op] ++ facts.map (·.2)))
    return (next.mvarId!, name :: (← facts.toList.mapM (·.1.getUserName)))
  let mut next := next
  for (h, _) in facts do next ← next.tryClear h
  let (_, goal) ← next.introN names.length names
  replaceMainGoal [← goal.tryClear e.fvarId!]
  settle ctx
where
  /-- The environment that `x` starts from. -/
  variable? (x : Expr) : MetaM (Option Expr) := do
    match_expr x with
    | MemEnv.chosen e => variable? e
    | ite _ _ _ a _ => variable? a
    | _ => return if x.isFVar then some x else none

/-- Runs the instruction at the PC. -/
def step (simps : Array Expr) : TacticM (List MVarId) := withMainContext do
  let target ← instantiateMVars (← getMainTarget)
  let target := target.consumeMData
  replaceMainGoal [← (← getMainGoal).replaceTargetDefEq target]
  let_expr Reaches _ c _ _ := target | throwError "isakit_step: the goal is not a run of code"
  let isModel (f : Expr) := (f.getAppFn.constName?.map (·.getString! == "code")).getD false
  -- `c` itself, and the codes that the hypotheses say are in it.
  let mut codes := #[]
  if isModel c then codes := codes.push (c, ← mkAppM ``Code.Contains.refl #[c])
  for d in ← getLCtx do
    let type ← instantiateMVars d.type
    if type.isAppOfArity ``Code.Contains 3 && type.getArg! 1 == c && isModel (type.getArg! 2) then
      codes := codes.push (type.getArg! 2, d.toExpr)
  if codes.isEmpty then
    throwError "isakit_step: no hypothesis states that{indentExpr c}\ncontains the code of a model"
  let mut failures := #[]
  for (f, hc) in codes do
    let saved ← saveState
    try return ← stepCode f hc
    catch ex =>
      failures := failures.push ex.toMessageData
      saved.restore
  throwError MessageData.joinSep failures.toList "\n"
where
  stepCode (f hc : Expr) : TacticM (List MVarId) := do
    let some model := f.getAppFn.constName?.map Name.getPrefix | failure
    let contextNow : TacticM Effect.Context := withMainContext do
      simps.foldlM (init := ← context model) fun ctx h => ctx.add h
    let outer := (← (← getMainGoal).getDecl).lctx
    let mut ctx ← contextNow
    settle ctx
    let run ← withMainContext do
      return mkApp f (← instantiateMVars (← getMainTarget)).appArg!
    let mut sides := []
    let mut done := #[]
    let mut r : Simp.Result := { expr := run }
    -- Theorems about the effect of the instruction, once its conditions hold.
    let mut effects := #[]
    for _ in [0:16] do
      let ctx' ← withMainContext do effects.foldlM (init := ctx) fun ctx h => ctx.add h
      let r' ← withMainContext do Step.reduce ctx' r.expr
      let stuck := r'.expr == r.expr
      r ← withMainContext do r.mkEqTrans r'
      let before := done.size
      done ← loads ctx r.expr done
      if done.size != before then
        ctx ← contextNow
        continue
      if r.expr.isAppOfArity ``some 2 then
        let y := r.expr.appArg!
        withMainContext do
          let h ← mkExpectedTypeHint (← r.getProof) (← mkEq run r.expr)
          let target ← instantiateMVars (← getMainTarget)
          let next ← mkFreshExprSyntheticOpaqueMVar (mkApp target.appFn! y)
          (← getMainGoal).assign (← mkAppM ``Reaches.step_code #[hc, h, next])
          replaceMainGoal [next.mvarId!]
        settle ctx
        tidy outer
        return (← getMainGoal) :: sides
      let some (root, thm) ← withMainContext do effect? r.expr
        | let some h ← withMainContext do decidePC? model r.expr | undecided model r.expr
          effects := effects.push h
          continue
      if stuck && !effects.isEmpty then
        throwError "isakit_step: the effect{indentExpr thm}\ndoes not apply to{indentExpr root}"
      -- The theorem for this state, with a proof of each of its hypotheses.
      let mut thm := thm
      repeat
        let type ← withMainContext do whnfR (← inferType thm)
        let .forallE _ p _ _ := type | break
        let mut (q, hq) ← withMainContext do normal ctx p
        let before := done.size
        done ← loads ctx q done
        if done.size != before then
          ctx ← contextNow
          (q, hq) ← withMainContext do normal ctx p
        let proof ← withMainContext do
          if q.isTrue then return ← mkOfEqTrue hq
          if q.isFalse then
            throwError "isakit_step: the instruction does not retire, since this is false{indentExpr p}"
          let g ← match ← attempt? (do proveBy q (← `(tactic| isakit_side))) with
            | some proof => pure proof
            | none => mkFreshExprSyntheticOpaqueMVar q (tag := `side)
          mkEqMPR hq g
        if let some g := proof.getAppArgs.back? then
          if g.isMVar then sides := sides ++ [g.mvarId!]
        thm := mkApp thm proof
      effects := effects.push thm
    throwError "isakit_step: the result is{indentExpr r.expr}"
  /-- The first root in `x` with a theorem about its effect, and the theorem for
  its state and environment. -/
  effect? (x : Expr) : MetaM (Option (Expr × Expr)) := do
    for sub in subterms x do
      if let some thm ← Effect.effectOf? sub then return some (sub, thm)
    return none
  /-- Decides a condition of the PC by arithmetic, and returns the equation of the
  case. -/
  decidePC? (model : Name) (x : Expr) : TacticM (Option Expr) := do
    for sub in subterms x do
      unless sub.isAppOfArity (model ++ `fetch) 1 do continue
      for y in subterms sub.appArg! do
        let_expr ite α p i a b := y | continue
        if let some h ← observing? (do proveBy p (← `(tactic| bv_omega))) then
          return some (← mkAppOptM ``ite_eq_left #[p, i, h, α, a, b])
        if let some h ← observing? (do proveBy (mkNot p) (← `(tactic| bv_omega))) then
          return some (← mkAppOptM ``ite_eq_right #[p, i, h, α, a, b])
    return none
  /-- Fails with what is known of the instruction that does not run. -/
  undecided {α : Type} (model : Name) (x : Expr) : TacticM α := withMainContext do
    for sub in subterms x do
      if sub.isAppOfArity (model ++ `fetch) 1 then
        if (← getBitVecValue? sub.appArg!).isSome then
          throwError "isakit_step: {model} has no instruction at the offset {sub.appArg!}"
        throwError "isakit_step: the hypotheses do not decide which instruction of {model} \
          is at the offset{indentExpr sub.appArg!}"
    if let some root := (subterms x).find? fun y => y.getAppNumArgs == 5 &&
        (y.getAppFn.constName?.map fun n => n.getPrefix == model && n.getString! != "step").getD false then
      throwError "isakit_step: {root.getAppFn.constName!} has no effect theorem, which \
        `isakit_effects {model}` proves for an instruction that retires"
    if (← getEnv).contains (model ++ `Linked) &&
        (subterms x).any (·.getAppFn.isConstOf (model ++ `step)) then
      throwError "isakit_step: no hypothesis {model ++ `Linked} states that a linker can write \
        the symbol that the instruction refers to"
    throwError "isakit_step: no instruction of {model} is at the PC"
  /-- Clears what the step added other than the memory. -/
  tidy (outer : LocalContext) : TacticM Unit := do
    let goal ← getMainGoal
    let extra ← goal.withContext do
      return (← getLCtx).foldl (init := #[]) fun hs d =>
        if outer.contains d.fvarId || d.isImplementationDetail then hs
        else if d.userName == factName then hs.push d.fvarId else hs
    let goal ← goal.tryClearMany extra
    -- Environments that a later one with the same name hides, unless a field uses
    -- one of their choices.
    let old ← goal.withContext do
      let lctx ← getLCtx
      return lctx.foldl (init := #[]) fun hs d =>
        let hidden := (lctx.findFromUserName? d.userName).any (·.fvarId != d.fvarId)
        if hidden && d.type.isConstOf ``MemEnv then hs.push d.fvarId else hs
    replaceMainGoal [← goal.tryClearMany old]

/-- Simplifies the goal or the hypotheses `hs` with `isakit_exec`,
`isakit_effect`, and the other hypotheses, which it brings to the same form. -/
syntax "isakit_simp" (" at" (ppSpace colGt ident)+)? : tactic

elab_rules : tactic
  | `(tactic| isakit_simp) => withMainContext do
    let goal ← getMainGoal
    let type ← instantiateMVars (← goal.getType)
    let r ← Step.reduce (← context .anonymous) type
    if r.expr.isTrue then
      goal.assign (← mkOfEqTrue (← mkExpectedTypeHint (← r.getProof) (← mkEq type r.expr)))
      replaceMainGoal []
    else
      replaceMainGoal [← applySimpResultToTarget goal type r]
  | `(tactic| isakit_simp at $hs*) => for h in hs do withMainContext do
    let h ← getFVarId h
    let c ← context .anonymous h
    let type ← instantiateMVars (← h.getType)
    let r ← Step.reduce c type
    if let some (_, goal) ← applySimpResultToLocalDecl (← getMainGoal) h r false then
      replaceMainGoal [goal]
    else replaceMainGoal []

/-- Proves a condition on the index of a register, such as `i ∉ [0#5, 1#5]`, from
other conditions on it. -/
macro "isakit_index" : tactic => `(tactic| first
  | assumption
  | decide
  | bv_omega
  | (simp only [List.mem_cons, List.not_mem_nil, or_false, not_or] at *; bv_omega))

theorem ite_eq_of_cases {α : Type} {p : Prop} [Decidable p] {a b c : α} (h : p → a = c)
    (h' : ¬p → b = c) : (if p then a else b) = c := by
  split <;> simp_all

theorem eq_ite_of_cases {α : Type} {p : Prop} [Decidable p] {a b c : α} (h : p → c = a)
    (h' : ¬p → c = b) : c = if p then a else b := by
  split <;> simp_all

mutual

/-- Proves `f i = g i`, where `f` may have updates, in up to `fuel` steps that do not
lead to the terms `seen`. -/
partial def closeUpdates (goal : MVarId) (fuel : Nat) (seen : Array Expr) :
    TacticM Unit := do
  let goals ← Tactic.run goal (evalTactic (← `(tactic| (
    intros
    try simp only [isakit_exec, update_apply]
    repeat' first
      | (intro _)
      | refine ite_eq_of_cases (fun _ => ?_) (fun _ => ?_)
      | refine eq_ite_of_cases (fun _ => ?_) (fun _ => ?_)
      | (exfalso; isakit_index)
      | split))))
  for g in goals do closeUnchanged g fuel seen

/-- Proves `f i = g i` with the hypotheses that state such equations for some of the
indices and do not lead to the terms `seen`. Without one, both sides may apply the same
function to registers that are equal. -/
partial def closeUnchanged (goal : MVarId) (fuel : Nat) (seen : Array Expr) :
    TacticM Unit := goal.withContext do
  let run (goal : MVarId) (tac : TSyntax `tactic) : TacticM Bool :=
    return (← attempt? do
      let [] ← Tactic.run goal (Tactic.withoutRecover (evalTactic tac)) | failure).isSome
  if ← run goal (← `(tactic| first | rfl | (exfalso; isakit_index) | (subst_vars; rfl))) then return
  let type ← instantiateMVars (← goal.getType)
  let failed {α : Type} : TacticM α :=
    throwError "isakit_unchanged: no hypothesis proves{indentExpr type}"
  let some (_, lhs, rhs) := type.eq? | failed
  if fuel == 0 then failed
  let mut seen := seen.push lhs
  for d in ← getLCtx do
    if d.isImplementationDetail || !(← isProp d.type) then continue
    let (args, _, body) ← forallMetaTelescope (← instantiateMVars d.type)
    let some (_, a, b) := body.eq? | continue
    let saved ← saveState
    if (← attempt? (isDefEq a lhs)) == some true then
      let mut proved := true
      for arg in args do
        unless ← arg.mvarId!.isAssigned do
          proved ← pure proved <&&> run arg.mvarId! (← `(tactic| isakit_index))
      let b ← instantiateMVars b
      if proved && !seen.contains b then
        let proof? ← attempt? do
          let next ← mkFreshExprSyntheticOpaqueMVar (← mkEq b rhs)
          closeUpdates next.mvarId! (fuel - 1) seen
          mkEqTrans (← instantiateMVars (mkAppN d.toExpr args)) next
        if let some proof := proof? then
          goal.assign proof
          return
        seen := seen.push b
    saved.restore
  -- Parts of registers are equal when the registers are.
  let (.app f x, .app g y) := (lhs, rhs) | failed
  unless ← withReducible (isDefEq f g) do failed
  let next ← mkFreshExprSyntheticOpaqueMVar (← mkEq x y)
  unless (← attempt? (closeUnchanged next.mvarId! fuel #[])).isSome do failed
  goal.assign (← mkCongrArg f next)

end

/-- Proves that registers do not change, in a goal such as
`∀ i, i ∉ [0#5, 1#5] → s'.R i = s.R i`. The state may have updates of the other
registers, and hypotheses may state the same about the states before it. -/
elab "isakit_unchanged" : tactic => do
  closeUpdates (← getMainGoal) 8 #[]
  replaceMainGoal []

/-- Proves that a state preserves the registers that calls preserve, from the updates
of the state and hypotheses about the states before it. -/
macro "isakit_preserved" : tactic => `(tactic| (
  constructor <;> first
    | rfl
    | assumption
    | (isakit_simp; done)
    | isakit_unchanged))

/-- `isakit_step` runs the instruction at the PC in a goal `Reaches c post (s, e)`,
where `c` is the code of a model or contains it by a hypothesis. The model needs
its `isakit_effects`. Conditions of the instruction that `isakit_side` does not
prove become goals after the main one. `isakit_step n` runs `n` instructions, and
`[h, ...]` adds equations. -/
syntax "isakit_step" (ppSpace num)? (" [" term,* "]")? : tactic

elab_rules : tactic
  | `(tactic| isakit_step $[$n]? $[[$hs,*]]?) => do
    let count := (n.map (·.getNat)).getD 1
    let mut sides := []
    let rest := (← getGoals).tail
    for i in [0:count] do
      let simps ← withMainContext do
        ((hs.map (·.getElems)).getD #[]).mapM fun h => do
          let e ← Term.elabTerm h none
          Term.synthesizeSyntheticMVarsNoPostponing
          instantiateMVars e
      let goals ← try step simps
        catch ex =>
          if count == 1 then throw ex
          throwError "step {i + 1} of {count}: {ex.toMessageData}"
      sides := sides ++ goals.tail
      setGoals [goals.head!]
    setGoals ((← getGoals) ++ sides ++ rest)

end Step

end Isakit
