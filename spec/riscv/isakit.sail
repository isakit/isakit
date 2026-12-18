// Roots for isakit: one instruction executed from its encoding.

/*! Ends an instruction that does not retire for a reason other than a trap. */
val isakit_unretired : forall ('a : Type). unit -> 'a

/*!
Ends an instruction that traps, with the exception code of the trap and the
value the trap writes to the trap value register.
*/
val isakit_trap : forall ('a : Type). (exc_code, xlenbits) -> 'a

/*!
Ends an instruction for which the model raises one of its own exceptions,
such as an internal error or a reserved behavior that it treats as fatal.
*/
val isakit_model_error : forall ('a : Type). unit -> 'a

/*!
Decodes and executes a 32-bit instruction. A retired instruction advances
the program counter. An instruction that traps, including one that is
illegal, ends through `isakit_trap`, an exception of the model ends it
through `isakit_model_error`, and any other result ends it through
`isakit_unretired`.
*/
val isakit_instruction : bits(32) -> unit
function isakit_instruction(w) = {
  nextPC = PC + 4;
  let result : ExecutionResult = try execute(ext_decode(w)) catch {
    _ => isakit_model_error(),
  };
  match result {
    Retire_Success() => tick_pc(),
    Trap(_, c, _) => isakit_trap(exceptionType_bits(c.trap), c.excinfo),
    Illegal_Instruction() => isakit_trap(exceptionType_bits(E_Illegal_Instr()), zero_extend(w)),
    Virtual_Instruction() => isakit_trap(exceptionType_bits(E_Virtual_Instr()), zero_extend(w)),
    _ => isakit_unretired(),
  }
}
