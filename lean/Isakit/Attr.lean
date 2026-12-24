import Lean

/-!
The simp set `isakit_exec` holds the lemmas and simprocs that run a program
in a model: the instruction at each offset of the program, the root that
`step` selects for each instruction, the answers of the memory environment,
the arithmetic of the PC, reads of arrays through updates, and the PC after
a branch.
-/

register_simp_attr isakit_exec

/-!
The simp set `isakit_effect` holds the lemmas and simprocs that, with those of
`isakit_exec`, reduce an instruction to its effect on the state.
-/

register_simp_attr isakit_effect

/-!
The simp set `isakit_assume` holds lemmas whose hypotheses the command
`isakit_effects` assumes, as conditions that a program satisfies.
-/

register_simp_attr isakit_assume
