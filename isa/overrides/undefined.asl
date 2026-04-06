// Stub declarations for functions referenced by other overrides or the
// shared pseudocode but not present in the extracted spec or stdlib.
// These provide type signatures so the type checker can resolve calls.
// Real implementations are backend-specific.

// Memory primitives used by physmem-std.asl overrides.

func read_memory_gen{N}(addr : bits(64), accdesc : AccessDescriptor, access : EventAccess) => bits(N)
begin
    return ARBITRARY : bits(N);
end;

func write_memory_gen{N}(addr : bits(56), data : bits(N), accdesc : AccessDescriptor, access : EventAccess)
begin
    pass;
end;

// AArch32 secure-state register accessors not present in sysregs extraction.
// Reuse the same types as their non-secure counterparts (TTBCR, TTBCR2).

var _TTBCR_S : TTBCR_Type;
accessor TTBCR_S() <=> v : TTBCR_Type
begin
    getter
        return _TTBCR_S;
    end;
    setter
        _TTBCR_S = v;
    end;
end;

var _TTBCR2_S : TTBCR2_Type;
accessor TTBCR2_S() <=> v : TTBCR2_Type
begin
    getter
        return _TTBCR2_S;
    end;
    setter
        _TTBCR2_S = v;
    end;
end;
