import Isakit
import SumPair
import NonZero

open Isakit UserState

/-- The model of `nonzero` runs from the state and the environment in which the
model of `sum_pair` stops, and `sum_pair` keeps the register on which `nonzero`
branches. -/
theorem sum_pair_nonzero (base base' : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.PC = base) :
    let r := SumPair.run base 4 s e
    let r' := NonZero.run base' 1 { r.state with PC := base' } r.env
    r.outcome = .Retired ∧ r'.outcome = .Retired ∧
    r'.state.Branchtypetaken =
      (if (s.R 0#5 == 0#64) = true then s.Branchtypetaken else .BranchType_DIR) := by
  subst h_pc
  simp only [SumPair.run, SumPair.stepi, SumPair.stepAdvance, NonZero.run,
    NonZero.stepi, NonZero.stepAdvance, isakit_exec, SumPair.wf9400002,
    SumPair.wf9400403, SumPair.w8b030042, SumPair.wf9000022, NonZero.wb5000040,
    true_and]
