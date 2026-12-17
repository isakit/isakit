# Writes malformed serialized ASL ASTs that exercise the error handling of the
# reader and the importer. The case name is the only argument and the output
# goes to stdout.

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


HEADER = ["aslref-ast", 5, "DEV"]
FILE = [0, "f.asl"]
BOOL_TYPE = [1, 4]


def global_decl(keyword=3, type_index=0, pos=None):
    return [2, [pos, [1, keyword, "g", type_index, None]]]


def deep_expr(depth):
    # A chain of negations around a variable, written directly because the
    # encoder above is recursive.
    leaf = encode([None, [1, "x"], None])
    return b"\x93\xc0\x93\x04\x01" * depth + leaf + b"\xc0" * depth


def case_bytes(name):
    if name == "unknown-entry":
        return [HEADER, [7, 0]]
    if name == "undefined-type":
        return [HEADER, global_decl(type_index=5)]
    if name == "undefined-file":
        return [HEADER, BOOL_TYPE, global_decl(pos=[3, 1, 0, 1, 1])]
    if name == "line-range":
        return [HEADER, FILE, BOOL_TYPE, global_decl(pos=[0, 1 << 40, 0, 1, 1])]
    if name == "arity":
        return [HEADER, [2, [None, [2, "T"]]]]
    if name == "unknown-tag":
        return [HEADER, [2, [None, [9, "T"]]]]
    if name == "invalid-enum":
        return [HEADER, BOOL_TYPE, global_decl(keyword=7)]
    if name == "short-seq":
        body = [0, [None, [1, [[None, 0]]]]]
        func = [0, "f", [], [], body, None, 0, None, None, None, False]
        return [HEADER, [2, [None, func]]]
    if name == "bad-literal":
        literal = [None, [0, [3, "'012'"]], None]
        return [HEADER, BOOL_TYPE, [2, [None, [1, 3, "g", 0, literal]]]]
    if name == "unknown-identifier":
        bad = [None, [1, "nope"], 0]
        good = [None, [0, [1, True]], 0]
        return [
            HEADER,
            BOOL_TYPE,
            [2, [None, [1, 2, "bad", 0, bad]]],
            [2, [None, [1, 2, "good", 0, good]]],
        ]
    if name == "deep":
        prefix = encode(HEADER) + encode(BOOL_TYPE)
        decl = b"\x92\x02\x92\xc0\x95\x01\x03\xa1g\x00" + deep_expr(100000)
        return prefix + decl
    raise SystemExit("unknown case " + name)


def main():
    result = case_bytes(sys.argv[1])
    if isinstance(result, list):
        result = b"".join(encode(v) for v in result)
    sys.stdout.buffer.write(result)


main()
