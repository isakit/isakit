// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type MyException of exception{-};

func foo{N}(bv: bits(N))
begin
    pass;
end;

func main() => integer
begin
    try
        var x: integer;
        for i = 0 to 10 do
            x = x + 1;
        end;
    catch
        when exn: MyException => pass;
    end;
    return 0;
end;
