// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test global constant and let declarations with static evaluation.

constant DBG_BKPT : bits(4) = '0011';
constant DBG_WATCH : bits(4) = '1010';

let MAX_WIDTH = 64;

var global_reg : bits(64);

type Fault of enumeration {Fault_None, Fault_Alignment, Fault_Translation};

type FaultRecord of record {
    ftype : Fault,
    level : integer
};

func use_globals()
begin
    var f : Fault;
    f = Fault_None;
    var x : bits(MAX_WIDTH);
    return;
end;
