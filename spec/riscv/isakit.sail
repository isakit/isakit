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
Executes an instruction, and the instruction it executes as when it is one
that executes as another, as the step of the model does, which treats a
second such redirection as an internal error.
*/
val isakit_execute : instruction -> ExecutionResult
function isakit_execute(i) =
  try {
    match execute(i) {
      ExecuteAs(other) => match execute(other) {
        ExecuteAs(_) => isakit_model_error(),
        result => result,
      },
      result => result,
    }
  } catch {
    _ => isakit_model_error(),
  }

/*!
Whether an instruction that enters a wait state retires at once instead, as
the configuration chooses for each reason of the wait.
*/
val isakit_wait_is_nop : WaitReason -> bool
function isakit_wait_is_nop(wr) =
  match wr {
    WAIT_WFI => config platform.wfi_is_nop,
    WAIT_WRS_STO => config extensions.Zawrs.sto.is_nop,
    WAIT_WRS_NTO => config extensions.Zawrs.nto.is_nop,
  }

/*!
Ends an instruction with its result. A retired instruction advances the
program counter, as does one that enters a wait state that the configuration
makes a no-op. An instruction that traps, including one that is illegal,
ends through `isakit_trap` with the instruction bits as the trap value of an
illegal one, and any other result ends it through `isakit_unretired`.
*/
val isakit_finish : (ExecutionResult, xlenbits) -> unit
function isakit_finish(result, bits) =
  match result {
    Retire_Success() => tick_pc(),
    Enter_Wait(wr) if isakit_wait_is_nop(wr) => tick_pc(),
    Trap(_, c, _) => isakit_trap(exceptionType_bits(c.trap), c.excinfo),
    Illegal_Instruction() => isakit_trap(exceptionType_bits(E_Illegal_Instr()), bits),
    Virtual_Instruction() => isakit_trap(exceptionType_bits(E_Virtual_Instr()), bits),
    _ => isakit_unretired(),
  }

/*! Decodes and executes a 32-bit instruction. */
val isakit_instruction : bits(32) -> unit
function isakit_instruction(w) = {
  let i = ext_decode(w);
  if is_landing_pad_expected() & not(is_lpad_instruction(i)) then
    isakit_finish(trap(make_landing_pad_exception()), zero_extend(w))
  else {
    nextPC = PC + 4;
    isakit_finish(isakit_execute(i), zero_extend(w))
  }
}

/*!
Decodes and executes the compressed instruction in the low 16 bits of a word,
whose other bits the root ignores. Without Zca the instruction is illegal.
*/
val isakit_compressed : bits(32) -> unit
function isakit_compressed(w) = {
  let h = w[15 .. 0];
  if is_landing_pad_expected() then
    isakit_finish(trap(make_landing_pad_exception()), zero_extend(h))
  else if currentlyEnabled(Ext_Zca) then {
    nextPC = PC + 2;
    isakit_finish(isakit_execute(ext_decode_compressed(h)), zero_extend(h))
  } else isakit_finish(Illegal_Instruction(), zero_extend(h))
}
