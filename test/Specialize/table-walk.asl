// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit --spec=%t.msgpack --config=%S/Inputs/table-walk.yaml \
// RUN:   --check=300 --emit=mlir | FileCheck %s
// REQUIRES: aslref

// The inner loop ends once the descriptor equals itself, which is known
// without its value. A walk that faults returns an ARBITRARY level, and the
// test of the fault keeps it apart from the walks whose level selects a shift.
// CHECK-LABEL: func.func @walk(
// CHECK-NOT: isa.fixed
// CHECK: return
type State of record { base : bits(32), level : integer };

var DESC : array [[4]] of bits(32);

func Walk(va : bits(32)) => (boolean, State)
begin
  var state : State;
  state.base = va;
  state.level = 0;
  var done : boolean = FALSE;
  repeat
    var desc : bits(32) = DESC[[state.level as integer{0..3}]];
    var latest : bits(32);
    repeat
      latest = desc;
      if latest[0] == '0' then
        return (TRUE, ARBITRARY : State);
      end;
      done = latest[1] == '0' || state.level == 3;
      desc = latest;
    until latest == desc looplimit 1000;
    state.base = latest;
    if !done then
      state.level = state.level + 1;
    end;
  until done looplimit 4;
  return (FALSE, state);
end;

func Translate(va : bits(32)) => (boolean, bits(32))
begin
  let (fault, state) = Walk(va);
  if fault then
    return (TRUE, Zeros{32});
  end;
  let size = (32 - 8 * state.level) as integer{8, 16, 24, 32};
  return (FALSE, state.base OR ZeroExtend{32}(va[size-1:0]));
end;

func main() => integer
begin
  return 0;
end;
