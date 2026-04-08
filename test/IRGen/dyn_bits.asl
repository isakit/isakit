// RUN: %aslkit --emit-aslir -Wa,--no-stdlib --entry=TestDyn %s | FileCheck %s

func Identity{N}(x : bits(N)) => bits(N)
begin
  return x;
end;

func DynSlice{w}(x : bits(64), lo : integer) => bits(w)
begin
  return x[lo +: w];
end;

func DynRangeSlice{hi, lo}(x : bits(64)) => bits((hi - lo) + 1)
begin
  return x[hi:lo];
end;

func IntSlice{hi, lo}(x : integer) => bits((hi - lo) + 1)
begin
  return x[hi:lo];
end;

// CHECK-LABEL: func.func @TestDyn
func TestDyn(x : bits(64), n : integer{0..64}, val : integer)
begin
  // Dynamic slice produces !asl.bits.dyn.
  // CHECK: asl.slice.dyn
  let sliced = x[n-1:0];

  var v : bits(n) = sliced;

  // Call with dynamic type parameter.
  // CHECK: call @Identity_dyn({{.*}}) : (!asl.int, !asl.bits.dyn) -> !asl.bits.dyn
  let r = Identity{n}(v);

  // Dynamic slice with length syntax.
  // CHECK: call @DynSlice_dyn({{.*}}) : (!asl.int, !asl.bits<64>, !asl.int) -> !asl.bits.dyn
  let s = DynSlice{n}(x, n);

  // Dynamic range slice.
  // CHECK: call @DynRangeSlice_dyn({{.*}}) : (!asl.int, !asl.int, !asl.bits<64>) -> !asl.bits.dyn
  let t = DynRangeSlice{n, 0}(x);

  // Integer slice with dynamic bounds.
  // CHECK: call @IntSlice_dyn({{.*}}) : (!asl.int, !asl.int, !asl.int) -> !asl.bits.dyn
  let u = IntSlice{n, 0}(val);
end;
