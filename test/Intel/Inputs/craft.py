# Writes serialized ISA ASTs for the tests of the reader. The case `constructs`
# is a valid program with the constructors that iii does not produce after
# type checking, and the other cases are malformed. The case name is the only
# argument and the output goes to stdout.

import struct
import sys


def encode(value):
    if value is None:
        return b"\xc0"
    if value is True:
        return b"\xc3"
    if value is False:
        return b"\xc2"
    if isinstance(value, int):
        if 0 <= value < 128:
            return bytes([value])
        if -32 <= value < 0:
            return struct.pack(">b", value)
        return b"\xd3" + struct.pack(">q", value)
    if isinstance(value, str):
        data = value.encode()
        if len(data) < 32:
            return bytes([0xA0 | len(data)]) + data
        return b"\xd9" + bytes([len(data)]) + data
    if isinstance(value, list):
        if len(value) < 16:
            head = bytes([0x90 | len(value)])
        else:
            head = b"\xdc" + struct.pack(">H", len(value))
        return head + b"".join(encode(v) for v in value)
    raise TypeError(value)


HEADER = ["iii-ast", 1]
FILE = [0, "a.isa"]

# Identifier indices of IDENTS.
X, F, T, E, G = range(5)
IDENTS = [[1, ["x", None]], [1, ["F", 0]], [1, ["T", None]],
          [1, ["E", None]], [1, ["G", 12]]]


def pos(line, col, offset, file=0):
    return [file, line, col, offset]


RANGE = [3, pos(1, 0, 0), pos(1, 5, 5)]
UNKNOWN = 0
GENERATED = [2, RANGE]
INT_LOC = [1, "builtin", None]
INT_RANGE = [1, "refined", RANGE]

VAR = [12, X]
INTEGER = [0, None]
BITS8 = [1, [21, [2, "8"]], []]
LITERALS = [
    [0, True],
    [1, E, 2],
    [2, "-12345678901234567890"],
    [3, 8, "255"],
    [4, 8, "-3"],
    [5, 4, "1", "3"],
    [6, "0", "4"],
    [7, 'tab\tquote" \u00e9'],
    [8, [[0, False], [2, "0"]]],
]


def lit(value):
    return [21, value]


def constructs():
    binops = [[3, VAR, op, VAR] for op in [20, 21, 22, 23, 24, 25, 26]]
    unops = [[4, 0, VAR], [4, 1, VAR]]
    exprs = binops + unops + [lit(v) for v in LITERALS] + [
        [6, VAR, [X, T]],
        [20, [0, VAR]],
        [16, VAR, True, [[None, VAR], [X, VAR]], 1],
        [16, [12, F], False, [], 0],
        [18, [lit([2, "8"])], [VAR]],
        [15, VAR, BITS8],
    ]
    const = [7, X, None, [13, exprs], [1, "constant", RANGE]]
    int_ranges = [0, [[1, lit([2, "0"]), None], [1, None, lit([2, "7"])],
                      [1, None, None], [0, VAR]]]
    var = [6, G, [4, [0, E], [5, [INTEGER, int_ranges, [0, []]]]], RANGE]
    fty = [
        [[X, None], [T, INTEGER]],
        [[X, BITS8, VAR]],
        [X, INTEGER],
        [3, VAR],
        True,
        True,
        2,
        True,
    ]
    lexpr = [5, [VAR], [[3, [1, X], [X, T]], [0]]]
    body = [
        [0, [[6, F, [[None, VAR]], 2, UNKNOWN]], RANGE],
        [1, False, [2, [[X, BITS8], [None, INTEGER]]], VAR, GENERATED],
        [2, lexpr, VAR, INT_RANGE],
    ]
    return [
        HEADER,
        FILE,
        [0, "b.isa"],
        *IDENTS,
        [2, [1, T, RANGE]],
        [2, [17, T, X, GENERATED]],
        [2, [13, "c_type", True, T, INT_LOC]],
        [2, [16, X, [3, VAR], lit([0, False]), INT_RANGE]],
        [2, const],
        [2, var],
        [2, [9, F, fty, body, [3, pos(2, 0, 9, 1), pos(4, 3, 40, 1)]]],
        [2, [8, F, fty, UNKNOWN]],
        [2, [10, F, [[X, None], [T, [2, "3"]]], RANGE]],
        [2, [11, "c_fn", False, F, [[X, [7, "y"]]], RANGE]],
        [2, [14, 1, [F], RANGE]],
        [2, [15, 26, [F], RANGE]],
    ]


def deep(depth):
    # A chain of negations around a variable, written directly because the
    # encoder above is recursive.
    return (encode(HEADER) + encode(FILE) + encode(IDENTS[0])
            + b"\x92\x02\x95\x07\x00\xc0" + b"\x93\x04\x00" * depth
            + encode(VAR) + encode(RANGE))


def forward(name=T, loc=RANGE):
    return [2, [1, name, loc]]


CASES = {
    "constructs": constructs,
    "version": lambda: [["iii-ast", 2]],
    "header": lambda: [["iii-ast", 1, "x"]],
    "unknown-entry": lambda: [HEADER, [7, 0]],
    "undefined-ident": lambda: [HEADER, FILE, *IDENTS, forward(name=9)],
    "undefined-file": lambda: [
        HEADER, FILE, *IDENTS, forward(loc=[3, pos(1, 0, 0, 3), pos(1, 1, 1)])
    ],
    "offset": lambda: [
        HEADER, FILE, *IDENTS, forward(loc=[3, pos(1, 0, -1), pos(1, 1, 1)])
    ],
    "arity": lambda: [HEADER, *IDENTS, [2, [1, T]]],
    "unknown-tag": lambda: [HEADER, *IDENTS, [2, [99, T, RANGE]]],
    "invalid-enum": lambda: [HEADER, *IDENTS, [2, [14, 5, [F], UNKNOWN]]],
    "bad-integer": lambda: [
        HEADER, *IDENTS, [2, [7, X, None, lit([2, "12a"]), UNKNOWN]]
    ],
    "ident-tag": lambda: [HEADER, [1, ["F", -1]]],
    "duplicate-ident": lambda: [HEADER, *IDENTS, [1, ["F", 0]]],
    "noncanonical": lambda: [
        HEADER, *IDENTS, [2, [7, X, None, lit([2, "-0"]), UNKNOWN]]
    ],
    "leading-zero": lambda: [
        HEADER, *IDENTS, [2, [7, X, None, lit([3, 8, "007"]), UNKNOWN]]
    ],
}


def main():
    name = sys.argv[1]
    if name == "deep":
        sys.stdout.buffer.write(deep(2000))
        return
    sys.stdout.buffer.write(b"".join(encode(v) for v in CASES[name]()))


if __name__ == "__main__":
    main()
