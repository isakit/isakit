import Lean

/-!
The simp set `isakit_exec` holds the lemmas that run a program in a model: the
instruction at each offset of the program, the root that `step` selects for
each instruction, the answers of the memory environment, and the arithmetic
of the PC.
-/

register_simp_attr isakit_exec
