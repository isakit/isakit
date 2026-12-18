import Lean

/-!
The simp set `isakit_exec` holds the lemmas and simprocs that run a program
in a model: the instruction at each offset of the program, the root that
`step` selects for each instruction, the answers of the memory environment,
the arithmetic of the PC, reads of arrays through updates, and the PC after
a branch.
-/

register_simp_attr isakit_exec
