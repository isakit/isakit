// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

func Nop()
begin
  return;
end;

func A()
begin
  Nop();
end;

func B()
begin
  Nop();
end;

// case/when desugars to nested if/else with pattern matching.
// CHECK-LABEL: func.func private @SimpleCase
// CHECK:   asl.eq_bits
// CHECK:   cf.cond_br
// CHECK:     call @A
func SimpleCase(x : bits(4))
begin
  case x of
    when '0001' => A();
    when '0010' => B();
  end;
end;

// case/when with otherwise.
// CHECK-LABEL: func.func private @CaseOtherwise
// CHECK:   asl.eq_bits
// CHECK:   cf.cond_br
// CHECK:     call @A
// CHECK:     call @B
func CaseOtherwise(x : bits(4))
begin
  case x of
    when '0001' => A();
    otherwise => B();
  end;
end;
