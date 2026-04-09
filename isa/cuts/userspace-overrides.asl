// Userspace AArch64 overrides.
//
// Flat memory model (identity-mapped, no MMU) and SVC routed to a runtime
// function. Everything else uses the default shared_pseudocode implementations.

// ---------------------------------------------------------------------------
// Flat memory: identity-mapped address translation, no page tables.
// ---------------------------------------------------------------------------

func AArch64_TranslateAddress(va : bits(64), accdesc : AccessDescriptor,
                              aligned : boolean, size : integer) => AddressDescriptor
begin
    var full_addr : FullAddress;
    var memattrs : MemoryAttributes;
    return CreateAddressDescriptor(va, full_addr, memattrs, accdesc);
end;

// ---------------------------------------------------------------------------
// Physical memory: call external runtime functions.
// ---------------------------------------------------------------------------

func PhysMemRead{size : integer{8, 16, 32, 64, 128, 256, 512}}(
                                                    desc : AddressDescriptor,
                                                    accdesc : AccessDescriptor
                                            ) => (PhysMemRetStatus, bits(size))
begin
    let value = asl_mem_read{size}(desc.paddress.address);
    var status : PhysMemRetStatus;
    status.statuscode = Fault_None;
    return (status, value);
end;

func PhysMemWrite{size : integer{8, 16, 32, 64, 128, 256, 512}}(
                                                    desc : AddressDescriptor,
                                                    accdesc : AccessDescriptor,
                                                    value : bits(size)) => PhysMemRetStatus
begin
    asl_mem_write{size}(desc.paddress.address, value);
    var status : PhysMemRetStatus;
    status.statuscode = Fault_None;
    return status;
end;

// Runtime memory primitives (provided externally).
func asl_mem_read{N}(addr : bits(56)) => bits(N)
begin
    return ARBITRARY : bits(N);
end;

func asl_mem_write{N}(addr : bits(56), data : bits(N))
begin
    pass;
end;

// ---------------------------------------------------------------------------
// Syscall: route SVC to external runtime instead of taking an EL1 exception.
// ---------------------------------------------------------------------------

func AArch64_CallSupervisor(immediate : bits(16))
begin
    asl_syscall(immediate);
end;

func asl_syscall(immediate : bits(16))
begin
    pass;
end;

// ---------------------------------------------------------------------------
// System register constants for userspace (EL0) execution.
// Debug is disabled (MDE=0, SS=0, KDE=0, HDE=0).
// ---------------------------------------------------------------------------

let _MDSCR_EL1 : MDSCR_EL1_Type = Zeros{64} as MDSCR_EL1_Type;
accessor MDSCR_EL1() <=> v : MDSCR_EL1_Type
begin
  readonly getter return _MDSCR_EL1; end;
  setter pass; end;
end;

let _OSLSR_EL1 : OSLSR_EL1_Type = Zeros{64} as OSLSR_EL1_Type;
accessor OSLSR_EL1() <=> v : OSLSR_EL1_Type
begin
  readonly getter return _OSLSR_EL1; end;
  setter pass; end;
end;

let _EDSCR : EDSCR_Type = Zeros{32} as EDSCR_Type;
accessor EDSCR() <=> v : EDSCR_Type
begin
  readonly getter return _EDSCR; end;
  setter pass; end;
end;

let DBGEN : Signal = LOW;
let SPIDEN : Signal = LOW;

// ---------------------------------------------------------------------------
// Exceptions: route faults to external runtime instead of modelling the
// full exception dispatch, syndrome generation, and EL switching.
// ---------------------------------------------------------------------------

func AArch64_Abort(fault : FaultRecord)
begin
    asl_abort(fault);
end;

func AArch32_Abort(fault : FaultRecord)
begin
    asl_abort(fault);
end;

func asl_abort(fault : FaultRecord)
begin
    pass;
end;

noreturn func AArch64_TakeException(target_el : bits(2), exception_in : ExceptionRecord,
                                    preferred_exception_return : bits(64), vect_offset_in : integer)
begin
    asl_take_exception(target_el, exception_in, preferred_exception_return, vect_offset_in);
    Unimplemented();
end;

func asl_take_exception(target_el : bits(2), exception_in : ExceptionRecord,
                        preferred_exception_return : bits(64), vect_offset_in : integer)
begin
    pass;
end;
