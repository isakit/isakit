// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit --spec=%t.msgpack --config=%S/Inputs/same-bits.yaml \
// RUN:   --check=100 --no-simplify --emit=mlir | FileCheck %s
// REQUIRES: aslref

// A bitvector equals another that holds the same bits of the same value, and
// not one that holds other bits of it.
// CHECK-LABEL: func.func @same(
// CHECK-NOT: comb.icmp
// CHECK: return
// CHECK-LABEL: func.func @other(
// CHECK: comb.icmp {{eq|ne}}
var R : bits(8);

func Same(x : bits(8)) => boolean
begin
  return x[7:4] :: '1' :: x[2:0] == x[7:6] :: x[5:4] :: '1' :: x[2:0];
end;

func Other(x : bits(8)) => boolean
begin
  return x[3:0] == x[7:4];
end;

func main() => integer
begin
  return 0;
end;
