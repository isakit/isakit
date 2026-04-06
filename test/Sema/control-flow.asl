// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test statement and control flow type annotation.

type Mode of enumeration {Mode_A, Mode_B, Mode_C};

func test_if(x : integer)
begin
    if x > 0 then
        assert TRUE;
    elsif x == 0 then
        assert TRUE;
    else
        assert TRUE;
    end;
    return;
end;

func test_case(m : Mode)
begin
    case m of
        when Mode_A =>
            assert TRUE;
        when Mode_B =>
            assert TRUE;
        otherwise =>
            assert TRUE;
    end;
    return;
end;

func test_for()
begin
    var sum : integer = 0;
    for i = 0 to 10 do
        sum = sum + i;
    end;
    return;
end;

func test_while()
begin
    var count : integer = 10;
    while count > 0 do
        count = count - 1;
    end;
    return;
end;

func test_repeat()
begin
    var count : integer = 0;
    repeat
        count = count + 1;
    until count == 10;
    return;
end;
