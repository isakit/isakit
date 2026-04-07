// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK-DAG: asl.func @Foo(%arg0: !asl.bits<32>) -> !asl.bits<32>
func Foo(x : bits(32)) => bits(32)
begin
  return x;
end;

func Identity{N}(x : bits(N)) => bits(N)
begin
  return x;
end;

// CHECK-DAG: asl.call @Foo
func CallDirect(x : bits(32)) => bits(32)
begin
  return Foo(x);
end;

// CHECK-DAG: asl.call @Identity_64
func CallMono(x : bits(64)) => bits(64)
begin
  return Identity{64}(x);
end;

// CHECK-DAG: asl.func @Identity_64(%arg0: !asl.bits<64>) -> !asl.bits<64>

func Nop()
begin
  return;
end;

// CHECK-DAG: asl.call @Nop() : () -> ()
func CallStmt()
begin
  Nop();
  return;
end;

// Parameterized function that uses its parameter as a value.
impdef func Prim{N}(x : bits(N)) => bits(N)
begin
  return ARBITRARY : bits(N);
end;

func UseParam{N}(x : bits(N)) => bits(N)
begin
  return Prim{N}(x);
end;

// CHECK-DAG: asl.func @UseParam_16(%arg0: !asl.bits<16>) -> !asl.bits<16>
// CHECK-DAG: asl.call @Prim_16
func CallUseParam(x : bits(16)) => bits(16)
begin
  return UseParam{16}(x);
end;
