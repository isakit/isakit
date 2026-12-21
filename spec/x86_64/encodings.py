"""Writes the encoding tree of the x86-64 specification.

    python3 encodings.py EXTRACTED_DIR OUTPUT [--sdm SDM_DIR]

EXTRACTED_DIR is the output directory of extract.py, and OUTPUT the JSON file
of the tree, in the format of docs/Encodings.md with an instruction window of
120 bits, the 15 bytes of the longest instruction, whose first byte is the
least significant. SDM_DIR is a checkout of the SDM, whose index gives the
titles of the instruction pages.

The tree follows the plan of decoder.py. For each opcode of each map, it
walks the iforms in the order that the generated decoder tries them, splits
the values of the decoding state on each variable that a guard or a check
still needs, and finds the iform that the decoder calls, or #UD, for each
part. A part becomes an encoding for each canonical form of the bytes before
the opcode that suits its iform: the operand-size prefix, the address-size
prefix, and no REX, REX, or REX2 (legacy maps 0 and 1) where the iform reads
what the prefix sets, F2 and F3 where it requires them, and each of these
where the decoder selects the iform because of the prefix, LOCK where the
iform requires it, and the FS and GS overrides where it addresses memory.
The decoder selects an iform because of a prefix when, without the prefix,
a condition that rejects an earlier iform would hold or a condition of the
iform would differ. VEX encodings have the three-byte form, and the
two-byte form for map 1, and EVEX encodings the four-byte form. The
prefixes come in the order LOCK, F2 or F3, segment, 66, 67, then REX or
REX2.

The decoding treats CPUID features as present, takes the operand size of
64-bit mode, and raises #UD, as the model of xedtest.py does, when a decode
check, a register check, or an exception check of an encoding condition
fails, for LOCK without an iform that requires it, for a mask register of
zero where the iform requires a mask, and for EVEX.z without a mask. The
checks that a destination differs from a source are left to the execution
of the iform. The bits that no guard or check tests stay free, and so do the
SIB byte, the displacement, and the immediate after the ModRM byte.

An encoding is named after its iform followed by the bytes of its form that
the iform does not require, such as ADD_GPRv_GPRv_01__66_REX. The groups of
the tree are the space, the map, the opcode, and the instruction page, which
is also the class of an encoding. The condition of a group fixes the bits
that every encoding in it fixes, and the encodings of different forms of an
opcode leave windows between them unallocated, so a group does not claim to
be covered by its encodings. The script checks that the encodings are
disjoint and lists the iforms that the decoder may call and no encoding
has.
"""

import argparse
import gzip
import itertools
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decoder  # noqa: E402

WINDOW = 120

# The bytes that the prefix decoding consumes in 64-bit mode, which no opcode
# of legacy map 0 can be, and the escapes of legacy map 1.
PREFIX_BYTES = ({0x26, 0x2E, 0x36, 0x3E, 0x62, 0x64, 0x65, 0x66, 0x67, 0xC4,
                 0xC5, 0xD5, 0xF0, 0xF2, 0xF3, 0x0F} | set(range(0x40, 0x50)))
ESCAPE_BYTES = {0x38, 0x3A}

# The classes of the values of each variable of the decoding state, each as
# the value that represents it, the bits of the variable that the class
# fixes, most significant first, and the bits of the values it leaves out.
# The guards and checks compare ModRM.mod with 11, EVEX.aaa and the low
# three bits of vvvv with 000, and test the other variables bit by bit or by
# value. checked_leaves() checks that the values of a class decode alike.
CLASSES = {
    "mod": [(3, "11", None), (0, "xx", "11")],
    "aaa": [(0, "000", None), (1, "xxx", "000")],
    "vvvv": [(0, "0000", None), (7, "0xxx", "0000"), (8, "1000", None),
             (15, "1xxx", "1000")],
}


def classes(var, width):
    """Returns the classes of a variable of a width."""
    if var in CLASSES:
        return CLASSES[var]
    return [(v, format(v, f"0{width}b"), None) for v in range(1 << width)]


class Form:
    """A canonical form of the bytes of an instruction up to its ModRM byte.
    Each byte is a list of eight slots, most significant first: a fixed bit,
    a free bit, or a bit of a variable, possibly inverted. constants holds
    the variables that the form fixes, widths the width of each variable
    that the form places in the window, prefixes the legacy prefixes before
    the opcode, rex the REX or REX2 prefix, and vex2 whether it has the
    two-byte VEX prefix."""

    def __init__(self, space):
        self.space = space
        self.bytes = []
        self.constants = {"dsize": 64, "Config::MODEP5": False, "osz": False,
                          "rep": 0, "lock": False, "rex2": False, "asz": 64}
        self.widths = {}
        self.prefixes = []
        self.rex = None
        self.vex2 = False

    def fixed(self, value):
        self.bytes.append([str((value >> (7 - i)) & 1) for i in range(8)])

    def field_byte(self, fields):
        """Appends a byte of fields, each a variable name with its width and
        whether the byte holds it inverted, a fixed value, or free bits."""
        slots = []
        for f in fields:
            if f[0] == "fixed":
                _, value, width = f
                slots += [str((value >> (width - 1 - i)) & 1)
                          for i in range(width)]
            elif f[0] == "free":
                slots += ["x"] * f[1]
            else:
                var, width, inverted = f
                self.widths[var] = width
                slots += [(var, width - 1 - i, inverted) for i in range(width)]
        assert len(slots) == 8
        self.bytes.append(slots)


def legacy_forms(m, opcode, has_modrm, options):
    """Yields the legacy forms of an opcode for the prefix options that some
    iform of the opcode suits."""
    for lock, rep, seg, osz, asz, rex in itertools.product(
            options["lock"], options["rep"], options["seg"], options["osz"],
            options["asz"], options["rex"]):
        if rex == "REX2" and m > 1:
            continue
        f = Form("legacy")
        f.prefixes = [p for p in (0xF0 if lock else 0, rep, seg,
                                  0x66 if osz else 0, 0x67 if asz else 0) if p]
        for p in f.prefixes:
            f.fixed(p)
        f.constants.update(osz=osz, rep=rep, lock=lock, asz=32 if asz else 64)
        f.rex = rex
        if rex == "REX":
            f.field_byte([("fixed", 4, 4), ("W", 1, False), ("R", 1, False),
                          ("free", 1), ("B", 1, False)])
            f.constants.update(R4=0, B4=0)
        elif rex == "REX2":
            f.fixed(0xD5)
            f.field_byte([("fixed", m, 1), ("R4", 1, False), ("free", 1),
                          ("B4", 1, False), ("W", 1, False), ("R", 1, False),
                          ("free", 1), ("B", 1, False)])
            f.constants.update(rex2=True)
        else:
            f.constants.update(W=0, R=0, B=0, R4=0, B4=0)
        if rex != "REX2":
            for e in {0: [], 1: [0x0F], 2: [0x0F, 0x38], 3: [0x0F, 0x3A]}[m]:
                f.fixed(e)
        f.fixed(opcode)
        add_modrm(f, has_modrm)
        yield f


def add_modrm(f, has_modrm):
    if has_modrm:
        f.field_byte([("mod", 2, False), ("reg", 3, False), ("rm", 3, False)])
    else:
        f.constants.update(mod=0, reg=0, rm=0)


def segment_prefixes(space, options):
    """Returns the starts of the forms of a space for the segment and
    address-size prefixes of the options, which precede a VEX or EVEX
    prefix."""
    out = []
    for seg in options["seg"]:
        for asz in options["asz"]:
            g = Form(space)
            prefixes = [p for p in (seg, 0x67 if asz else 0) if p]
            for p in prefixes:
                g.fixed(p)
            g.prefixes = prefixes
            g.constants.update(asz=32 if asz else 64)
            out.append(g)
    return out


def vex_forms(m, opcode, has_modrm, options):
    """Yields the VEX forms of an opcode of a map."""
    for g in segment_prefixes("vex", options):
        g.fixed(0xC4)
        g.field_byte([("R", 1, True), ("free", 1), ("B", 1, True),
                      ("fixed", m, 5)])
        g.field_byte([("W", 1, False), ("vvvv", 4, True), ("LL", 1, False),
                      ("pp", 2, False)])
        g.constants.update(R4=0, B4=0, b=0, z=0, aaa=0, v4=0, u=0)
        g.fixed(opcode)
        add_modrm(g, has_modrm)
        yield g
    if m != 1:
        return
    for g in segment_prefixes("vex", options):
        g.fixed(0xC5)
        g.field_byte([("R", 1, True), ("vvvv", 4, True), ("LL", 1, False),
                      ("pp", 2, False)])
        g.constants.update(W=0, B=0, R4=0, B4=0, b=0, z=0, aaa=0, v4=0, u=0)
        g.vex2 = True
        g.fixed(opcode)
        add_modrm(g, has_modrm)
        yield g


def evex_forms(m, opcode, options):
    """Yields the EVEX form of an opcode of a map for each segment and
    address-size prefix."""
    for g in segment_prefixes("evex", options):
        g.fixed(0x62)
        g.field_byte([("R", 1, True), ("free", 1), ("B", 1, True),
                      ("R4", 1, True), ("free", 1), ("fixed", m, 3)])
        g.field_byte([("W", 1, False), ("vvvv", 4, True), ("u", 1, False),
                      ("pp", 2, False)])
        g.field_byte([("z", 1, False), ("LL", 2, False), ("b", 1, False),
                      ("v4", 1, True), ("aaa", 3, False)])
        g.constants.update(B4=0)
        g.fixed(opcode)
        add_modrm(g, True)
        yield g


# The fields of the context that an iform reads, in its code, in the
# operations it calls, or in the shared functions that either passes the
# context to.
def uses(it, fields):
    return bool(set(it.data["context_fields"]
                    + it.data["operation_context_fields"]
                    + it.data["helper_context_fields"]) & fields)


def reads_osz(it):
    return uses(it, {"operand_size", "osz_prefix_present"})


def reads_asz(it):
    return uses(it, {"address_size"})


def addresses_memory(it):
    return (it.data["rm"] == "memory" or it.data["vsib"]
            or uses(it, {"segment"}))


# The encodings of operands that REX extends: the register numbers of the
# ModRM byte and of the opcode, and the base and index of a SIB byte.
REX_OPERANDS = {"ModRM:reg", "ModRM:r/m", "opcode[2:0]", "sib", "vsib"}


# A register operand reads REX through the helpers that compute its number,
# and a memory operand through the computation of its address, without the
# code of the iform naming a field of REX.
def reads_rex(it):
    return (uses(it, {"rex_w", "rex_r3", "rex_r4", "rex_b3", "rex_b4",
                      "rex_prefix_present", "operand_size"})
            or addresses_memory(it)
            or any(op[1] in REX_OPERANDS for op in it.data["operands"]))


REX_VARIABLES = {"W", "R", "B"}
REX2_VARIABLES = {"W", "R", "R4", "B", "B4", "rex2"}


def suits(f, it, read):
    """Returns whether a form is a canonical form of an iform, which the
    decoder selects for a part depending on the variables in read. A prefix
    belongs to the form when the iform requires it, reads what it sets, or
    the decoder selects it depending on what the prefix sets."""
    e = it.enc
    if f.constants["lock"] != e.lock:
        return False
    if (f.constants["rep"] and e.prefix != format(f.constants["rep"], "X")
            and "rep" not in read):
        return False
    if (f.constants["osz"] and e.prefix != "66" and not reads_osz(it)
            and "osz" not in read):
        return False
    if (f.constants["asz"] == 32 and not reads_asz(it)
            and "asz" not in read):
        return False
    if any(p in (0x64, 0x65) for p in f.prefixes) and not addresses_memory(it):
        return False
    if f.rex is not None and not reads_rex(it) and not read & (
            REX_VARIABLES if f.rex == "REX" else REX2_VARIABLES):
        return False
    return True


def options_of(ordered):
    """Returns the prefix options of the forms of an opcode, those that may
    suit some iform the decoder may call for it."""
    its = [it for it, _ in ordered]
    tested = frozenset().union(*(variables(c) for it in its
                                 for c in it.base + it.refinements
                                 + it.checks))
    reps = sorted({0xF2, 0xF3} if "rep" in tested else
                  {int(it.enc.prefix, 16) for it in its
                   if it.enc.prefix in ("F2", "F3")})
    return {
        "lock": [False] + ([True] if any(it.enc.lock for it in its) else []),
        "rep": [0] + reps,
        "seg": [0] + ([0x64, 0x65] if any(map(addresses_memory, its)) else []),
        "osz": [False] + ([True] if "osz" in tested or any(
            it.enc.prefix == "66" or reads_osz(it) for it in its) else []),
        "asz": [False] + ([True] if "asz" in tested
                          or any(map(reads_asz, its)) else []),
        "rex": [None] + (["REX", "REX2"] if tested & REX2_VARIABLES
                         or any(map(reads_rex, its)) else []),
    }


def variables(c):
    """Returns the variables of the decoding state that a condition tests,
    which leave out the CPUID features."""
    if not hasattr(c, "variables"):
        c.variables = frozenset(n for n in c.names
                                if not n.startswith("CPUID_"))
    return c.variables


def leaves(ordered, f, cache):
    """Returns each part of the values of the variables of a form with the
    iform that the decoder calls for it, or None for #UD, and the variables
    on which that choice depends. A part is an assignment of classes to the
    variables that the decoding tests. cache holds the parts of the forms of
    the opcode by their constants."""
    key = (tuple(sorted(f.constants.items())), tuple(sorted(f.widths.items())))
    if key not in cache:
        cache[key] = list(checked_leaves(ordered, f))
    return cache[key]


# The variables of the decoding state that the prefixes before the opcode
# set.
PREFIX_VARIABLES = frozenset({"osz", "asz", "rep", "lock", "rex2", "W", "R",
                              "B", "R4", "B4"})

# The variables that each prefix sets, with their values without it.
PREFIX_GROUPS = [
    {"osz": False}, {"asz": 64}, {"rep": 0}, {"lock": False},
    {"W": 0, "R": 0, "B": 0, "R4": 0, "B4": 0, "rex2": False},
]


def depends(c, names, env):
    """Returns the variables on which the value of a decided condition
    depends: the variables it tests other than those of prefixes, and those
    of each prefix without which its value differs."""
    if not names & PREFIX_VARIABLES:
        return names
    if not hasattr(c, "depends"):
        c.depends = {}
        c.order = sorted(names)
    key = tuple(env[n] for n in c.order)
    if key not in c.depends:
        out = names - PREFIX_VARIABLES
        value = c.evaluate(env)
        for group in PREFIX_GROUPS:
            if (names & group.keys()
                    and c.evaluate(dict(env, **group)) != value):
                out |= group.keys()
        c.depends[key] = out
    return c.depends[key]

MASK_REQUIRED = decoder.condition("context.evex_aaa != 0b000",
                                  lambda env: env["aaa"] != 0, ["aaa"])


def decisions(ordered):
    """Returns, for each iform that the decoder tries for an opcode, the
    conditions of its guard and the checks that raise #UD when it is
    called, with the variables of each condition."""
    out = []
    for it, refined in ordered:
        guard = it.base + (it.refinements if refined else [])
        checks = [c for c in it.refinements + it.checks
                  if c not in it.synthesized]
        names = {x for x, _ in it.data["exception_checks"]}
        if "Mask_0" in names:
            checks.append(MASK_REQUIRED)
        out.append((it, [(c, variables(c)) for c in guard],
                    [(c, variables(c)) for c in checks],
                    "LockPrefix" in names))
    return out


def checked_leaves(ordered, f):
    """Yields the parts of leaves() after checking that the values of each
    class of a part decode alike."""
    tried = decisions(ordered)

    def split(env, var):
        width = f.widths[var]
        for value, bits, excluded in classes(var, width):
            yield dict(env, **{var: value}), (var, bits, excluded)

    def decide(conditions, env):
        """Returns whether the conditions fail, with the variables of the
        failure, or the variables of the first undecided condition, or None
        when every condition holds. Among the failing conditions, one whose
        failure does not depend on prefixes is preferred, and a failure that
        depends on prefixes counts only when no condition is undecided, so
        that the parts attribute a failure to the other variables where
        they can."""
        keys = env.keys()
        found = failed = None
        for c, names in conditions:
            if keys >= names:
                if not c.evaluate(env):
                    blamed = depends(c, names, env)
                    if not blamed & PREFIX_VARIABLES:
                        return True, blamed
                    failed = failed or blamed
            elif found is None:
                found = names
        if failed is not None and found is None:
            return True, failed
        return False, found

    def walk(env, chosen, read):
        if f.space == "evex":
            for var in ("z", "aaa"):
                if var not in env:
                    for e, c in split(env, var):
                        yield from walk(e, chosen + [c], read)
                    return
            if env["z"] == 1 and env["aaa"] == 0:
                yield chosen, None, read
                return
        for it, guard, checks, lock_checked in tried:
            failing, names = decide(guard, env)
            if failing:
                read = read | names
                continue
            if names is None:
                failing, names = decide(checks, env)
                if failing:
                    yield chosen, None, read
                    return
            if names is not None:
                var = min(n for n in names if n not in env)
                for e, c in split(env, var):
                    yield from walk(e, chosen + [c], read)
                return
            read = read.union(*(depends(c, n, env) for c, n in guard + checks))
            if env["lock"] and lock_checked:
                yield chosen, None, read
            else:
                yield chosen, it, read
            return
        yield chosen, None, read

    def members(var, bits, excluded):
        width = len(bits)
        for v in range(1 << width):
            b = format(v, f"0{width}b")
            if (all(x in ("x", c) for x, c in zip(bits, b))
                    and b != excluded):
                yield v

    for chosen, it, read in walk(dict(f.constants), [], frozenset()):
        env = dict(f.constants)
        for var, bits, excluded in chosen:
            env[var] = next(members(var, bits, excluded))
        for var, bits, excluded in chosen:
            if excluded is None and "x" not in bits:
                continue
            for v in members(var, bits, excluded):
                other = list(walk(dict(env, **{var: v}), [], frozenset()))
                if len(other) != 1 or other[0][1] is not it:
                    raise decoder.DecodeError(
                        f"the values of the class {bits} of {var} decode "
                        f"differently")
        yield chosen, it, read


def condition_of(f, chosen):
    """Returns the pattern and the exclusions of a part of a form."""
    fixed, excluded = {}, []
    for var, bits, out in chosen:
        if var not in f.widths:
            continue
        fixed[var] = bits
        if out is not None:
            excluded.append((var, out))

    def render(values):
        out = []
        for slots in f.bytes:
            byte = ""
            for s in slots:
                if isinstance(s, str):
                    byte += s
                    continue
                var, bit, inverted = s
                bits = values.get(var)
                c = bits[len(bits) - 1 - bit] if bits else "x"
                if c != "x" and inverted:
                    c = "1" if c == "0" else "0"
                byte += c
            out.append(byte)
        out += ["x" * 8] * (WINDOW // 8 - len(out))
        return "".join(reversed(out))

    pattern = render(fixed)
    exclude = [render(dict(fixed, **{var: bits})) for var, bits in excluded]
    return pattern, exclude


def merge(conditions):
    """Merges pairs of conditions that differ in one bit of their patterns
    and their exclusions, until no pair does."""
    items = {(p, tuple(sorted(x))) for p, x in conditions}
    changed = True
    while changed:
        changed = False
        for bit in range(WINDOW):
            groups = {}
            for p, x in items:
                if p[bit] == "x":
                    continue
                key = (p[:bit] + "x" + p[bit + 1:],
                       tuple(sorted(e[:bit] + "x" + e[bit + 1:] for e in x)))
                groups.setdefault(key, []).append((p, x))
            for key, members in groups.items():
                zeros = [m for m in members if m[0][bit] == "0"]
                ones = [m for m in members if m[0][bit] == "1"]
                if zeros and ones:
                    items.discard(zeros[0])
                    items.discard(ones[0])
                    items.add(key)
                    changed = True
    return sorted(items)


def compress(conditions):
    """Returns a single condition for conditions of an encoding: the pattern
    of the bits they share, with the windows of it they leave out as
    exclusions, when that takes fewer conditions."""
    if len(conditions) < 2:
        return conditions
    shared = generalize([p for p, _ in conditions])

    def holes(cube):
        relevant = [(p, x) for p, x in conditions
                    if intersect(p, cube) is not None
                    and not any(contains(e, cube) for e in x)]
        if not relevant:
            return [(cube, ())]
        for p, x in relevant:
            if contains(p, cube) and not any(
                    intersect(e, cube) is not None for e in x):
                return []
        bit = next(i for p, x in relevant for q in (p, *x)
                   for i, c in enumerate(q) if c != "x" and cube[i] == "x")
        return (holes(cube[:bit] + "0" + cube[bit + 1:])
                + holes(cube[:bit] + "1" + cube[bit + 1:]))

    exclude = [p for p, _ in merge(holes(shared))]
    if len(exclude) >= len(conditions) * 2:
        return conditions
    return [(shared, tuple(exclude))]


def form_tokens(f, it):
    """Returns the bytes of a form that its iform does not require."""
    tokens = []
    for p in f.prefixes:
        if p == 0xF0 or (p in (0xF2, 0xF3, 0x66)
                         and it.enc.prefix == format(p, "X")):
            continue
        tokens.append({0x64: "FS", 0x65: "GS", 0x66: "66", 0x67: "67",
                       0xF2: "F2", 0xF3: "F3"}[p])
    if f.rex:
        tokens.append(f.rex)
    if f.vex2:
        tokens.append("VEX2")
    return tokens


def features_of(it):
    """Returns the expression of the CPUID features of an iform."""
    groups = it.data["cpuid"]
    terms = [[decoder.cpuid_feature(x, it.data["mnemonic"]) for x in g]
             for g in groups]
    terms = [[t for t in g if t != "True"] for g in terms]
    if not terms or not all(terms):
        return ""
    parts = [" && ".join(g) for g in terms]
    if len(parts) == 1:
        return parts[0]
    return " || ".join(f"({p})" if len(g) > 1 else p
                       for p, g in zip(parts, terms))


def generalize(patterns):
    """Returns the pattern that fixes the bits every pattern fixes alike."""
    out = list(patterns[0])
    for p in patterns[1:]:
        for i, c in enumerate(p):
            if out[i] != c:
                out[i] = "x"
    return "".join(out)


def intersect(a, b):
    out = []
    for x, y in zip(a, b):
        if x == "x":
            out.append(y)
        elif y == "x" or x == y:
            out.append(x)
        else:
            return None
    return "".join(out)


def contains(general, specific):
    return all(g == "x" or g == s for g, s in zip(general, specific))


def covered(pattern, exclude):
    """Returns whether the exclusions cover every window of a pattern."""
    overlapping = []
    for e in exclude:
        if intersect(pattern, e) is None:
            continue
        if contains(e, pattern):
            return True
        overlapping.append(e)
    if not overlapping:
        return False
    bit = next(i for i in range(len(pattern))
               if pattern[i] == "x" and overlapping[0][i] != "x")
    zero = pattern[:bit] + "0" + pattern[bit + 1:]
    one = pattern[:bit] + "1" + pattern[bit + 1:]
    return covered(zero, overlapping) and covered(one, overlapping)


def overlap(a, b):
    p = intersect(a[0], b[0])
    return p is not None and not covered(p, list(a[1]) + list(b[1]))


def check_disjoint(encodings):
    """Fails when two encodings share a window. The encodings are split on
    the bit that most of them fix until the parts are small."""
    def check(items):
        best, count = None, 0
        if len(items) > 24:
            for bit in range(WINDOW):
                column = [x[0][bit] for x in items]
                zeros, ones = column.count("0"), column.count("1")
                if zeros and ones and zeros + ones > count:
                    best, count = bit, zeros + ones
        if best is None:
            for i in range(len(items)):
                for j in range(i + 1, len(items)):
                    if overlap(items[i], items[j]):
                        raise decoder.DecodeError(
                            f"{items[i][2]} and {items[j][2]} overlap")
            return
        check([x for x in items if x[0][best] != "1"])
        check([x for x in items if x[0][best] != "0"])

    sys.setrecursionlimit(10000)
    check(encodings)


def titles(sdm):
    """Returns the titles of the instruction pages of the index of an SDM
    checkout, or none without one."""
    if not sdm:
        return {}
    with gzip.open(os.path.join(sdm, "data", "index.json.gz")) as f:
        index = json.load(f)
    return {row[7]: " ".join(row[2].split()) for row in index["instructions"]}


def build_tree(decoding, title_of):
    """Returns the root node of the tree, the number of encodings, and the
    names of the iforms that the decoder may call but no encoding has."""
    found = {}
    for (space, m, opcode), (has_modrm, ordered) in sorted(decoding.items()):
        if space == "legacy" and ((m == 0 and opcode in PREFIX_BYTES)
                                  or (m == 1 and opcode in ESCAPE_BYTES)):
            if ordered:
                raise decoder.DecodeError(
                    f"legacy map {m} opcode {opcode:02X} is a prefix")
            continue
        options = options_of(ordered)
        cache = {}
        if space == "legacy":
            forms = legacy_forms(m, opcode, has_modrm, options)
        elif space == "vex":
            forms = vex_forms(m, opcode, has_modrm, options)
        else:
            forms = evex_forms(m, opcode, options)
        for f in forms:
            for chosen, it, read in leaves(ordered, f, cache):
                if it is None or not suits(f, it, read):
                    continue
                if "__" in it.name:
                    raise decoder.DecodeError(
                        f"the iform {it.name} has two underscores in a row, "
                        f"which separate an iform from its form")
                tokens = form_tokens(f, it)
                name = it.name + ("__" + "_".join(tokens) if tokens else "")
                entry = found.setdefault(name, {
                    "it": it, "key": (space, m, opcode),
                    "label": " ".join(tokens), "conditions": []})
                entry["key"] = min(entry["key"], (space, m, opcode))
                entry["conditions"].append(condition_of(f, chosen))
    groups = {}
    count = 0
    flat = []
    for name, entry in sorted(found.items()):
        it = entry["it"]
        space, m, opcode = entry["key"]
        page = it.data["page"]
        for pattern, exclude in compress(merge(entry["conditions"])):
            encoding = {
                "name": name,
                "function": "X86::Execute",
                "condition": {"pattern": pattern, "exclude": list(exclude)},
                "class": page,
                "title": title_of.get(page, ""),
                "label": entry["label"],
                "mnemonic": it.data["mnemonic"],
            }
            features = features_of(it)
            if features:
                encoding["features"] = features
            (groups.setdefault(space, {}).setdefault(m, {})
             .setdefault(opcode, {}).setdefault(page, []).append(encoding))
            flat.append((pattern, exclude, name))
            count += 1
    check_disjoint(flat)
    called = {it.name for _, ordered in decoding.values() for it, _ in ordered}
    missing = sorted(called - {e["it"].name for e in found.values()})

    def node(key, value, children):
        patterns = [c["condition"]["pattern"] for c in children]
        return {key: value,
                "condition": {"pattern": generalize(patterns), "exclude": []},
                "children": children}

    spaces = []
    for space in ("legacy", "vex", "evex"):
        maps = []
        for m, opcodes in sorted(groups.get(space, {}).items()):
            nodes = []
            for opcode, pages in sorted(opcodes.items()):
                page_nodes = []
                for page, encodings in sorted(pages.items()):
                    patterns = [e["condition"]["pattern"] for e in encodings]
                    page_nodes.append({
                        "iclass": page,
                        "condition": {"pattern": generalize(patterns),
                                      "exclude": []},
                        "encodings": encodings})
                nodes.append(node("name", f"{space}_map{m}_{opcode:02X}",
                                  page_nodes))
            maps.append(node("name", f"{space}_map{m}", nodes))
        if maps:
            spaces.append(node("name", space, maps))
    root = node("name", "root", spaces)
    root["condition"]["pattern"] = "x" * WINDOW
    return root, count, missing


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("extracted", help="the output directory of extract.py")
    parser.add_argument("output", help="the JSON file of the tree")
    parser.add_argument("--sdm", help="a checkout of the SDM, for the titles "
                        "of the instruction pages")
    args = parser.parse_args()
    try:
        data, iforms = decoder.load(args.extracted)
        decoding, _ = decoder.plan(iforms)
        root, count, missing = build_tree(decoding, titles(args.sdm))
        tree = {"format": 1, "isa": "x86-64", "release": data["version"],
                "window": WINDOW, "root": root}
        with open(args.output, "w") as f:
            json.dump(tree, f, indent=1)
            f.write("\n")
        print(f"encodings.py: {count} encodings, {len(missing)} iforms "
              f"with no encoding", file=sys.stderr)
        for name in missing:
            print(f"  {name}", file=sys.stderr)
    except (decoder.DecodeError, OSError, json.JSONDecodeError,
            KeyError) as error:
        print(f"encodings.py: error: {error}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
