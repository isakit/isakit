// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s 2>/dev/null
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/reals-floor.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=FLOOR
// RUN: not isakit-spec %t.mlir --config %S/Inputs/reals-log.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=LOG
// REQUIRES: aslref

// A quotient rounded to odd plus an integer keeps the last bit of the
// quotient, which may lie above the units, so its floor is an error.
// FLOOR: a rounding to an integer of a real rounded to odd whose last bit may lie at or above the units
// A difference that cancels the leading bits of a sum rounded to odd may lie
// far below its rounded value, so its logarithm is an error.
// LOG: a logarithm of a real rounded to odd whose magnitude is not normalized
var Down : bits(16);
var Log : bits(16);

func instr_floor(instruction: bits(32))
begin
  let a = UInt(instruction[3:2]) + 1;
  let b = UInt(instruction[1:0]) + 1;
  let q : real = (Real(a) * 1024.0) / Real(b);
  Down = RoundDown(q + 65536.0)[15:0];
end;

func instr_log(instruction: bits(32))
begin
  let a = UInt(instruction[7:0]) + 1;
  let b = UInt(instruction[11:8]) + 1;
  let x : real = Real(a) + Real(b) * 2.0^-200;
  Log = ILog2(x - Real(a))[15:0];
end;

func main() => integer
begin
  return 0;
end;
