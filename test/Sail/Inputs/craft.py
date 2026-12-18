# Writes serialized Sail ASTs, most of them malformed, that exercise the error
# handling of the reader. The case name is the only argument and the output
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
    if isinstance(value, bytes):
        return value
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


HEADER = ["sail-ast", 1, "test"]
FILE = [0, "f.sail"]
UNIT_TYPE = [1, [1, "unit"]]
NO_ANNOT = [None, None, None, None]
NO_DEF_ANNOT = [None, None, None, False]


def node(desc):
    return [None, desc, None, None, None]


def definition(desc, def_annot=NO_DEF_ANNOT):
    return [2, [def_annot, desc]]


def register(type_index=0, def_annot=NO_DEF_ANNOT):
    return definition([15, NO_ANNOT, type_index, "r", None], def_annot)


WILD = node(1)
UNIT = node([2, 0])


def arm(body):
    return [NO_ANNOT, WILD, None, body]


def let(exp):
    return definition([5, WILD, exp])


def num(n):
    return node([2, [3, n]])


def deep_value(depth):
    # A unit literal inside nested vector values.
    prefix = b"\x95\xc0\x92\x1f" + b"\x92\x01\x91" * depth
    return prefix + b"\x07" + b"\xc0\xc0\xc0"


def chain(links, final, head_arms=None):
    link = [NO_ANNOT, UNIT, [arm(None)]]
    return node([34, UNIT, head_arms if head_arms is not None else [arm(None)],
                 [link] * links if isinstance(links, int) else links, final])


def deep_exp(depth, leaf_type=None):
    # Nested returns around a unit literal, written directly because the
    # encoder above is recursive.
    prefix = b"\x95\xc0\x92\x14"
    leaf = [None, [2, 0], leaf_type, None, None]
    return prefix * depth + encode(leaf) + b"\xc0\xc0\xc0" * depth


def tuple_types(count):
    # Types whose height is one more than their index, starting from unit.
    return [UNIT_TYPE] + [[1, [5, [i]]] for i in range(count)]


def case_values(name):
    if name == "magic":
        return [["aslref-ast", 1, "test"]]
    if name == "version":
        return [["sail-ast", 2, "test"]]
    if name == "unknown-entry":
        return [HEADER, [7, 0]]
    if name == "undefined-type":
        return [HEADER, register(type_index=5)]
    if name == "undefined-file":
        return [HEADER, UNIT_TYPE, register(def_annot=[[3, 1, 0, 1, 1], None, None, False])]
    if name == "constant-list":
        return [HEADER, [1, [0]]]
    if name == "small-string":
        return [HEADER, definition([9, 0, "5", "op"])]
    if name == "empty-list":
        return [HEADER, UNIT_TYPE, definition([15, [None, None, [], None], 0, "r", None])]
    if name == "arm-body":
        return [HEADER, let(node([16, UNIT, [arm(None)]]))]
    if name == "chain-end":
        return [HEADER, let(node([34, UNIT, [arm(None)], [], UNIT]))]
    if name == "arity":
        return [HEADER, definition([0, 1, 2])]
    if name == "unknown-tag":
        return [HEADER, definition([18, 0])]
    if name == "bad-hex":
        return [HEADER, let(node([2, [4, "0x1"]]))]
    if name == "deep":
        return [HEADER, definition([5, WILD, deep_exp(1001)])]
    if name == "truncated":
        return [HEADER, b"\x92\x02"]
    if name == "malformed-integer":
        return [HEADER, definition([9, 0, "12a", "op"])]
    if name == "leading-zero":
        return [HEADER, definition([9, 0, "0099999999999999999999", "op"])]
    if name == "precedence":
        return [HEADER, definition([9, 5, 1, "op"])]
    if name == "negative-position":
        return [HEADER, FILE, UNIT_TYPE, register(def_annot=[[0, -1, 0, 1, 1], None, None, False])]
    if name == "link-body":
        return [HEADER, let(chain([[NO_ANNOT, UNIT, [arm(UNIT)]]], node([16, UNIT, [arm(UNIT)]])))]
    if name == "chain-arms":
        return [HEADER, let(chain(0, node([16, UNIT, [arm(UNIT)]]), head_arms=[]))]
    if name == "unflattened":
        return [HEADER, let(node([16, UNIT, [arm(node([16, UNIT, [arm(UNIT)]]))]]))]
    if name == "chain-final":
        inner = chain(0, node([16, UNIT, [arm(UNIT)]]))
        return [HEADER, let(chain(0, inner))]
    if name == "deep-chain":
        return [HEADER, let(chain(1001, node([16, UNIT, [arm(UNIT)]])))]
    if name == "deep-type":
        return [HEADER] + tuple_types(1000)
    if name == "type-limit":
        return [HEADER] + tuple_types(999) + [register(type_index=999)]
    if name == "deep-reference":
        types = tuple_types(19)
        return [HEADER] + types + [definition([5, WILD, deep_exp(990, 19)])]
    if name == "reference-limit":
        types = tuple_types(19)
        return [HEADER] + types + [definition([5, WILD, deep_exp(990, 8)])]
    if name == "exp-limit":
        return [HEADER, definition([5, WILD, deep_exp(999)])]
    if name == "exp-over":
        return [HEADER, definition([5, WILD, deep_exp(1000)])]
    if name == "chain-limit":
        return [HEADER, let(chain(997, node([16, UNIT, [arm(UNIT)]])))]
    if name == "chain-over":
        return [HEADER, let(chain(998, node([16, UNIT, [arm(UNIT)]])))]
    if name == "bad-bin":
        return [HEADER, let(node([2, [5, "102"]]))]
    if name == "int-range":
        return [HEADER, definition([9, 0, 1 << 62, "op"])]
    if name == "empty-literals":
        return [HEADER, let(node([5, [node([2, [4, ""]]), node([2, [5, ""]])]]))]
    if name == "deep-value":
        return [HEADER, definition([5, WILD, deep_value(1001)])]
    if name == "links":
        links = [[NO_ANNOT, num(i), [arm(None)]] for i in (1, 2)]
        final = node([16, num(3), [arm(UNIT)]])
        return [HEADER, let(node([34, num(0), [arm(None)], links, final]))]
    if name == "definitions":
        mpat = lambda desc: [None, desc, None, None, None]
        mapcl = [NO_DEF_ANNOT, NO_ANNOT, [0, [NO_ANNOT, mpat([0, 0]), None], [NO_ANNOT, mpat([1, "y"]), None]]]
        funcl = [NO_DEF_ANNOT, NO_ANNOT, "f", arm(UNIT)]
        fundef = [NO_ANNOT, 1, [[], 0], [funcl]]
        return [
            HEADER,
            UNIT_TYPE,
            definition([3, NO_ANNOT, "m", None, [mapcl]]),
            definition([12, [NO_ANNOT, [0, "f", None]]]),
            definition([12, [NO_ANNOT, [1, funcl]]]),
            definition([7, "o", [[], 0], [], [[NO_DEF_ANNOT, [11, 1]]]]),
            definition([8, NO_ANNOT, "o", [[0, "'a", [1, 0]], [1, "x", "y"]]]),
            definition([16, [fundef]]),
        ]
    if name == "valid":
        inner = node([16, UNIT, [arm(node([2, [5, "1_0"]]))]])
        return [HEADER, let(node([34, UNIT, [arm(None)], [], inner]))]
    raise ValueError(name)


sys.stdout.buffer.write(b"".join(encode(v) for v in case_values(sys.argv[1])))
