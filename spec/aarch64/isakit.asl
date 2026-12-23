// The parts of a system that the Arm specification leaves to the
// implementation, and the operations that a simulator calls around the
// instructions.

// The length of an A64 instruction in bits.
implementation func ThisInstrLength() => integer
begin
    return 32;
end;

// The address of the instruction after the executing one, which is the
// preferred return address of a system call.
implementation func NextInstrAddr{N}() => bits(N)
begin
    return (_PC + 4)[N-1:0];
end;

// Reads physical memory in the Secure or in the Non-secure address space. The
// first result is false when nothing at the address responds.
impdef func isakit_read_physical{size : integer{8, 16, 32, 64, 128, 256, 512}}(
    address : bits(NUM_PABITS), secure : boolean) => (boolean, bits(size))
begin
    return (FALSE, Zeros{size});
end;

// Writes physical memory. The result is false when nothing at the address
// responds.
impdef func isakit_write_physical{size : integer{8, 16, 32, 64, 128, 256, 512}}(
    address : bits(NUM_PABITS), secure : boolean, value : bits(size)) => boolean
begin
    return FALSE;
end;

func isakit_memory_status(responds : boolean) => PhysMemRetStatus
begin
    var status : PhysMemRetStatus;
    status.statuscode = if responds then Fault_None else Fault_SyncExternal;
    status.extflag = '0';
    status.merrorstate = ErrorState_UEU;
    status.store64bstatus = Zeros{64};
    return status;
end;

implementation func PhysMemRead{size : integer{8, 16, 32, 64, 128, 256, 512}}(
    desc : AddressDescriptor, accdesc : AccessDescriptor) => (PhysMemRetStatus, bits(size))
begin
    let (responds, value) = isakit_read_physical{size}(desc.paddress.address,
                                                         desc.paddress.paspace == PAS_Secure);
    return (isakit_memory_status(responds), value);
end;

implementation func PhysMemWrite{size : integer{8, 16, 32, 64, 128, 256, 512}}(
    desc : AddressDescriptor, accdesc : AccessDescriptor, value : bits(size)) => PhysMemRetStatus
begin
    let secure : boolean = desc.paddress.paspace == PAS_Secure;
    return isakit_memory_status(isakit_write_physical{size}(desc.paddress.address, secure, value));
end;

// Returns a physical address, with bit 63 set in the Secure address space.
func isakit_physical_address(desc : AddressDescriptor) => bits(64)
begin
    let secure : bit = if desc.paddress.paspace == PAS_Secure then '1' else '0';
    return secure :: Zeros{63 - NUM_PABITS} :: desc.paddress.address;
end;

// Returns the physical address of an access, or takes the exception of the
// access when it faults.
func isakit_translate(address : bits(64), size : integer, aligned : boolean,
                      accdesc : AccessDescriptor) => bits(64)
begin
    if !aligned && AArch64_UnalignedAccessFaults(accdesc, address, size) then
        AArch64_Abort(AlignmentFault(accdesc, address));
    end;
    let desc : AddressDescriptor = AArch64_TranslateAddress(address, accdesc, aligned, size);
    if IsFault(desc) then
        AArch64_Abort(desc.fault);
    end;
    return isakit_physical_address(desc);
end;

// Returns the physical address of an instruction, whose address is that of the
// program counter.
func isakit_translate_fetch(address : bits(64)) => bits(64)
begin
    AArch64_CheckPCAlignment();
    return isakit_translate(address, 4, TRUE, CreateAccDescIFetch());
end;

func isakit_translate_load(address : bits(64), size : integer, aligned : boolean,
                           privileged : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned,
                            CreateAccDescGPR(MemOp_LOAD, FALSE, privileged, FALSE));
end;

func isakit_translate_store(address : bits(64), size : integer, aligned : boolean,
                            privileged : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned,
                            CreateAccDescGPR(MemOp_STORE, FALSE, privileged, FALSE));
end;

func isakit_translate_load_acquire(address : bits(64), size : integer,
                                   aligned : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned, CreateAccDescAcqRel(MemOp_LOAD, FALSE, TRUE));
end;

func isakit_translate_store_release(address : bits(64), size : integer,
                                    aligned : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned, CreateAccDescAcqRel(MemOp_STORE, FALSE, FALSE));
end;

func isakit_translate_load_exclusive(address : bits(64), size : integer,
                                     aligned : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned,
                            CreateAccDescExLDST(MemOp_LOAD, FALSE, FALSE, TRUE));
end;

func isakit_translate_store_exclusive(address : bits(64), size : integer,
                                      aligned : boolean) => bits(64)
begin
    return isakit_translate(address, size, aligned,
                            CreateAccDescExLDST(MemOp_STORE, FALSE, FALSE, TRUE));
end;

func isakit_translate_atomic(address : bits(64), size : integer,
                             aligned : boolean) => bits(64)
begin
    let accdesc : AccessDescriptor = CreateAccDescAtomicOp(MemAtomicOp_SWP, FALSE, FALSE, FALSE,
                                                           TRUE, -1, -1);
    return isakit_translate(address, size, aligned, accdesc);
end;

// Returns the physical address of the block of memory that DC ZVA zeroes.
// `register` is the operand of the instruction, which the fault address
// register holds.
func isakit_translate_zero(register : bits(64), address : bits(64),
                           size : integer) => bits(64)
begin
    let accdesc : AccessDescriptor = CreateAccDescDCZero(CacheType_Data);
    var desc : AddressDescriptor = AArch64_TranslateAddress(address, accdesc, TRUE, size);
    if IsFault(desc) then
        desc.fault.vaddress = register;
        AArch64_Abort(desc.fault);
    end;
    return isakit_physical_address(desc);
end;

// Takes the exception of an access whose physical address does not respond.
func isakit_external_abort(address : bits(64), accdesc : AccessDescriptor)
begin
    var fault : FaultRecord = NoFault(accdesc, address);
    fault.statuscode = Fault_SyncExternal;
    fault.extflag = '0';
    fault.level = 0;
    AArch64_Abort(fault);
end;

func isakit_external_abort_fetch(address : bits(64))
begin
    isakit_external_abort(address, CreateAccDescIFetch());
end;

func isakit_external_abort_load(address : bits(64))
begin
    isakit_external_abort(address, CreateAccDescGPR(MemOp_LOAD, FALSE, TRUE, FALSE));
end;

func isakit_external_abort_store(address : bits(64))
begin
    isakit_external_abort(address, CreateAccDescGPR(MemOp_STORE, FALSE, TRUE, FALSE));
end;

// Checks an access against the breakpoints and the watchpoints of a processor on
// which none matches.
func isakit_check_debug(address : bits(64), accdesc : AccessDescriptor,
                        size : integer) => FaultRecord
begin
    return NoFault(accdesc, address);
end;

// Whether the parameters of a translation table walk are within the limits of a
// processor that supports the 4 KB granule, 48-bit physical addresses, inner
// shareable write-back walks, and input addresses of 48, 47, 40, or 39 bits.
readonly func isakit_supports_walk(tgx : TGx, ps : bits(3), sh : bits(2), irgn : bits(2),
                                   orgn : bits(2), txsz : bits(6)) => boolean
begin
    return (tgx == TGx_4KB && ps == '101' && sh == '11' && irgn == '01' && orgn == '01' &&
            txsz[5:4] == '01' && txsz[2:1] == '00');
end;

// Returns the parameters of the first stage of translation, which are within
// the limits when a walk may use them. A disabled stage has no walk, and EPD0
// and EPD1 of TCR_EL1 disable the walks of each half of the address space.
func isakit_s1_walk_params(regime : Regime, el : bits(2), ss : SecurityState,
                           va : bits(64)) => S1TTWParams
begin
    var params : S1TTWParams;
    if regime == Regime_EL3 then
        params = AArch64_S1TTWParamsEL3();
    elsif regime == Regime_EL2 then
        params = AArch64_S1TTWParamsEL2(ss);
    else
        params = AArch64_S1TTWParamsEL10(el, AArch64_GetVARange(va));
    end;
    let walks : boolean = (AArch64_S1Enabled(regime, AccessType_TTW) &&
                           !(regime == Regime_EL10 && AArch64_S1EPD(regime, va) == '1'));
    assert (!walks ||
            isakit_supports_walk(params.tgx, params.ps, params.sh, params.irgn, params.orgn,
                                 params.txsz));
    params.tgx = TGx_4KB;
    params.ps = '101';
    params.sh = '11';
    params.irgn = '01';
    params.orgn = '01';
    params.txsz = '01' :: params.txsz[3] :: '00' :: params.txsz[0];
    return params;
end;

// Returns the parameters of the second stage of translation, which are within
// the limits when the stage is enabled.
func isakit_s2_walk_params(ss : SecurityState, ipaspace : PASpace,
                           s1aarch64 : boolean) => S2TTWParams
begin
    var params : S2TTWParams = AArch64_NSS2TTWParams(s1aarch64);
    assert (!(params.vm == '1' && EL2Enabled()) ||
            isakit_supports_walk(params.tgx, params.ps, params.sh, params.irgn, params.orgn,
                                 params.txsz));
    params.tgx = TGx_4KB;
    params.ps = '101';
    params.sh = '11';
    params.irgn = '01';
    params.orgn = '01';
    params.txsz = '01' :: params.txsz[3] :: '00' :: params.txsz[0];
    return params;
end;

// Returns the parameters of the first stage of translation of a processor that
// supports the 4 KB granule, with input addresses of 25 to 48 bits.
func isakit_any_s1_walk_params(regime : Regime, el : bits(2), ss : SecurityState,
                               va : bits(64)) => S1TTWParams
begin
    var params : S1TTWParams = AArch64_GetS1TTWParams(regime, el, ss, va);
    let walks : boolean = (AArch64_S1Enabled(regime, AccessType_TTW) &&
                           !(regime == Regime_EL10 && AArch64_S1EPD(regime, va) == '1'));
    assert !walks || params.tgx == TGx_4KB;
    params.tgx = TGx_4KB;
    params.sh = '11';
    params.irgn = '01';
    params.orgn = '01';
    return params;
end;

// Returns the parameters of its second stage of translation.
func isakit_any_s2_walk_params(ss : SecurityState, ipaspace : PASpace,
                               s1aarch64 : boolean) => S2TTWParams
begin
    var params : S2TTWParams = AArch64_NSS2TTWParams(s1aarch64);
    assert !(params.vm == '1' && EL2Enabled()) || params.tgx == TGx_4KB;
    params.tgx = TGx_4KB;
    params.sh = '11';
    params.irgn = '01';
    params.orgn = '01';
    return params;
end;

// The functions below compute the same as those of the Arm specification for the
// parameters above, with shifts instead of slices whose bounds depend on the
// sizes of the input and output addresses.

// The bits of an address that a table of a level and those after it resolve.
func isakit_level_shift(level : integer) => integer
begin
    return 12 + (FINAL_LEVEL - level) * 9;
end;

// AArch64_S1StartLevel, for the sizes that AArch64_S1TxSZFaults allows.
func isakit_s1_start_level(walkparams : S1TTWParams) => integer
begin
    if UInt(walkparams.txsz) < 25 then
        return 0;
    elsif UInt(walkparams.txsz) < 34 then
        return 1;
    else
        return 2;
    end;
end;

// Returns the base of the first table, which is aligned to its size.
func isakit_table_base(ttbr : bits(48), txsz : bits(6), level : integer) => bits(NUM_PABITS)
begin
    let tsize : integer = (64 - UInt(txsz)) - (isakit_level_shift(level) - 3);
    let base : bits(64) = ZeroExtend{64}(ttbr[47:1] :: '0');
    return (base AND LSL{64}(Ones{64}, tsize))[NUM_PABITS-1:0];
end;

// Returns the offset of the entry for an address in the first table.
func isakit_table_offset(ia : bits(64), txsz : bits(6), level : integer) => bits(NUM_PABITS)
begin
    let index : bits(64) = LSR{64}(LSL{64}(ia, UInt(txsz)),
                                   UInt(txsz) + isakit_level_shift(level));
    return (index[60:0] :: '000')[NUM_PABITS-1:0];
end;

// AArch64_S1TTBaseAddress and AArch64_S2TTBaseAddress.
func isakit_s1_table_base{N}(walkparams : S1TTWParams, regime : Regime,
                             ttbr : bits(N)) => bits(NUM_PABITS)
begin
    return isakit_table_base(ttbr[47:0], walkparams.txsz, isakit_s1_start_level(walkparams));
end;

func isakit_s2_table_base{N}(walkparams : S2TTWParams, paspace : PASpace,
                             ttbr : bits(N)) => bits(NUM_PABITS)
begin
    return isakit_table_base(ttbr[47:0], walkparams.txsz, AArch64_S2StartLevel(walkparams));
end;

// AArch64_S1SLTTEntryAddress and AArch64_S2SLTTEntryAddress.
func isakit_s1_first_entry(level : integer, walkparams : S1TTWParams, ia : bits(64),
                           tablebase : FullAddress) => FullAddress
begin
    var entry : FullAddress = tablebase;
    entry.address = tablebase.address OR isakit_table_offset(ia, walkparams.txsz, level);
    return entry;
end;

func isakit_s2_first_entry(walkparams : S2TTWParams, ipa : bits(NUM_PABITS),
                           tablebase : FullAddress) => FullAddress
begin
    var entry : FullAddress = tablebase;
    entry.address = tablebase.address OR isakit_table_offset(ZeroExtend{64}(ipa), walkparams.txsz,
                                                             AArch64_S2StartLevel(walkparams));
    return entry;
end;

// AArch64_VAIsOutOfRange, AArch64_IPAIsOutOfRange, and AArch64_OAOutOfRange.
func isakit_va_out_of_range(va : bits(64), acctype : AccessType, regime : Regime,
                            walkparams : S1TTWParams) => boolean
begin
    let upper : boolean = HasUnprivileged(regime) && AArch64_GetVARange(va) == VARange_UPPER;
    var above : bits(64) = if upper then NOT(va) else va;
    if AArch64_AddrTop(walkparams.tbid, acctype, walkparams.tbi) == 55 then
        above[63:56] = Zeros{8};
    end;
    return !IsZero(LSR{64}(above, 64 - UInt(walkparams.txsz)));
end;

func isakit_ipa_out_of_range(ipa : bits(NUM_PABITS), walkparams : S2TTWParams) => boolean
begin
    return !IsZero(LSR{64}(ZeroExtend{64}(ipa), 64 - UInt(walkparams.txsz)));
end;

func isakit_oa_out_of_range(address : bits(NUM_PABITS), d128 : bit, ds : bit, ps : bits(3),
                            tgx : TGx) => boolean
begin
    case ps of
        when '000' => return !IsZero(address[NUM_PABITS-1:32]);
        when '001' => return !IsZero(address[NUM_PABITS-1:36]);
        when '010' => return !IsZero(address[NUM_PABITS-1:40]);
        when '011' => return !IsZero(address[NUM_PABITS-1:42]);
        when '100' => return !IsZero(address[NUM_PABITS-1:44]);
        otherwise => return !IsZero(address[NUM_PABITS-1:48]);
    end;
end;

// Returns a random number, from a reseeded generator when `reseed` is true. The
// first result is false when none is available.
impdef func isakit_random(reseed : boolean) => (boolean, bits(64))
begin
    return (FALSE, Zeros{64});
end;

// Reads RNDR or RNDRRS, which report in the condition flags whether the number
// is random.
func isakit_read_random(t : integer, reseed : boolean)
begin
    let (available, value) = isakit_random(reseed);
    X{64}(t) = if available then value else Zeros{64};
    PSTATE.[N, Z, C, V] = if available then '0000' else '0100';
end;

// Reads an encoding that is reserved for an identification register.
func isakit_read_reserved_id(t : integer)
begin
    if PSTATE.EL == EL0 then
        if IsFeatureImplemented(FEAT_IDST) then
            AArch64_SystemAccessTraptoEL1orEL2(0x18);
        else
            Undefined();
        end;
    elsif PSTATE.EL == EL1 && EL2Enabled() && HCR_EL2().TID3 == '1' then
        AArch64_SystemAccessTrap(EL2, 0x18);
    else
        X{64}(t) = Zeros{64};
    end;
end;

// Whether an access to a priority of the GIC CPU interface is one of the
// Non-secure state while EL3 takes the interrupts of Group 0. It sees the lower
// half of the priorities, as the whole range.
readonly func isakit_has_priority_view() => boolean
begin
    return (HaveEL(EL3) && PSTATE.EL != EL3 && SCR_EL3().NS == '1' && SCR_EL3().FIQ == '1');
end;

readonly func isakit_read_priority_mask() => bits(64)
begin
    let priority : bits(8) = ICC_PMR_EL1().Priority;
    if !isakit_has_priority_view() then
        return ICC_PMR_EL1();
    elsif priority[7] == '0' then
        return Zeros{64};
    else
        return ZeroExtend{64}(priority[6:0] :: '0');
    end;
end;

// Writes the priority mask, whose unimplemented bits are RES0. The Non-secure
// state cannot change a mask in the upper half of the priorities.
func isakit_write_priority_mask(value : bits(64))
begin
    var priority : bits(8) = value[7:0];
    if isakit_has_priority_view() then
        if ICC_PMR_EL1().Priority[7] == '0' then
            return;
        end;
        priority = '1' :: value[7:1];
    end;
    let unimplemented = (8 - NUM_GIC_PRIORITY_BITS) as integer{0..8};
    ICC_PMR_EL1().Priority = LSL{8}(LSR{8}(priority, unimplemented), unimplemented);
end;

// Reads and writes the registers of EL3 that hold fields of the Secure and the
// Non-secure copies of registers of EL1.
readonly func isakit_read_ICC_IGRPEN1_EL3() => bits(64)
begin
    return Zeros{62} :: ICC_IGRPEN1_EL1_S().Enable :: ICC_IGRPEN1_EL1_NS().Enable;
end;

func isakit_write_ICC_IGRPEN1_EL3(value : bits(64))
begin
    ICC_IGRPEN1_EL1_NS().Enable = value[0];
    ICC_IGRPEN1_EL1_S().Enable = value[1];
end;

readonly func isakit_read_ICC_CTLR_EL3() => bits(64)
begin
    var value : bits(64) = ICC_CTLR_EL3();
    value[0] = ICC_CTLR_EL1_S().CBPR;
    value[1] = ICC_CTLR_EL1_NS().CBPR;
    value[3] = ICC_CTLR_EL1_S().EOImode;
    value[4] = ICC_CTLR_EL1_NS().EOImode;
    return value;
end;

func isakit_write_ICC_CTLR_EL3(value : bits(64))
begin
    ICC_CTLR_EL3().[PMHE, EOImode_EL3] = value[6] :: value[2];
    ICC_CTLR_EL1_S().[PMHE, EOImode, CBPR] = value[6] :: value[3] :: value[0];
    ICC_CTLR_EL1_NS().[PMHE, EOImode, CBPR] = value[6] :: value[4] :: value[1];
end;

// Returns the binary point that a register holds after a write, which is at
// least its minimum. The minimum of ICC_BPR0_EL1 follows from the number of
// priority bits.
func isakit_binary_point(value : bits(64), above : integer{0, 1}) => bits(3)
begin
    let minimum = (7 - NUM_GIC_PRIORITY_BITS) + above;
    return Max(UInt(value[2:0]), minimum)[2:0];
end;

func isakit_write_ICC_BPR0_EL1(value : bits(64))
begin
    ICC_BPR0_EL1().BinaryPoint = isakit_binary_point(value, 0);
end;

// Whether ICC_BPR0_EL1 serves both groups for the current Exception level.
readonly func isakit_has_common_binary_point(common : bit) => boolean
begin
    return common == '1' && !(HaveEL(EL3) && PSTATE.EL == EL3);
end;

// Returns the common binary point as the Non-secure Group 1 sees it.
readonly func isakit_common_binary_point() => bits(64)
begin
    return ZeroExtend{64}(Min(UInt(ICC_BPR0_EL1().BinaryPoint) + 1, 7)[2:0]);
end;

readonly func isakit_read_ICC_BPR1_EL1() => bits(64)
begin
    if isakit_has_common_binary_point(ICC_CTLR_EL1().CBPR) then
        return isakit_common_binary_point();
    end;
    return ICC_BPR1_EL1();
end;

func isakit_write_ICC_BPR1_EL1(value : bits(64))
begin
    if !isakit_has_common_binary_point(ICC_CTLR_EL1().CBPR) then
        ICC_BPR1_EL1().BinaryPoint = isakit_binary_point(value, 1);
    end;
end;

readonly func isakit_read_ICC_BPR1_EL1_NS() => bits(64)
begin
    if isakit_has_common_binary_point(ICC_CTLR_EL1_NS().CBPR) then
        return isakit_common_binary_point();
    end;
    return ICC_BPR1_EL1_NS();
end;

func isakit_write_ICC_BPR1_EL1_NS(value : bits(64))
begin
    if !isakit_has_common_binary_point(ICC_CTLR_EL1_NS().CBPR) then
        ICC_BPR1_EL1_NS().BinaryPoint = isakit_binary_point(value, 1);
    end;
end;

readonly func isakit_read_ICC_BPR1_EL1_S() => bits(64)
begin
    if isakit_has_common_binary_point(ICC_CTLR_EL1_S().CBPR) then
        return ICC_BPR0_EL1();
    end;
    return ICC_BPR1_EL1_S();
end;

func isakit_write_ICC_BPR1_EL1_S(value : bits(64))
begin
    if isakit_has_common_binary_point(ICC_CTLR_EL1_S().CBPR) then
        isakit_write_ICC_BPR0_EL1(value);
    else
        ICC_BPR1_EL1_S().BinaryPoint = isakit_binary_point(value, 0);
    end;
end;

// Writes FPCR, whose unimplemented bits are RES0.
func isakit_write_fpcr(value : bits(64))
begin
    FPCR() = value AND ImpDefBits{64}("Implemented bits of FPCR");
end;

// The sizes of the register arrays, the state, and the registers that the
// accesses to the System registers use and that no Arm pseudocode defines, with
// types inferred from their uses.

let NUM_BREAKPOINTS : integer = NumBreakpointsImplemented();
let NUM_WATCHPOINTS : integer = NumWatchpointsImplemented();
let NUM_AMU_CG1_MONITORS : integer = ImpDefInt("Number of auxiliary activity monitors");
let NUM_BRBE_RECORDS : integer = ImpDefInt("Number of BRBE Branch records");
let NUM_GIC_PRIORITY_BITS : integer = ImpDefInt("Number of GIC priority bits");
let NUM_GIC_PREEMPTION_BITS : integer = ImpDefInt("Number of GIC preemption bits");
let NUM_GIC_LIST_REGS : integer = ImpDefInt("Number of GIC list registers");
let NUM_TRACE_ADDRESS_COMPARATOR_PAIRS : integer = ImpDefInt("Number of trace address comparator pairs");
let NUM_TRACE_CONTEXT_IDENTIFIER_COMPARATORS : integer = ImpDefInt("Number of trace context identifier comparators");
let NUM_TRACE_COUNTERS : integer = ImpDefInt("Number of trace counters");
let NUM_TRACE_EXTERNAL_INPUT_SELECTOR_RESOURCES : integer = ImpDefInt("Number of trace external input selector resources");
let NUM_TRACE_RESOURCE_SELECTOR_PAIRS : integer = ImpDefInt("Number of trace resource selector pairs");
let NUM_TRACE_SINGLE_SHOT_COMPARATOR_CONTROLS : integer = ImpDefInt("Number of trace single-shot comparator controls");
let NUM_TRACE_VIRTUAL_CONTEXT_IDENTIFIER_COMPARATORS : integer = ImpDefInt("Number of trace virtual context identifier comparators");
let NUM_VTLBID_REGS : integer = ImpDefInt("Number of VTLBID registers");

// The state of FEAT_S1POE2.

type FGDTStateType of record {
    E0 : bit,
    MMASK : bit,
    nGCS : bits(2),
    nH : bit,
    nKDA : bit,
    nKDB : bit,
    nKGA : bit,
    nKIA : bit,
    nKIB : bit,
    nLSTG : bits(4),
    nTPL : bit,
    nTT : bit,
    nVTT : bit,
    nWTPIDR : bit,
    nWTPIDR3 : bit
};

var FGDTState : FGDTStateType;

// The Secure and Non-secure copies of ICC_AP1R<n>_EL1.

var _ICC_AP1R_EL1_S : array [[4]] of ICC_AP1R_EL1_Type;

accessor ICC_AP1R_EL1_S(i : integer) <=> v : ICC_AP1R_EL1_Type
begin
    readonly getter
        return _ICC_AP1R_EL1_S[[i]];
    end;

    setter
        _ICC_AP1R_EL1_S[[i]] = v;
    end;
end;

var _ICC_AP1R_EL1_NS : array [[4]] of ICC_AP1R_EL1_Type;

accessor ICC_AP1R_EL1_NS(i : integer) <=> v : ICC_AP1R_EL1_Type
begin
    readonly getter
        return _ICC_AP1R_EL1_NS[[i]];
    end;

    setter
        _ICC_AP1R_EL1_NS[[i]] = v;
    end;
end;
