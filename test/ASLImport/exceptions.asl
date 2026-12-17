// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// CHECK: isa.exception_type @Abort : !hw.struct<code: !ap.int>
// CHECK: isa.exception_type @Other : !hw.struct<>
type Abort of exception { code: integer };
type Other of exception {-};

// A throw outside a try leaves the function.
// CHECK-LABEL: func.func @Fail
// CHECK: %[[P:.*]] = hw.struct_create (%arg0)
// CHECK: %[[E:.*]] = isa.exception.create @Abort(%[[P]])
// CHECK: isa.throw %[[E]]
func Fail(n: integer) => integer
begin
  if n > 0 then
    throw Abort { code = n };
  end;
  return n;
end;

// Calls in a try body are invokes, and throws branch to the handler, which
// tests the catchers in order.
// CHECK-LABEL: func.func @Catch
// CHECK: isa.invoke @Fail(%arg0) to ^{{.*}} unwind ^[[H:.*]] : (!ap.int) -> !ap.int
// CHECK: %[[O:.*]] = isa.exception.create @Other
// CHECK: cf.br ^[[H]](%[[O]] : !isa.exception)
// CHECK: ^[[H]](%[[E:.*]]: !isa.exception):
// CHECK: isa.exception.is %[[E]], @Abort
// CHECK: %[[P:.*]] = isa.exception.payload %[[E]], @Abort
// CHECK: hw.struct_extract %[[P]]["code"]
// CHECK: isa.exception.is %[[E]], @Other
// CHECK: isa.throw %[[E]]
func Catch(n: integer) => integer
begin
  try
    let r = Fail(n);
    if r == 0 then
      throw Other {-};
    end;
    return r;
  catch
    when e: Abort => return e.code;
    when Other => return 0;
  end;
end;

// CHECK-LABEL: func.func @Rethrow
// CHECK: isa.invoke @Fail
// CHECK: isa.exception.is %{{.*}}, @Other
// CHECK: isa.throw
func Rethrow(n: integer) => integer
begin
  try
    return Fail(n);
  catch
    when Other => return 0;
  end;
end;
