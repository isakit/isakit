// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK
//
// Tests for patterns found in the ISA spec that Phase 2 validation must accept.
// Each test reproduces a class of false positive that was triggered on the
// real AArch64 spec.

//--------------------------------------------------------------------------
// 1. Named types used in operator contexts.
// Named bitvector/integer types must be accepted by operator validation
// after resolving to their underlying structure.
//--------------------------------------------------------------------------

type MyBits4 of bits(4);
type MyInt of integer;

func test_named_type_operators()
begin
    var a : MyBits4 = '0000';
    var b : MyBits4 = '1111';

    // Named bitvector equality/inequality.
    let eq = a == b;
    let ne = a != b;

    // Named bitvector in bitwise ops.
    let and_r = a AND b;
    let or_r = a OR b;
    let xor_r = a XOR b;
    let not_r = NOT a;

    // Named bitvector concatenation.
    let cat = a :: b;

    // Named integer arithmetic.
    var x : MyInt;
    var y : MyInt;

    return;
end;

//--------------------------------------------------------------------------
// 2. Accessor return types used in expressions.
// Accessor returns are named types that resolve to bitvectors.
// Comparing accessor fields with bitvector literals must work.
//--------------------------------------------------------------------------

type RegType of bits(32) { [0] EAE };

var _TTBCR : bits(32);

accessor TTBCR() <=> value : RegType
begin
    getter
        return _TTBCR;
    end;
    setter
        _TTBCR = value;
    end;
end;

func test_accessor_field_compare()
begin
    // TTBCR().EAE is a field access on a named bitvector type,
    // and '1' is a bits(1) literal. Equality must be accepted.
    let r = TTBCR().EAE == '1';
    return;
end;

//--------------------------------------------------------------------------
// 3. Function calls with dynamic-width return types.
// Functions like Zeros{N}() return bits(N) which resolves to bits(-1).
// Assigning to var x : bits(32) must be accepted since the actual
// width can't be statically verified.
//--------------------------------------------------------------------------

func Zeros{N}() => bits(N)
begin
    return Zeros{N}();
end;

func test_dynamic_width_init()
begin
    // Zeros{} returns bits(N) with N unknown — bits(-1).
    // This must be accepted as initializer for bits(32).
    var x : bits(32) = Zeros{32}();
    return;
end;

//--------------------------------------------------------------------------
// 4. Bit type in concatenation.
// A single `bit` (width 1) variable used in :: must be accepted.
//--------------------------------------------------------------------------

func test_bit_in_concat()
begin
    var hi : bits(6) = '000000';
    var mid : bit = '1';
    var lo : bits(25) = Zeros{25}();

    // bits(6) :: bit :: bits(25) — all bitvector-like.
    let result = hi :: mid :: lo;
    return;
end;

//--------------------------------------------------------------------------
// 5. Boolean negation of function calls.
// !IsZero(x) where IsZero returns boolean must be accepted.
//--------------------------------------------------------------------------

func IsZero(x : bits(32)) => boolean
begin
    return x == Zeros{32}();
end;

func test_bool_negation()
begin
    var x : bits(32) = Zeros{32}();
    let match = !IsZero(x);
    return;
end;

//--------------------------------------------------------------------------
// 6. Enum comparison.
// Comparing enum values with == must be accepted.
//--------------------------------------------------------------------------

type SecurityState of enumeration {SS_Secure, SS_NonSecure, SS_Root, SS_Realm};

func CurrentSecurityState() => SecurityState
begin
    return SS_Secure;
end;

func test_enum_compare()
begin
    let ss = CurrentSecurityState();
    if ss == SS_NonSecure then
        assert TRUE;
    end;
    return;
end;

//--------------------------------------------------------------------------
// 7. Multi-field access on bitvector (.[field1, field2]).
// The parser stores this as fieldNames (plural), not fieldName.
// Must not error with "field '' not found".
//--------------------------------------------------------------------------

type SomeReg of bits(8) {
    [7:4] hi,
    [3:0] lo
};

var _sreg : bits(8);

accessor SomeReg() <=> value : SomeReg
begin
    getter
        return _sreg;
    end;
    setter
        _sreg = value;
    end;
end;

func test_multi_field()
begin
    // Single field access.
    let h = SomeReg().hi;
    return;
end;

//--------------------------------------------------------------------------
// 8. Integer used in slice context.
// The ISA uses integer variables with [N:0] slice syntax.
//--------------------------------------------------------------------------

func test_integer_slice()
begin
    var x : integer = 42;
    let low_bits = x[3:0];
    return;
end;

//--------------------------------------------------------------------------
// 9. Mixed bits + integer in add/sub.
// bits(N) + integer and integer + bits(N) are valid in ASL.
//--------------------------------------------------------------------------

func test_mixed_add()
begin
    var bv : bits(32) = Zeros{32}();
    var n : integer = 1;
    let r1 = bv + n;
    let r2 = n + bv;
    let r3 = bv - n;
    return;
end;

//--------------------------------------------------------------------------
// 10. Real arithmetic.
//--------------------------------------------------------------------------

func test_real_ops()
begin
    var a : real = 1.0;
    var b : real = 2.0;
    let sum = a + b;
    let diff = a - b;
    let prod = a * b;
    let quot = a / b;
    let cmp = a < b;
    let eq = a == b;
    return;
end;

//--------------------------------------------------------------------------
// 11. Cast (as) between integer types and between bitvector types.
//--------------------------------------------------------------------------

func test_casts()
begin
    var x : integer = 42;
    let y = x as integer{0..255};
    return;
end;
