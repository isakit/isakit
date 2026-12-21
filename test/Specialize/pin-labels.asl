// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/pin-labels.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: not grep global:Guest %t.static.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/pin-labels-unknown.yaml \
// RUN:   -o /dev/null 2>&1 | FileCheck %s --check-prefix=UNKNOWN
// REQUIRES: aslref

// A value of several labels leaves the global an input that holds one of
// them, so the arm of a label it leaves out is gone. That arm alone reads the
// global Guest, so no root reads it.
// CHECK-LABEL: func.func @read(
// CHECK-SAME: isa.input = "global:Cur", isa.labels = ["Mode_User", "Mode_Super", "Mode_Machine"]
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// The input keeps its labels where it merges with other labels.
// CHECK-LABEL: func.func @merge(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// Ruling out the allowed labels one by one decides the last of them, so the
// arm after them is gone.
// CHECK-LABEL: func.func @chain(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// Paths that narrowed the input to different labels keep the labels of every
// path where they meet, so a later comparison is not decided by one of them
// and still selects between the outputs.
// CHECK-LABEL: func.func @narrowed_merge(
// CHECK: arith.select

// A comparison with a label that the pin leaves out is false without a test
// at run time, also where no branch decides it.
// CHECK-LABEL: func.func @compare(
// CHECK-NOT: isa.enum.eq
// CHECK: return

// A write of allowed labels keeps the pin.
// CHECK-LABEL: func.func @write_allowed(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired"]>

// A write of a label that the pin leaves out ends with the outcome Unpinned.
// CHECK-LABEL: func.func @write_guest(
// CHECK-SAME: !isa.enum<"Outcome", ["Unpinned"]>

// A write of any label compares at run time with the label it may hold that
// the pin leaves out.
// CHECK-LABEL: func.func @write_any(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired", "Unpinned"]>
// CHECK: isa.enum.constant "Mode_Guest"
// CHECK-NOT: comb.or
// CHECK: return

// A copy of another global compares with each allowed label at run time.
// CHECK-LABEL: func.func @write_other(
// CHECK-SAME: !isa.enum<"Outcome", ["Retired", "Unpinned"]>
// CHECK: comb.or

// Every label of a pin must be a label of the enumeration.
// UNKNOWN: specialization error: invalid value Mode_User | Mode_Hyper for Cur
type Mode of enumeration {Mode_User, Mode_Guest, Mode_Super, Mode_Machine};
var Cur : Mode;
var Other : Mode;
var Guest : bits(8);
var Seen : boolean;
var Out : bits(8);

func instr_read(instruction: bits(32))
begin
  case Cur of
    when Mode_Guest => Out = Guest;
    when Mode_User => Out = '00000001';
    otherwise => Out = '00000010';
  end;
end;

func instr_merge(instruction: bits(32))
begin
  var m : Mode = Cur;
  if instruction[0] == '1' then
    m = Mode_Super;
  end;
  if m == Mode_Guest then
    Out = Guest;
  else
    Out = '00000011';
  end;
end;

func instr_chain(instruction: bits(32))
begin
  if Cur == Mode_Machine then
    Out = '00000001';
  elsif Cur == Mode_Super then
    Out = '00000010';
  elsif Cur == Mode_User then
    Out = '00000011';
  else
    Out = Guest;
  end;
end;

func instr_narrowed_merge(instruction: bits(32))
begin
  if Cur != Mode_Machine then
    if Cur == Mode_User then
      Out = '00000001';
    else
      Out = '00000010';
    end;
  end;
  if Cur == Mode_Machine then
    Out = '00000100';
  end;
end;

func instr_compare(instruction: bits(32))
begin
  Seen = Cur == Mode_Guest;
end;

func instr_write_allowed(instruction: bits(32))
begin
  Cur = if instruction[0] == '1' then Mode_User else Mode_Machine;
end;

func instr_write_guest(instruction: bits(32))
begin
  Cur = Mode_Guest;
end;

func instr_write_other(instruction: bits(32))
begin
  Cur = Other;
end;

func instr_write_any(instruction: bits(32))
begin
  case instruction[1:0] of
    when '00' => Cur = Mode_User;
    when '01' => Cur = Mode_Guest;
    when '10' => Cur = Mode_Super;
    otherwise => Cur = Mode_Machine;
  end;
end;

func main() => integer
begin
  return 0;
end;
