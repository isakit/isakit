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
