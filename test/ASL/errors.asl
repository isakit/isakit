// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: head -c 2000 %t.msgpack > %t.truncated
// RUN: not isakit-ast %t.truncated 2>&1 | FileCheck %s --check-prefix=TRUNCATED
// RUN: printf '\x92\xaaaslref-ast\x03' > %t.version
// RUN: not isakit-ast %t.version 2>&1 | FileCheck %s --check-prefix=VERSION
// RUN: printf '\x92\xa3abc\x04' > %t.magic
// RUN: not isakit-ast %t.magic 2>&1 | FileCheck %s --check-prefix=MAGIC
// RUN: not isakit-ast %t.missing 2>&1 | FileCheck %s --check-prefix=MISSING
// REQUIRES: aslref

// TRUNCATED: error: entry {{[0-9]+}}: {{.*}}
// VERSION: error: entry 0: unsupported serialization version 3, expected 4
// MAGIC: error: entry 0: not a serialized aslref AST
// MISSING: error: cannot read {{.*}}missing

func main() => integer
begin
  return 0;
end;
