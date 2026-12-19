"""Generates the opcode dispatch of the x86-64 specification.

The SDM publishes the decoding of prefixes, which ends in Fetch_And_Execute
calling Decode_Legacy_0 to Decode_Legacy_3, Decode_VEX_1 to Decode_VEX_7, or
Decode_EVEX_1 to Decode_EVEX_7 with the address of the opcode byte, but not
those functions. This script generates them from the iforms that extract.py
lists in iforms.json, and from the iforms of the supplement in
supplement/iforms.json, which instructions the SDM lacks.

    python3 decoder.py EXTRACTED_DIR

It writes EXTRACTED_DIR/decoder.isa. Each function reads the opcode byte and,
when the encodings of the opcode have one, the ModRM byte, and calls the
first iform whose guard holds with the address that follows them, or raises
#UD when no guard holds. The decoder covers 64-bit mode, the mode of the
extracted iforms, and stops with Unimplemented_Instruction in other modes.

The guard of an iform tests the fields of its encoding string, whether the
ModRM byte addresses memory or names a register as the code of the iform
uses it, and the CPUID features of its cpuid groups. The memory forms of EVEX
instructions whose code does not read EVEX.b, which selects embedded
broadcast with a memory operand, require EVEX.b to be clear (SDM Vol. 2,
Exception Classifications of EVEX-Encoded Instructions). Where those leave
several iforms with different cores (iforms.json) for some instruction, the
guards of those iforms also test the decode checks of the iforms and their
exception checks of encoding conditions, the masking or zeroing variant of
EVEX instructions, embedded rounding, and the address size of JrCXZ, and the
iforms are tried in decreasing order of specificity. The script enumerates
the values of every variable that the guards of an opcode test and fails when
two iforms with different cores remain equally specific for some values.

Within the iforms of an opcode that share a base guard, when some test REX.W
in their exception checks, those are the variants for 64-bit mode and the
others the variants for 16-bit and 32-bit mode. Where the guards cannot tell
apart iforms with different cores otherwise, the script drops the variants
of other modes and lists them in EXTRACTED_DIR/decoder-other-modes.txt.

Iforms that take their operand size from the context although it does not
follow from the prefixes in 64-bit mode receive a context with the operand
size of 64-bit mode (FORCED_64 and DEFAULT_64).
"""

import argparse
import itertools
import json
import os
import re
import sys


class DecodeError(Exception):
    pass


HEX = re.compile(r"[0-9A-Fa-f]{2}")
IMMEDIATES = {"ib", "iw", "id", "io", "iz", "cb", "cw", "cd", "cp", "ct",
              "/is4"}
LEGACY_MAPS = {(): 0, ("0F",): 1, ("0F", "38"): 2, ("0F", "3A"): 3}
VEX_MAPS = {"0F": 1, "0F38": 2, "0F3A": 3, "MAP4": 4, "MAP5": 5, "MAP6": 6,
            "MAP7": 7}
VEX_PP = {"NP": 0, "66": 1, "F3": 2, "F2": 3}
# Vector lengths. The numeric forms imply the length without fixing the L'L
# bits, which hold the rounding control of embedded rounding or are ignored
# by scalar instructions.
VEX_L = {"L0": 0, "L1": 1, "L2": 2, "128": None, "256": None, "512": None,
         "LIG": None}
VEX_W = {"W0": 0, "W1": 1, "WIG": None}

# CPUID feature names of the cpuid groups of iforms that differ from the
# names of the variables that the SDM code uses for the same feature, the
# features that CPUID reports from the state of CR4, and Intel 64, which a
# processor in 64-bit mode supports.
CPUID_ALIASES = {
    "INTEL64": "True",
    "ADOXADCX": "CPUID_ADX",
    "AES": "CPUID_AESNI",
    "AMX_TILES": "CPUID_AMX_TILE",
    "KLSUPPORTED": "CPUID_KEY_LOCKER",
    "KLWIDE": "CPUID_AES_WIDE",
    "LAHF": "CPUID_LAHF_SAHF_64",
    "RDP": "CPUID_RDPID",
    "RDWRFSGS": "CPUID_FSGSBASE",
    "TSX_LDTRK": "CPUID_TSXLDTRK",
    "OSXSAVE": "(CR4.OSXSAVE == 0b1)",
    "OSPKU": "(CR4.PKE == 0b1)",
}

# The iforms of the CET feature are shadow-stack instructions except for
# ENDBR32 and ENDBR64, which belong to indirect branch tracking.
CET_IBT_MNEMONICS = {"ENDBR32", "ENDBR64"}

# Iforms that take their operand size from the context although it does not
# follow from the prefixes in 64-bit mode: near calls and jumps, whose
# operand size is forced to 64 bits (SDM Vol. 2, CALL and JMP), and near
# returns and the stack instructions, whose operand size defaults to 64 bits
# and is 16 bits with an operand-size prefix (SDM Vol. 2, RET, PUSH, POP,
# ENTER, and LEAVE).
FORCED_64 = re.compile(r"(CALL_NEAR|JMP_GPRv|JMP_MEMv)")
DEFAULT_64 = re.compile(r"(PUSH|POP|ENTER|LEAVE|RET_NEAR)(_|$)")

# Variants of other modes that the exception checks of their iforms do not
# mark. In 64-bit mode the memory operand of BNDMOV has 128 bits whatever the
# address size (SDM Vol. 2, BNDMOV).
OTHER_MODES = {"BNDMOV_BND_MEMq_0", "BNDMOV_BND_MEMq_1", "BNDMOV_MEMq_BND_0",
               "BNDMOV_MEMq_BND_1"}

# Pages whose instructions ignore ModRM.mod and name a register with r/m
# whatever its value (SDM Vol. 2, MOV_CR and MOV_DR).
MOD_IGNORED = {"MOV_CR", "MOV_DR"}

# The address size of JrCXZ, which selects the counter register it tests
# (SDM Vol. 2, Jcc).
ADDRESS_SIZES = {"JCXZ": 16, "JECXZ": 32, "JRCXZ": 64}

# Exception conditions that test only the encoding, as guards.
ENCODING_CONDITIONS = {
    "OSZ_Prefix": ("not context.osz_prefix_present",
                   lambda env: not env["osz"]),
    "REP_Not0": ("context.rep_prefix == 0", lambda env: env["rep"] == 0),
    "VEX_W_0": ("context.rex_w == 0b1", lambda env: env["W"] == 1),
    "VEX_W_1": ("context.rex_w == 0b0", lambda env: env["W"] == 0),
    "VEX_L_1": ("context.vex_LL == 0b00", lambda env: env["LL"] == 0),
}


class Encoding:
    """The fields of an encoding string that select an iform.

    space is legacy, vex, or evex. prefix is the mandatory prefix of a legacy
    encoding (66, F2, F3, NP, NFx, or None) and pp that of a VEX or EVEX
    encoding. modrm is None when the encoding has no ModRM byte, and otherwise
    the ModRM byte must have the reg field reg and the r/m field rm where
    they are not None, and mod 11 when register is set. plus_r marks an
    opcode whose low three bits name a register. implied_length marks a
    numeric vector length, and vsib a memory operand with a VSIB byte, which
    requires ModRM.rm to be 100.
    """

    def __init__(self):
        self.space = "legacy"
        self.map = 0
        self.opcode = None
        self.plus_r = False
        self.prefix = None
        self.lock = False
        self.pp = None
        self.L = None
        self.implied_length = False
        self.W = None
        self.modrm = None
        self.reg = None
        self.rm = None
        self.register = False
        self.vsib = False


def parse_modrm(enc, tokens):
    """Parses what follows the opcode: a fixed ModRM byte, a ModRM byte with
    a register in r/m (C0+i) or with a fixed r/m (11:rrr:000), /r, /digit,
    and immediates."""
    for t in tokens:
        if t in IMMEDIATES:
            continue
        if enc.modrm is not None:
            raise DecodeError(f"second ModRM token '{t}'")
        if HEX.fullmatch(t):
            b = int(t, 16)
            enc.modrm, enc.register = "fixed", True
            if b >> 6 != 3:
                raise DecodeError(f"fixed ModRM byte {t} with a memory form")
            enc.reg, enc.rm = (b >> 3) & 7, b & 7
        elif re.fullmatch(r"11:rrr:[01]{3}", t):
            enc.modrm, enc.register, enc.rm = "fixed", True, int(t[-3:], 2)
        elif re.fullmatch(r"[0-9A-Fa-f]{2}\+i", t):
            b = int(t[:2], 16)
            if b & 7 or b >> 6 != 3:
                raise DecodeError(f"unknown ModRM token '{t}'")
            enc.modrm, enc.register, enc.reg = "fixed", True, (b >> 3) & 7
        elif t == "/r":
            enc.modrm = "r"
        elif t == "/vsib":
            enc.modrm, enc.vsib = "r", True
        elif re.fullmatch(r"/[0-7]", t):
            enc.modrm, enc.reg = "digit", int(t[1])
        else:
            raise DecodeError(f"unknown token '{t}'")


def parse_legacy(enc, tokens):
    while tokens and tokens[0] in ("NP", "NFx", "LOCK"):
        if tokens[0] == "LOCK":
            enc.lock = True
        else:
            enc.prefix = tokens[0]
        tokens = tokens[1:]
    hexes = list(itertools.takewhile(lambda t: HEX.fullmatch(t), tokens))
    if len(hexes) >= 2 and hexes[0] == "9B":
        raise DecodeError("a WAIT prefix decodes as a separate instruction")
    if len(hexes) >= 2 and hexes[0] in ("66", "F2", "F3"):
        if enc.prefix is not None:
            raise DecodeError("two mandatory prefixes")
        enc.prefix = hexes[0]
        tokens = tokens[1:]
    escape = []
    if tokens and tokens[0] == "0F":
        escape = ["0F"]
        if len(tokens) > 2 and tokens[1] in ("38", "3A"):
            escape.append(tokens[1])
    enc.map = LEGACY_MAPS[tuple(escape)]
    tokens = tokens[len(escape):]
    if not tokens:
        raise DecodeError("no opcode")
    m = re.fullmatch(r"([0-9A-Fa-f]{2})(\+r)?", tokens[0])
    if not m:
        raise DecodeError(f"unknown opcode '{tokens[0]}'")
    enc.opcode = int(m.group(1), 16)
    enc.plus_r = m.group(2) is not None
    if enc.plus_r and enc.opcode & 7:
        raise DecodeError("+r on an opcode with nonzero low bits")
    parse_modrm(enc, tokens[1:])


def parse_vex(enc, tokens):
    fields = tokens[0].split(".")
    enc.space = fields[0].lower()
    for f in fields[1:]:
        if f in VEX_L:
            enc.L = VEX_L[f]
            enc.implied_length = f in ("128", "256", "512")
        elif f in VEX_PP:
            enc.pp = VEX_PP[f]
        elif f in VEX_MAPS:
            enc.map = VEX_MAPS[f]
        elif f in VEX_W:
            enc.W = VEX_W[f]
        else:
            raise DecodeError(f"unknown field '{f}'")
    if enc.pp is None or enc.map == 0:
        raise DecodeError("no pp or map")
    if len(tokens) < 2 or not HEX.fullmatch(tokens[1]):
        raise DecodeError("no opcode")
    enc.opcode = int(tokens[1], 16)
    parse_modrm(enc, tokens[2:])
    if enc.modrm is None:
        raise DecodeError("no ModRM byte")


def parse(text):
    """Returns the Encoding of an encoding string."""
    enc = Encoding()
    tokens = text.split()
    if not tokens:
        raise DecodeError("empty encoding")
    if tokens[0].startswith(("VEX.", "EVEX.")):
        parse_vex(enc, tokens)
    else:
        parse_legacy(enc, tokens)
    return enc


class Condition:
    """An expression of the ISA language over the decoding state, with an
    evaluator over an environment of that state for enumeration."""

    def __init__(self, isa, evaluate):
        self.isa = isa
        self.evaluate = evaluate


# The fields of Instruction_Context and the functions that decode checks
# read, with their names in the environment.
CONTEXT_FIELDS = {
    "context.vex_pp": "pp", "context.rex_w": "W", "context.vex_LL": "LL",
    "context.evex_b": "b", "context.evex_z": "z", "context.evex_aaa": "aaa",
    "context.vvvv": "vvvv", "context.evex_v4": "v4",
    "context.rep_prefix": "rep", "context.osz_prefix_present": "osz",
    "context.rex2_prefix_present": "rex2", "context.address_size": "asz",
    "context.evex_u": "u", "Data_Size_Of_Current_Mode()": "dsize",
    "context.rex_b3": "B", "context.rex_b4": "B4",
    "context.rex_r3": "R", "context.rex_r4": "R4",
}
WIDTHS = {"pp": 2, "W": 1, "LL": 2, "b": 1, "z": 1, "aaa": 3, "vvvv": 4,
          "v4": 1, "u": 1, "B": 1, "B4": 1, "R": 1, "R4": 1}
TOKEN = re.compile(r"\s*(\(|\)|\[|\]|:|==|!=|<=|>=|<|>|0b[01_]+|"
                   r"0x[0-9A-Fa-f_]+|\d+|Unsigned\(|"
                   r"[A-Za-z_][\w:.]*(?:\(\))?)")


class Value:
    """A value during the evaluation of a decode check: a Boolean, an
    integer, or a bit vector with its width."""

    def __init__(self, v, width=None):
        self.v, self.width = v, width


def tokenize(text):
    tokens, pos = [], 0
    text = text.strip()
    while pos < len(text):
        m = TOKEN.match(text, pos)
        if not m:
            raise DecodeError(f"cannot parse decode check '{text}'")
        tokens.append(m.group(1))
        pos = m.end()
    return tokens


def compile_check(text):
    """Returns a Condition for a decode check, an expression of a small
    subset of the ISA language."""
    tokens = tokenize(text)
    pos = [0]

    def peek():
        return tokens[pos[0]] if pos[0] < len(tokens) else None

    def take(expected=None):
        t = peek()
        if t is None or (expected is not None and t != expected):
            raise DecodeError(f"cannot parse decode check '{text}'")
        pos[0] += 1
        return t

    def primary():
        t = take()
        if t == "(":
            e = disjunction()
            take(")")
            return e
        if t.startswith("0b"):
            bits = t[2:].replace("_", "")
            return lambda env: Value(int(bits, 2), len(bits))
        if t.startswith("0x"):
            digits = t[2:].replace("_", "")
            return lambda env: Value(int(digits, 16), 4 * len(digits))
        if t == "Unsigned(":
            inner = disjunction()
            take(")")
            return lambda env: Value(inner(env).v)
        if t.isdigit():
            return lambda env: Value(int(t))
        if t in ("True", "False"):
            return lambda env: Value(t == "True")
        if t in CONTEXT_FIELDS:
            name = CONTEXT_FIELDS[t]
            atom = (lambda env: Value(env[name], WIDTHS.get(name)))
        elif re.fullmatch(r"(CPUID_|Config::)\w+", t):
            atom = (lambda env: Value(env.get(t, True)))
        else:
            raise DecodeError(f"unknown name '{t}' in decode check '{text}'")
        if peek() == "[":
            take("[")
            hi = int(take())
            lo = hi
            if peek() == ":":
                take(":")
                lo = int(take())
            take("]")
            inner = atom
            return lambda env: Value((inner(env).v >> lo) & ((1 << (hi - lo + 1)) - 1),
                                     hi - lo + 1)
        return atom

    def unary():
        if peek() == "not":
            take("not")
            inner = unary()

            def negate(env):
                x = inner(env)
                if x.width is None:
                    return Value(not x.v)
                return Value(~x.v & ((1 << x.width) - 1), x.width)
            return negate
        return primary()

    def comparison():
        left = unary()
        if peek() in ("==", "!=", "<", ">", "<=", ">="):
            op = take()
            right = unary()
            ops = {"==": lambda a, b: a == b, "!=": lambda a, b: a != b,
                   "<": lambda a, b: a < b, ">": lambda a, b: a > b,
                   "<=": lambda a, b: a <= b, ">=": lambda a, b: a >= b}
            f = ops[op]
            return lambda env: Value(f(left(env).v, right(env).v))
        return left

    def conjunction():
        e = comparison()
        while peek() == "and":
            take("and")
            a, b = e, comparison()
            e = (lambda a, b: lambda env: Value(a(env).v and b(env).v))(a, b)
        return e

    def disjunction():
        e = conjunction()
        while peek() == "or":
            take("or")
            a, b = e, conjunction()
            e = (lambda a, b: lambda env: Value(a(env).v or b(env).v))(a, b)
        return e

    expr = disjunction()
    if peek() is not None:
        raise DecodeError(f"cannot parse decode check '{text}'")
    names = {CONTEXT_FIELDS[t] for t in tokens if t in CONTEXT_FIELDS}
    names |= {t for t in tokens if t.startswith(("CPUID_", "Config::"))}
    c = Condition(f"({text})", lambda env: bool(expr(env).v))
    c.names = names
    return c


def condition(isa, evaluate, names):
    c = Condition(isa, evaluate)
    c.names = set(names)
    return c


def cpuid_feature(flag, mnemonic):
    """Returns the expression of a CPUID feature of a cpuid group."""
    if flag == "CET":
        return ("CPUID_CET_IBT" if mnemonic in CET_IBT_MNEMONICS
                else "CPUID_CET_SS")
    return CPUID_ALIASES.get(flag,
                             "CPUID_" + re.sub(r"[^A-Za-z0-9_]", "_", flag))


class Iform:
    """An iform with its encoding and the conditions of its guard: the base
    conditions, always tested, and the refinements, tested where they are
    needed to tell iforms apart. The refinements are the decode checks and
    exception checks of encoding conditions that the code of the iform
    tests, and the synthesized conditions that the decoder derives from the
    encoding, which the code does not test. The checks raise #UD when they
    fail for the iform that the guards select: the conditions on the
    register numbers of the encoding, and the decode checks of the iforms of
    the supplement, whose code does not test them."""

    def __init__(self, data):
        self.data = data
        self.name = data["name"]
        self.core = data["core"]
        self.enc = parse(data["encoding"])
        self.base = []
        self.refinements = []
        self.synthesized = []
        self.checks = []
        self.rank = 0


def legacy_prefix_condition(prefix):
    if prefix == "66":
        return condition("context.osz_prefix_present and context.rep_prefix == 0",
                         lambda env: env["osz"] and env["rep"] == 0, ["osz", "rep"])
    if prefix in ("F2", "F3"):
        value = 0xF2 if prefix == "F2" else 0xF3
        return condition(f"context.rep_prefix == {value}",
                         lambda env: env["rep"] == value, ["rep"])
    if prefix == "NP":
        return condition("not context.osz_prefix_present and context.rep_prefix == 0",
                         lambda env: not env["osz"] and env["rep"] == 0, ["osz", "rep"])
    if prefix == "NFx":
        return condition("context.rep_prefix == 0",
                         lambda env: env["rep"] == 0, ["rep"])
    raise DecodeError(f"unknown prefix '{prefix}'")


def field_condition(isa_name, env_name, value, width):
    bits = format(value, f"0{width}b")
    return condition(f"{isa_name} == 0b{bits}",
                     lambda env: env[env_name] == value, [env_name])


def evex_conditions(data, e):
    """Returns the conditions that EVEX encodings place on EVEX.b and EVEX.z
    (SDM Vol. 2, Exception Classifications of EVEX-Encoded Instructions).
    EVEX.b selects embedded broadcast with a memory operand, which the code
    of the iform implements, and embedded rounding or the suppression of
    exceptions with register operands, which the iform or its operations
    implement, and must be clear for instructions without them. The vector
    length 11 of EVEX.L'L is reserved, also for instructions that ignore the
    vector length, except where EVEX.L'L holds the rounding control of
    embedded rounding. EVEX.z must be clear for instructions whose
    destination is a mask register or memory, which do not support
    zeroing-masking."""
    out = []
    if data["rm"] == "memory":
        uses_b = "evex_b" in data["context_fields"]
    else:
        uses_b = "evex_b" in (data["context_fields"] +
                              data["operation_context_fields"])
    if not uses_b and not (e.implied_length and data["rm"] == "register"):
        out.append(field_condition("context.evex_b", "b", 0, 1))
    if e.L is None:
        if data["rm"] == "register" and uses_b:
            out.append(condition(
                "(context.vex_LL != 0b11 or context.evex_b == 0b1)",
                lambda env: env["LL"] != 3 or env["b"] == 1, ["LL", "b"]))
        else:
            out.append(condition("context.vex_LL != 0b11",
                                 lambda env: env["LL"] != 3, ["LL"]))
    written = [(enc, label) for read, enc, label in data["operands"]
               if not read]
    mask = any(enc == "ModRM:reg" and label.startswith("k")
               for enc, label in written)
    memory = (data["rm"] == "memory" and any(
        enc == "ModRM:r/m" for enc, _ in written)) or (
        data["vsib"] and not any(enc == "ModRM:reg" for enc, _ in written))
    if mask or memory:
        out.append(field_condition("context.evex_z", "z", 0, 1))
    return out


# Mask, tile, and bound register operands, which the code of an iform reads
# with three-bit register numbers, and the operands of the tile instructions,
# whose encodings the SDM leaves empty, with the fields that encode them.
REGISTER_FILES = re.compile(r"(k|tmm|bnd)\d*$")
TILE_OPERANDS = {"Unsigned(reg[2:0])": "ModRM:reg",
                 "Unsigned(rm[2:0])": "ModRM:r/m",
                 "Unsigned(context.vvvv[2:0])": "vvvv"}
# The register bits beyond the three that these operands use, for each field.
HIGH_BITS = {
    "ModRM:reg": [("context.rex_r3", "R"), ("context.rex_r4", "R4")],
    "vvvv": [("context.vvvv[3]", "vvvv"), ("context.evex_v4", "v4")],
    "ModRM:r/m": [("context.rex_b3", "B")],
}


def register_checks(data, space):
    """Returns the conditions that the register bits beyond the range of the
    mask, tile, and bound register operands of an iform are clear, as XED
    requires (SDM Vol. 2, Instruction Format). The memory forms of ModRM:r/m
    use those bits for the address. XED ignores them for a mask register in
    ModRM:r/m, and ignores REX2.R4 and REX2.B4 for bound registers."""
    fields = []
    for _, enc, label in data["operands"]:
        if enc == "" and label in TILE_OPERANDS:
            enc = TILE_OPERANDS[label]
        elif not REGISTER_FILES.match(label):
            continue
        enc = "vvvv" if enc.startswith("vvvv") else enc
        if enc == "ModRM:r/m" and (data["rm"] != "register"
                                   or label.startswith("k")):
            continue
        if enc in HIGH_BITS and enc not in fields:
            fields.append(enc)
    out = []
    for enc in fields:
        for isa, name in HIGH_BITS[enc]:
            if name == "R4" and space == "legacy":
                continue
            if name == "vvvv":
                out.append(condition(f"{isa} == 0b0",
                                     lambda env: env["vvvv"] & 8 == 0,
                                     ["vvvv"]))
            else:
                out.append(condition(f"{isa} == 0b0",
                                     lambda env, n=name: env[n] == 0, [name]))
    return out


def build(data):
    """Returns the Iform of an entry of iforms.json with its guard."""
    it = Iform(data)
    e = it.enc
    rank = 0
    if e.space == "legacy":
        if e.prefix is not None:
            it.base.append(legacy_prefix_condition(e.prefix))
            rank += {"NFx": 1, "NP": 2}.get(e.prefix, 3)
        if e.lock:
            it.base.append(condition("context.lock_prefix_present",
                                     lambda env: env["lock"], ["lock"]))
            rank += 4
    else:
        it.base.append(field_condition("context.vex_pp", "pp", e.pp, 2))
        if e.L is not None:
            it.base.append(field_condition("context.vex_LL", "LL", e.L, 2))
        if e.W is not None:
            it.base.append(field_condition("context.rex_w", "W", e.W, 1))
        if e.space == "evex":
            for c in evex_conditions(data, e):
                it.base.append(c)
    if e.modrm is not None and data["page"] not in MOD_IGNORED:
        if e.register or data["rm"] in ("register", "unused"):
            it.base.append(condition("mod == 0b11",
                                     lambda env: env["mod"] == 3, ["mod"]))
        elif data["rm"] == "memory":
            it.base.append(condition("mod != 0b11",
                                     lambda env: env["mod"] != 3, ["mod"]))
    if e.modrm is not None:
        if e.reg is not None:
            it.base.append(field_condition("reg", "reg", e.reg, 3))
        if e.rm is not None:
            it.base.append(field_condition("rm", "rm", e.rm, 3))
        if e.vsib or any(enc == "sib" for _, enc, _ in data["operands"]):
            it.base.append(field_condition("rm", "rm", 0b100, 3))
    groups = data["cpuid"]
    if groups:
        terms = [[f for f in (cpuid_feature(f, data["mnemonic"]) for f in g)
                  if f != "True"] for g in groups]
        if all(terms):
            isa = " or ".join(" and ".join(t) if len(t) == 1 and len(terms) == 1
                              else "(" + " and ".join(t) + ")" for t in terms)
            names = {f for t in terms for f in t if f.startswith("CPUID_")}
            it.base.append(condition(
                f"({isa})",
                lambda env, terms=terms: any(all(env.get(f, True) for f in t)
                                             for t in terms), names))
    for text in data["decode_checks"]:
        it.refinements.append(compile_check(text))
    it.checks = register_checks(data, e.space)
    if data["page"] == "supplement":
        it.checks += it.refinements
    for cond, fault in data["exception_checks"]:
        if cond in ENCODING_CONDITIONS and fault == "#UD":
            isa, f = ENCODING_CONDITIONS[cond]
            names = {"OSZ_Prefix": ["osz"], "REP_Not0": ["rep"],
                     "VEX_W_0": ["W"], "VEX_W_1": ["W"],
                     "VEX_L_1": ["LL"]}[cond]
            it.refinements.append(condition(isa, f, names))
    if e.space == "evex" and not any(c.isa == "context.evex_z == 0b0"
                                     for c in it.base):
        kinds = " ".join(data["variants"])
        if "Zeroing" in kinds:
            it.synthesized.append(condition("context.evex_z == 0b1",
                                            lambda env: env["z"] == 1, ["z"]))
        elif "Masking" in kinds:
            it.synthesized.append(condition("context.evex_z == 0b0",
                                            lambda env: env["z"] == 0, ["z"]))
    mnemonic = data["mnemonic"]
    if mnemonic in ADDRESS_SIZES:
        size = ADDRESS_SIZES[mnemonic]
        it.synthesized.append(condition(f"context.address_size == {size}",
                                        lambda env: env["asz"] == size, ["asz"]))
    it.refinements += it.synthesized
    it.rank = rank
    return it


def add_rounding_conditions(iforms):
    """Distinguishes the register forms of EVEX instructions with embedded
    rounding, whose encodings imply the vector length, from their other
    register forms, whose encodings fix the L'L bits."""
    def fixed(o, it):
        return (o.enc.space == "evex" and o.enc.L is not None
                and o.data["rm"] == "register"
                and o.data["mnemonic"] == it.data["mnemonic"])

    rounding = [it for it in iforms if it.enc.space == "evex"
                and it.enc.implied_length and it.enc.L is None
                and it.data["rm"] == "register"
                and any(fixed(o, it) for o in iforms)]
    for it in rounding:
        c = condition("context.evex_b == 0b1", lambda env: env["b"] == 1, ["b"])
        it.refinements.append(c)
        it.synthesized.append(c)
        for o in iforms:
            if fixed(o, it) and not any(c.isa == "context.evex_b == 0b0"
                                        for c in o.refinements):
                c = condition("context.evex_b == 0b0",
                              lambda env: env["b"] == 0, ["b"])
                o.refinements.append(c)
                o.synthesized.append(c)


# The values of the variables of the decoding state in 64-bit mode. The
# values of vvvv cover each bit pattern that a decode check distinguishes.
DOMAINS = {
    "osz": [False, True], "rep": [0, 0xF2, 0xF3], "lock": [False, True],
    "rex2": [False, True], "W": [0, 1], "asz": [32, 64], "dsize": [64],
    "mod": [0, 3], "reg": range(8), "rm": range(8), "pp": range(4),
    "LL": range(4), "b": [0, 1], "z": [0, 1], "aaa": [0, 1], "u": [0, 1],
    "vvvv": [0b0000, 0b0111, 0b1000, 0b1111], "v4": [0, 1], "B": [0, 1],
    "B4": [0, 1], "R": [0, 1], "R4": [0, 1],
}


def names_of(conditions):
    return set().union(*(c.names for c in conditions)) if conditions else set()


def select(candidates, env, refine):
    """Returns the iforms that the decoder may call for an environment: the
    most specific of those whose guards hold."""
    matching = []
    for it in candidates:
        conds = it.base + (it.refinements if refine(it) else [])
        if all(c.evaluate(env) for c in conds):
            matching.append(it)
    if not matching:
        return []
    top = max(specificity(it, refine) for it in matching)
    return [it for it in matching if specificity(it, refine) == top]


def specificity(it, refine):
    """Returns the order of preference of an iform among those whose guards
    hold. An iform of the supplement with a priority comes first. The
    variants of an instruction for 64-bit mode are those whose exception
    checks test REX.W, so a refined iform with such a check comes next, then
    the iform with the more specific mandatory prefix, then the iform with
    more refinements."""
    priority = it.data.get("priority", 0)
    if not refine(it):
        return (priority, 0, it.rank, 0)
    tests_w = any(c.isa in ("context.rex_w == 0b0", "context.rex_w == 0b1")
                  for c in it.refinements)
    return (priority, int(tests_w), it.rank, len(it.refinements))


def environments(conditions):
    """Yields every assignment of the variables that the conditions test,
    with every CPUID feature present."""
    names = sorted(n for n in names_of(conditions)
                   if not n.startswith("CPUID_"))
    domains = [DOMAINS.get(n, [False, True]) for n in names]
    for values in itertools.product(*domains):
        yield dict(zip(names, values))


def tests_w(it):
    return any(c.isa in ("context.rex_w == 0b0", "context.rex_w == 0b1")
               for c in it.refinements)


def other_modes(candidates, conflicts):
    """Returns the variants of other modes among the families of the
    conflicting iforms. Iforms with the same base guard form a family, and
    when some members of a family test REX.W in their exception checks, those
    are the variants for 64-bit mode and the others the variants for 16-bit
    and 32-bit mode."""
    families = {}
    for it in candidates:
        key = tuple(sorted(c.isa for c in it.base))
        families.setdefault(key, []).append(it)
    found = set()
    for members in families.values():
        if (any(it.name in conflicts for it in members)
                and any(tests_w(it) for it in members)):
            found |= {it.name for it in members if not tests_w(it)}
    return found


def order_key(it, refine):
    """Orders iforms for the decoder: more specific first, and among equally
    specific ones, those with fewer checks first."""
    spec = specificity(it, refine)
    return (tuple(-x for x in spec), len(it.refinements), it.name)


def assignments(candidates, refine):
    """Yields every assignment of the variables that the guards and checks
    test, with the candidates whose base guards hold. The variables of the
    refinements and checks are enumerated only for the candidates that match
    the base variables."""
    base = [c for it in candidates for c in it.base]
    for env in environments(base):
        matching = [it for it in candidates
                    if all(c.evaluate(env) for c in it.base)]
        if not matching:
            yield env, matching
            continue
        extra = [c for it in matching for c in it.refinements + it.checks]
        names = sorted(n for n in names_of(extra) - set(env)
                       if not n.startswith("CPUID_"))
        domains = [DOMAINS.get(n, [False, True]) for n in names]
        for values in itertools.product(*domains):
            yield dict(env, **dict(zip(names, values))), matching


def cpuid_names(it):
    return {n for c in it.base + it.refinements for n in c.names
            if n.startswith("CPUID_")}


def conflicts_of(candidates, refine):
    """Returns the iforms involved in environments where the most specific
    matching iforms have different outcomes, different cores or #UD from the
    checks of some of them but not others, or where their decode checks all
    raise #UD and those of a less specific iform do not. Besides the
    environments with every CPUID feature present, it considers those where
    the features of one matching iform are absent, so that the iforms after
    it are tried."""
    conflicts = set()
    for env, matching in assignments(candidates, refine):
        if len(matching) < 2:
            continue
        variants = [(env, matching)]
        for it in matching:
            absent = cpuid_names(it)
            if absent:
                knocked = dict(env, **{n: False for n in absent})
                variants.append((knocked, matching))
        for e, m in variants:
            chosen = select(m, e, refine)
            decoded = {it.core if all(c.evaluate(e) for c in it.refinements)
                       else "UD" for it in chosen}
            outcomes = {it.core if all(c.evaluate(e)
                                       for c in it.refinements + it.checks)
                        else "UD" for it in chosen}
            accepting = [it for it in m if it not in chosen and all(
                c.evaluate(e) for c in it.base + it.refinements)]
            if len(outcomes) > 1 or (decoded == {"UD"} and accepting):
                conflicts.update(it.name for it in matching)
    return conflicts


def resolve(key, candidates):
    """Decides which iforms of an opcode need their refinements and which are
    variants of other modes, and checks that the guards select iforms with
    one core for every environment. Returns the iforms in the order in which
    the decoder tries them, each with whether it is refined, and the iforms
    dropped as variants of other modes."""
    refined, dropped = set(), set()

    def refine(it):
        return it.name in refined

    while True:
        active = [it for it in candidates if it.name not in dropped]
        conflicts = conflicts_of(active, refine)
        if not conflicts:
            break
        if not conflicts <= refined:
            refined |= conflicts
            continue
        modes = other_modes(active, conflicts)
        if not modes:
            names = ", ".join(sorted(conflicts))
            raise DecodeError(f"{key}: no guard tells apart {names}")
        dropped |= modes
    order = sorted(active, key=lambda it: order_key(it, refine))
    reachable = set()
    for env, matching in assignments(active, refine):
        for it in order:
            if it in matching and all(
                    c.evaluate(env)
                    for c in (it.refinements if refine(it) else [])):
                reachable.add(it.name)
                break
    return ([(it, refine(it)) for it in order if it.name in reachable],
            [it for it in candidates if it.name in dropped])


def operand_size(it):
    """Returns the expression of the operand size that an iform receives in
    64-bit mode, or None when it receives that of the prefixes. An iform
    whose operand size defaults to 64 bits takes 16 bits with 66 unless
    REX.W is set."""
    name = it.name
    if FORCED_64.match(name):
        return "64"
    if DEFAULT_64.match(name) and "FAR" not in name:
        return ("if context.rex_w == 0b0 and context.osz_prefix_present "
                "then 16 else 64")
    return None


SPACES = {"legacy": ("Decode_Legacy", range(0, 4)),
          "vex": ("Decode_VEX", range(1, 8)),
          "evex": ("Decode_EVEX", range(1, 8))}


def emit_call(it, refined, modrm, indent):
    conds = it.base + (it.refinements if refined else [])
    terms = []
    for c in conds:
        if c.isa not in terms and c.isa != "(True)":
            terms.append(c.isa)
    guard = " and ".join(terms) or "True"
    args_ip = "ip + 2" if modrm else "ip + 1"
    size = operand_size(it)
    lines = [f"{indent}if {guard} then"]
    checks = " and ".join(c.isa for c in it.checks if c.isa not in terms)
    if checks:
        lines.append(f"{indent}    if not ({checks}) then "
                     f"Report_Invalid_Opcode!(); endif;")
    ctx = "context"
    if size is not None:
        lines.append(f"{indent}    var adjusted := context;")
        lines.append(f"{indent}    adjusted.operand_size := {size};")
        ctx = "adjusted"
    lines.append(f"{indent}    {it.data['function']}?({args_ip}, {ctx}, "
                 f"opcode, mod, reg, rm);")
    lines.append(f"{indent}    return;")
    lines.append(f"{indent}endif;")
    return lines


def plan(iforms):
    """Returns, for each opcode of each map as (space, map, opcode), whether
    its encodings have a ModRM byte and the iforms that the decoder tries, in
    order, each with whether it is refined, and the names of the iforms
    dropped as variants of other modes."""
    groups = {}
    for it in iforms:
        e = it.enc
        for op in ([e.opcode + k for k in range(8)] if e.plus_r
                   else [e.opcode]):
            groups.setdefault((e.space, e.map, op), []).append(it)
    result = {}
    mode_variants = set()
    for key in sorted(groups):
        space, m, op = key
        candidates = groups[key]
        modrm = {it.enc.modrm is not None for it in candidates}
        if len(modrm) > 1:
            raise DecodeError(f"{space} map {m} opcode {op:02X}: "
                              f"encodings with and without ModRM")
        ordered, dropped = resolve(f"{space} map {m} opcode {op:02X}",
                                   candidates)
        mode_variants.update(it.name for it in dropped)
        result[key] = (modrm.pop(), ordered)
    return result, mode_variants


def generate(decoding):
    """Returns the source of the decoder for the plan of plan()."""
    out = []
    for space, (prefix, maps) in SPACES.items():
        for m in maps:
            name = f"{prefix}_{m}"
            out.append(f"function {name}?(ip : Bits(64), context : "
                       f"Instruction_Context)")
            out.append("begin")
            out.append("    if not In_64Bit_Mode() then")
            out.append(f'        Unimplemented_Instruction("{name} outside '
                       f'64-bit mode");')
            out.append("    endif;")
            opcodes = sorted(op for (s, mm, op) in decoding
                             if s == space and mm == m)
            if not opcodes:
                out.append("    Report_Invalid_Opcode!();")
                out.append("end")
                out.append("")
                continue
            out.append("    let opcode := Mem_Fetch?(ip, 8);")
            out.append("    case opcode of")
            for op in opcodes:
                has_modrm, ordered = decoding[(space, m, op)]
                out.append(f"        when 0x{op:02X} =>")
                if has_modrm:
                    out.append("            let modrm := Mem_Fetch?(ip + 1, 8);")
                    out.append("            let mod := modrm[7:6];")
                    out.append("            let reg := modrm[5:3];")
                    out.append("            let rm := modrm[2:0];")
                else:
                    out.append("            let mod := 0b00;")
                    out.append("            let reg := 0b000;")
                    out.append("            let rm := 0b000;")
                for it, refined in ordered:
                    out += emit_call(it, refined, has_modrm, " " * 12)
                out.append("            Report_Invalid_Opcode!();")
            out.append("        otherwise =>")
            out.append("            Report_Invalid_Opcode!();")
            out.append("    endcase;")
            out.append("end")
            out.append("")
    return "\n".join(out)


SUPPLEMENT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                          "supplement", "iforms.json")

# The values of the fields of iforms.json that the iforms of the supplement
# may leave out.
DEFAULTS = {"page": "supplement", "opcode": None, "sizes": {}, "cpuid": [],
            "decode_checks": [], "exception_checks": [], "variants": [],
            "context_fields": [], "operation_context_fields": [],
            "helper_context_fields": [],
            "operands": [], "vsib": False}


def load(directory):
    """Returns iforms.json of an extracted directory and its iforms with
    their guards, together with the iforms of the supplement."""
    with open(os.path.join(directory, "iforms.json")) as f:
        data = json.load(f)
    with open(SUPPLEMENT) as f:
        extra = json.load(f)["iforms"]
    for d in extra:
        for key, value in DEFAULTS.items():
            d.setdefault(key, value)
        d.setdefault("body", d["function"])
        d.setdefault("core", d["function"])
    iforms = [build(d) for d in data["iforms"] + extra
              if d["name"] not in OTHER_MODES]
    add_rounding_conditions(iforms)
    return data, iforms


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("extracted", help="the output directory of extract.py")
    args = parser.parse_args()
    try:
        data, iforms = load(args.extracted)
        decoding, mode_variants = plan(iforms)
        text = generate(decoding)
        called = {it.name for _, ordered in decoding.values()
                  for it, _ in ordered}
        with open(os.path.join(args.extracted, "decoder-other-modes.txt"), "w") as f:
            f.write("\n".join(sorted(mode_variants)) + "\n")
        header = (f"// Generated by spec/x86_64/decoder.py from the iforms "
                  f"of the Intel SDM ({data['version']}).\n\n")
        with open(os.path.join(args.extracted, "decoder.isa"), "w") as f:
            f.write(header + text)
        cores = {it.core for it in iforms if it.name in called}
        rest = [it for it in iforms
                if it.name not in called and it.name not in mode_variants]
        equivalent = [it for it in rest if it.core in cores]
        print(f"decoder.py: {len(called)} iforms reachable, "
              f"{len(equivalent)} behave as reachable ones, "
              f"{len(mode_variants)} variants of other modes, "
              f"{len(rest) - len(equivalent)} unreachable",
              file=sys.stderr)
    except (DecodeError, OSError, json.JSONDecodeError, KeyError) as error:
        print(f"decoder.py: error: {error}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
