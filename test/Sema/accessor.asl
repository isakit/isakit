// RUN: %aslkit --sema %s | FileCheck %s
// CHECK: type check OK

// Test accessor declarations (getter/setter).

var _R : bits(64);

accessor R() <=> value : bits(64)
begin
    getter
        return _R;
    end;

    setter
        _R = value;
    end;
end;

func test_accessor()
begin
    var x : bits(64);
    x = R();
    R() = x;
    return;
end;
