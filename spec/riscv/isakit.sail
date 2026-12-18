// Roots for isakit: one instruction executed from its encoding.

/*! Ends an instruction that does not retire, with its result. */
val isakit_unretired : forall ('a : Type). unit -> 'a

/*!
Decodes and executes a 32-bit instruction. A retired instruction advances
the program counter, and any other result ends the instruction through
`isakit_unretired`.
*/
val isakit_instruction : bits(32) -> unit
function isakit_instruction(w) = {
  nextPC = PC + 4;
  match execute(ext_decode(w)) {
    Retire_Success() => tick_pc(),
    _ => isakit_unretired(),
  }
}
