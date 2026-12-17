"""Prints a residual function long enough that the Lean backend splits it
into parts, with long branches and a cut in one of them."""


def chain(prefix, start, count):
    lines = []
    previous = start
    for i in range(count):
        name = f"%{prefix}{i}"
        op = "comb.xor" if i % 2 else "comb.add"
        other = "%a" if i % 3 else "%v"
        lines.append(f"  {name} = {op} {previous}, {other} : i16")
        previous = name
    return lines, previous


print('!O = !isa.enum<"Outcome", ["Retired"]>')
print('func.func @long(%a: i16 {isa.input = "encoding[15:0]"},')
print('                %v: i16 {isa.input = "global:V"})')
print('    -> (!O {isa.output = "outcome"}, i16 {isa.output = "global:V"})')
print('    attributes {isa.encoding = "0000000000000000xxxxxxxxxxxxxxxx"} {')
lines, last = chain("x", "%a", 300)
print("\n".join(lines))
print(f"  %c = comb.icmp ult {last}, %v : i16")
print("  cf.cond_br %c, ^t, ^f")
print("^t:")
lines, mid = chain("t", last, 150)
print("\n".join(lines))
print(f"  %load = isa.cut @Load({mid}) parameters [16] : (i16) -> i16")
lines, tail = chain("u", "%load", 150)
print("\n".join(lines))
print(f"  cf.br ^exit({tail} : i16)")
print("^f:")
lines, other = chain("f", last, 300)
print("\n".join(lines))
print(f"  cf.br ^exit({other} : i16)")
print("^exit(%r: i16):")
print('  %ok = isa.enum.constant "Retired" : !O')
print("  return %ok, %r : !O, i16")
print("}")
