// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK
//
// Tests for collection types, array element types, tuple destructuring,
// and named type satisfaction.

// --- Collection field access ---

var STATE : collection {
    EL : bits(2),
    N : bits(1),
    Z : bits(1)
};

func test_collection_field() => boolean
begin
    return STATE.EL == '01';
end;

// --- Array element type tracking ---

var regs : array [[32]] of bits(64);

func test_array_access() => bits(64)
begin
    return regs[[0]];
end;

func test_array_assign()
begin
    regs[[1]] = regs[[0]];
    return;
end;

// --- Tuple destructuring assigns element types ---

func returns_pair() => (boolean, bits(32))
begin
    return (TRUE, Zeros{32}());
end;

func Zeros{N}() => bits(N)
begin
    return Zeros{N}();
end;

func test_tuple_destruct()
begin
    var (flag, value) = returns_pair();
    // flag should be boolean, value should be bits(32).
    if flag then
        let v : bits(32) = value;
    end;
    return;
end;

// --- Named type satisfaction ---

type MyInt of integer;

func test_named_int()
begin
    var x : MyInt;
    // Integer literal satisfies named integer type.
    x = 42;
    return;
end;

// --- Negated pattern set in case/when ---

func test_negated_pattern(x : bits(4))
begin
    case x of
        when '0000' =>
            assert TRUE;
        when !{'0000'} =>
            assert TRUE;
    end;
    return;
end;

// --- Negated pattern set inside tuple pattern ---

func test_negated_tuple_pattern(instruction : bits(32))
begin
    case (instruction[31], instruction[30:29]) of
        when ('0', '00') =>
            assert TRUE;
        when ('1', !{'00'}) =>
            assert TRUE;
        when (_, _) =>
            assert TRUE;
    end;
    return;
end;
