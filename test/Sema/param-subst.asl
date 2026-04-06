// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK
//
// Tests for type parameter substitution in function calls, including
// parameter elision, constraint evaluation, and return type resolution.

// --- Explicit parameters and return type resolution ---

func Zeros{N}() => bits(N)
begin
    return Zeros{N}();
end;

func test_explicit_param()
begin
    var x : bits(32) = Zeros{32}();
    return;
end;

// --- Parameter elision from declared type (var x : bits(32) = Zeros{}) ---

func test_param_elision()
begin
    var x : bits(32) = Zeros{};
    var y : bits(16) = Zeros{};
    return;
end;

// --- Parameter deduction from argument types (UInt(x) where x:bits(N)) ---

pure func MyUInt{N}(x : bits(N)) => integer{0..(2^N)-1}
begin
    return 0 as integer{0..(2^N)-1};
end;

func test_param_deduction(x : bits(8))
begin
    // MyUInt(x) deduces N=8 from bits(8), returns integer{0..255}.
    let v = MyUInt(x);
    return;
end;

// --- Constrained return type satisfies named constrained type ---

type SmallInt of integer{0..255};

func test_constrained_return(x : bits(8)) => SmallInt
begin
    // MyUInt{8}(bits(8)) returns integer{0..255} which satisfies SmallInt.
    return MyUInt(x);
end;

// --- Conditional expressions in constraint bounds (SInt pattern) ---

pure func MySInt{N}(x : bits(N))
    => integer{(if N == 0 then 0 else -(2^(N-1))) .. (if N == 0 then 0 else (2^(N-1))-1)}
begin
    return 0 as integer{(if N == 0 then 0 else -(2^(N-1))) .. (if N == 0 then 0 else (2^(N-1))-1)};
end;

type NarrowInt of integer{-8..7};

func test_sint_constraint(x : bits(4)) => NarrowInt
begin
    // MySInt{4}(bits(4)) returns integer{-8..7} which satisfies NarrowInt.
    return MySInt(x);
end;

// --- Recursive parameterized functions (FPReduce/IntReduce pattern) ---

type ReduceOp of enumeration {ReduceOp_ADD};

func IntReduce{esize, N}(op : ReduceOp, input : bits(N)) => bits(esize) recurselimit 8
begin
    var result : bits(esize);
    let half : integer{} = N DIV 2;
    if N == esize then
        return input[esize-1:0];
    end;
    var hi : bits(esize);
    var lo : bits(esize);
    hi = IntReduce{esize, (N - N DIV 2)}(op, input[N-1:half]);
    lo = IntReduce{esize, N DIV 2}(op, input[half-1:0]);
    case op of
        when ReduceOp_ADD =>
            result = lo + hi;
    end;
    return result;
end;

// --- Integer literal has singleton constraint type ---

type AddressSize of integer{3..64};

func test_literal_constraint() => AddressSize
begin
    // 32 has type integer{32}, which satisfies integer{3..64}.
    return 32;
end;

// --- Constraint arithmetic: 32 - integer{0..7} = integer{25..32} ---

func test_constraint_arith(x : bits(3)) => AddressSize
begin
    return 32 - MyUInt(x);
end;
