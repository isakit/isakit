// Userspace syscall handling.
// Replaces the full exception model with a call to the C runtime.

func AArch64_CheckForSVCTrap(immediate : bits(16))
begin
    return;
end;

func AArch64_CallSupervisor(immediate : bits(16))
begin
    aslrt_syscall(immediate);
end;
