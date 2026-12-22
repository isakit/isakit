// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit --spec=%t.msgpack --config=%S/Inputs/arbitrary-results.yaml \
// RUN:   --check=100 --emit=mlir | FileCheck %s
// REQUIRES: aslref

// The number of copies that stay apart because of ARBITRARY results has a
// bound, so the copies of several results do not multiply.
// CHECK-LABEL: func.func @sum(
// CHECK: return
type S of record {i : integer};

func Get(b : bit) => (boolean, S)
begin
  if b == '1' then
    return (TRUE, ARBITRARY : S);
  end;
  return (FALSE, S{i = 5});
end;

func Sum(x : bits(10)) => bits(8)
begin
  let (f0, s0) = Get(x[0]);
  let (f1, s1) = Get(x[1]);
  let (f2, s2) = Get(x[2]);
  let (f3, s3) = Get(x[3]);
  let (f4, s4) = Get(x[4]);
  let (f5, s5) = Get(x[5]);
  let (f6, s6) = Get(x[6]);
  let (f7, s7) = Get(x[7]);
  let (f8, s8) = Get(x[8]);
  let (f9, s9) = Get(x[9]);
  var r : integer = 0;
  if !f0 then r = r + s0.i; end;
  if !f1 then r = r + s1.i; end;
  if !f2 then r = r + s2.i; end;
  if !f3 then r = r + s3.i; end;
  if !f4 then r = r + s4.i; end;
  if !f5 then r = r + s5.i; end;
  if !f6 then r = r + s6.i; end;
  if !f7 then r = r + s7.i; end;
  if !f8 then r = r + s8.i; end;
  if !f9 then r = r + s9.i; end;
  return r[7:0];
end;

// The result of a failure stays apart from another result whose status may be
// the same.
// CHECK-LABEL: func.func @status(
// CHECK: return
type Status of enumeration {None, Fault};

func Walk(b : bits(2)) => (Status, S)
begin
  if b[1] == '1' then
    return (Fault, ARBITRARY : S);
  end;
  var status : Status = None;
  if b[0] == '1' then
    status = Fault;
  end;
  return (status, S{i = 5});
end;

func WalkStatus(x : bits(10)) => bits(8)
begin
  let (status, s) = Walk(x[1:0]);
  if status == None then
    if s.i > 3 then return x[9:2]; end;
  end;
  return Ones{8};
end;

func main() => integer
begin
  return 0;
end;
