// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-ast --annotate %t.msgpack > %t.out
// RUN: FileCheck %s --check-prefix=INC < %t.out
// RUN: FileCheck %s --check-prefix=GET < %t.out
// RUN: FileCheck %s --check-prefix=ZEROS < %t.out
// RUN: FileCheck %s --check-prefix=DUMMY < %t.out
// REQUIRES: aslref

// INC: [{{.*}}annotations.asl:12:0-15:4] D_Func { name="Inc"
// INC-SAME: annot[{{.*}}annotations.asl:14:9-14:14; annot (T_Int (UnConstrained))] (E_Binop (ADD
// INC-SAME: qualifier=Some (Pure); builtin=false }
pure func Inc(x: integer) => integer
begin
  return x + 1;
end;

// GET: [{{.*}}annotations.asl:19:0-22:4] D_Func { name="Get"
// GET-SAME: qualifier=Some (Readonly); builtin=false }
readonly func Get() => integer
begin
  return 0;
end;

// ZEROS: [ASL Standard Library:{{[0-9]+}}:0-{{[0-9]+}}:4] D_Func { name="Zeros"
// ZEROS-SAME: builtin=true }

// DUMMY: [?] D_Func { name="UInt"
// DUMMY-NOT: :0:-1
