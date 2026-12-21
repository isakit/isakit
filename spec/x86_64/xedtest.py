"""Compares the decoder that decoder.py generates with Intel XED.

    python3 xedtest.py EXTRACTED_DIR XED_KIT [--variants N] [--seed S]
        [--show N] [--random N] [--tree TREE]

XED_KIT is the kit directory of a built XED (obj/wkit after `python3
mfile.py` in a checkout of intelxed/xed next to intelxed/mbuild), whose
version should match the xed entry of data/versions.json of the SDM. The
script compiles a small program against the kit that decodes byte sequences
in 64-bit mode with every feature enabled, including the features that XED
otherwise decodes as NOPs or as older instructions.

XED_KIT may lack iforms that the SDM has, and sequences synthesized from those
iforms count as unknown instead of as mismatches. For each iform of
EXTRACTED_DIR/iforms.json and of the supplement, the script synthesizes N
byte sequences from its encoding string, varying the fields that the
encoding leaves free and some that it fixes, with a REX or REX2 prefix for
legacy encodings. It decodes each sequence with a model of
the generated decoder, which follows the prefix decoding of the SDM and the
plan of decoder.py, and with XED, and compares the XED iform of the iform
that the model selects, or #UD, with the result of XED. The model applies the
decode checks, the exception checks of encoding conditions, the register
checks, and the LOCK check of the selected iform, which raise #UD at
decoding, and its checks that the destination differs from a source and that
a mask is given, and every CPUID feature is present. With --random, the
script also decodes random byte sequences and lists the XED iforms of those
where the two differ without a known reason. With --tree, the sequences
are N windows drawn from each encoding of the tree that encodings.py writes,
and the script also fails when the model does not decode a window to the
iform of its encoding, or to #UD for a destination equal to a source.
Sequences of instructions that the SDM lacks are listed without failing, and
the others fail the test. Disagreements that the SDM code explains are counted
by reason (explain()), and the script reports the other mismatches by kind
and fails when there are any.
"""

import argparse
import collections
import json
import os
import random
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decoder  # noqa: E402

BATCH = r"""
#include <stdio.h>
#include "xed/xed-interface.h"

int main(int argc, char **argv) {
    xed_tables_init();
    if (argc > 1) {
        for (int i = 1; i < XED_IFORM_LAST; i++)
            printf("%s\n", xed_iform_enum_t2str((xed_iform_enum_t)i));
        return 0;
    }
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        unsigned char bytes[32];
        unsigned n = 0;
        for (char *p = line; p[0] && p[1] && n < sizeof bytes; p += 2) {
            unsigned v;
            if (sscanf(p, "%2x", &v) != 1) break;
            bytes[n++] = (unsigned char)v;
        }
        xed_decoded_inst_t d;
        xed_decoded_inst_zero(&d);
        xed_decoded_inst_set_mode(&d, XED_MACHINE_MODE_LONG_64,
                                  XED_ADDRESS_WIDTH_64b);
        xed3_operand_set_mpxmode(&d, 1);
        xed3_operand_set_cet(&d, 1);
        xed3_operand_set_lzcnt(&d, 1);
        xed3_operand_set_tzcnt(&d, 1);
        xed3_operand_set_cldemote(&d, 1);
        xed3_operand_set_prefetchit(&d, 1);
        xed3_operand_set_prefetchrst(&d, 1);
        xed3_operand_set_wbnoinvd(&d, 1);
        xed3_operand_set_p4(&d, 1);
        xed_error_enum_t e = xed_decode(&d, bytes, n);
        if (e == XED_ERROR_BUFFER_TOO_SHORT || e == XED_ERROR_INSTR_TOO_LONG)
            printf("LONG\n");
        else if (e != XED_ERROR_NONE)
            printf("UD\n");
        else
            printf("%s\n", xed_iform_enum_t2str(
                xed_decoded_inst_get_iform_enum(&d)));
    }
    return 0;
}
"""

LEGACY_PREFIXES = {0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x66, 0x67, 0xF0,
                   0xF2, 0xF3}


class Undefined(Exception):
    pass


def decode_context(code):
    """Returns the decoding state after the prefixes of an instruction, its
    space, map, and the position of its opcode byte, following
    Decode_Prefixes of the SDM in 64-bit mode."""
    env = {"osz": False, "rep": 0, "lock": False, "rex2": False, "W": 0,
           "R": 0, "R4": 0, "X": 0, "B": 0, "B4": 0,
           "asz": 64, "pp": 0, "LL": 0, "b": 0, "z": 0, "aaa": 0,
           "vvvv": 0, "v4": 0, "u": 0, "dsize": 64, "Config::MODEP5": False}
    rex = False
    i = 0
    while True:
        byte = code[i]
        if byte & 0xF0 == 0x40:
            rex = True
            env.update(W=(byte >> 3) & 1, R=(byte >> 2) & 1,
                       X=(byte >> 1) & 1, B=byte & 1)
        elif byte in LEGACY_PREFIXES:
            if byte == 0x66:
                env["osz"] = True
            elif byte == 0x67:
                env["asz"] = 32
            elif byte == 0xF0:
                env["lock"] = True
            elif byte in (0xF2, 0xF3):
                env["rep"] = byte
            rex = False
            env.update(W=0, R=0, X=0, B=0)
        else:
            break
        i += 1
    byte = code[i]
    conflict = env["lock"] or rex or env["osz"] or env["rep"] != 0
    if byte == 0x62:
        b1, b2, b3 = code[i + 1:i + 4]
        if conflict:
            raise Undefined("prefix before EVEX")
        env.update(R=(~b1 >> 7) & 1, X=(~b1 >> 6) & 1, B=(~b1 >> 5) & 1,
                   R4=(~b1 >> 4) & 1)
        env.update(W=b2 >> 7, vvvv=(~b2 >> 3) & 15, u=(b2 >> 2) & 1,
                   pp=b2 & 3, z=b3 >> 7, LL=(b3 >> 5) & 3, b=(b3 >> 4) & 1,
                   v4=(~b3 >> 3) & 1, aaa=b3 & 7)
        if env["z"] and not env["aaa"]:
            raise Undefined("EVEX.z without a mask")
        return env, "evex", b1 & 7, i + 4
    if byte == 0xC4:
        b1, b2 = code[i + 1:i + 3]
        if conflict:
            raise Undefined("prefix before VEX")
        env.update(R=(~b1 >> 7) & 1, X=(~b1 >> 6) & 1, B=(~b1 >> 5) & 1)
        env.update(W=b2 >> 7, vvvv=(~b2 >> 3) & 15, LL=(b2 >> 2) & 1,
                   pp=b2 & 3)
        return env, "vex", b1 & 31, i + 3
    if byte == 0xC5:
        b1 = code[i + 1]
        if conflict:
            raise Undefined("prefix before VEX")
        env.update(W=0, R=(~b1 >> 7) & 1, X=0, B=0, vvvv=(~b1 >> 3) & 15,
                   LL=(b1 >> 2) & 1, pp=b1 & 3)
        return env, "vex", 1, i + 2
    if byte == 0xD5:
        b1 = code[i + 1]
        if rex:
            raise Undefined("REX before REX2")
        env.update(rex2=True, W=(b1 >> 3) & 1, R=(b1 >> 2) & 1,
                   X=(b1 >> 1) & 1, B=b1 & 1, R4=(b1 >> 6) & 1,
                   B4=(b1 >> 4) & 1)
        return env, "legacy", b1 >> 7, i + 2
    if byte == 0x0F:
        if code[i + 1] == 0x38:
            return env, "legacy", 2, i + 2
        if code[i + 1] == 0x3A:
            return env, "legacy", 3, i + 2
        return env, "legacy", 1, i + 1
    return env, "legacy", 0, i


def model(code, decoding):
    """Returns the XED iform of the iform that the generated decoder calls
    for an instruction, or UD."""
    try:
        env, space, m, pos = decode_context(code)
    except Undefined:
        return "UD"
    key = (space, m, code[pos])
    if key not in decoding:
        return "UD"
    has_modrm, ordered = decoding[key]
    if has_modrm:
        modrm = code[pos + 1]
        env.update(mod=modrm >> 6, reg=(modrm >> 3) & 7, rm=modrm & 7)
    else:
        env.update(mod=0, reg=0, rm=0)
    for it, refined in ordered:
        conds = it.base + (it.refinements if refined else [])
        if all(c.evaluate(env) for c in conds):
            if not all(c.evaluate(env) for c in it.refinements + it.checks
                       if c not in it.synthesized):
                return "UD"
            checks = {c for c, f in it.data["exception_checks"]}
            if env["lock"] and "LockPrefix" in checks:
                return "UD"
            if env["aaa"] == 0 and "Mask_0" in checks:
                return "UD"
            if equal_registers(it, env):
                return "UD"
            return it.data["xed_iform"]
    return "UD"


def equal_registers(it, env):
    """Returns whether an iform raises #UD for a destination register equal
    to a source register."""
    checks = {c for c, f in it.data["exception_checks"]}
    dest = env["R4"] << 4 | env["R"] << 3 | env["reg"]
    src1 = env["v4"] << 4 | env["vvvv"]
    src2 = env["X"] << 4 | env["B"] << 3 | env["rm"]
    return ("Eq_dest_src1" in checks and dest == src1) or (
        "Eq_dest_src2" in checks and env["mod"] == 3 and dest == src2)


def tree_windows(path, iforms, rng, count):
    """Returns windows drawn from the conditions of the encodings of the tree
    that encodings.py writes, each with the iform of its encoding. An
    encoding is named after its iform, followed by two underscores and the
    bytes of its form when it has any."""
    with open(path) as f:
        tree = json.load(f)
    by_name = {it.name: it for it in iforms}
    width = tree["window"]
    cases = []

    def walk(node):
        for child in node.get("children", []):
            walk(child)
        for e in node.get("encodings", []):
            it = by_name[e["name"].split("__")[0]]
            pattern = e["condition"]["pattern"]
            exclude = e["condition"]["exclude"]
            drawn = 0
            for _ in range(100 * count):
                if drawn == count:
                    break
                bits = "".join(c if c != "x" else rng.choice("01")
                               for c in pattern)
                if any(all(x in ("x", b) for x, b in zip(q, bits))
                       for q in exclude):
                    continue
                value = int(bits, 2)
                cases.append((it, value.to_bytes(width // 8, "little")))
                drawn += 1

    walk(tree["root"])
    return cases


# Mismatches that the SDM code explains, as pages and iforms that raise #UD at
# execution for register numbers that XED rejects at decoding, and the
# divergences of the SDM code from XED that the script expects.
RUNTIME_UD = {"MOV_CR", "MOV_DR"}
SEGMENT_MOVES = {"MOV_GPRv_SEG", "MOV_MEMw_SEG", "MOV_SEG_GPR16",
                 "MOV_SEG_MEMw"}
TILE_DISTINCT = {"TDPBSSD-TDPBSUD-TDPBUSD-TDPBUUD", "TDPBF16PS", "TDPFP16PS",
                 "TCMMIMFP16PS-TCMMRLFP16PS"}
# XED iforms of instructions whose pages the SDM lacks, with the iforms of
# the SDM that decode their encodings.
MISSING_PAGES = {"WBNOINVD": "WBINVD", "JMPABS_ABSBRu64_APX": "MOV",
                 "PUSHP_GPR64": "PUSH", "POPP_GPR64": "POP"}


SDM_IFORMS = set()


def explain(it, code, theirs, env):
    """Returns why the SDM code and XED disagree on an instruction when the
    reason is known, or None."""
    if theirs == "LONG":
        return "the instruction is longer than 15 bytes, which Mem_Fetch rejects"
    if theirs == "UD" and code[0] == 0x62 and env["u"] == 0:
        return ("EVEX.U is clear, which the SDM code takes as an APX register "
                "extension")
    if theirs == "UD" and (it.data["page"] in RUNTIME_UD or (
            it.name in SEGMENT_MOVES and (env["reg"] > 5 or (
                it.name.startswith("MOV_SEG") and env["reg"] == 1)))):
        return "the iform raises #UD at execution for the register number"
    if theirs == "UD" and it.data["page"] in TILE_DISTINCT:
        tiles = [env["reg"], env["rm"], env["vvvv"] & 7]
        if len(set(tiles)) < 3:
            return "the operation raises #UD at execution for equal tiles"
    if theirs == "UD":
        for read, enc, label in it.data["operands"]:
            field = {"ModRM:reg": env["reg"], "ModRM:r/m": env["rm"]}
            if label.startswith("bnd") and field.get(enc, 0) > 3:
                return "the iform raises #UD at execution for the register number"
        if (it.data["page"] == "VCVTPH2PS-VCVTPH2PSX"
                and it.data["rm"] == "memory" and env["b"]):
            return "the SDM code implements broadcast that XED rejects"
    if MISSING_PAGES.get(theirs) == it.data["page"] or (
            it.data["page"] == "supplement" and theirs not in SDM_IFORMS):
        return "the SDM has no page for the instruction"
    return None


def modrm_bytes(rng, e, register):
    """Returns a ModRM byte, any SIB byte, and any displacement."""
    if e.modrm == "fixed":
        reg = e.reg if e.reg is not None else rng.randrange(8)
        rm = e.rm if e.rm is not None else rng.randrange(8)
        return [0xC0 | reg << 3 | rm]
    reg = e.reg if e.reg is not None else rng.randrange(8)
    rm = rng.randrange(8)
    if register is True:
        mod = 3
    elif register is False:
        mod = rng.randrange(3)
    else:
        mod = rng.randrange(4)
    out = [mod << 6 | reg << 3 | rm]
    if mod != 3 and rm == 4:
        sib = rng.randrange(256)
        out.append(sib)
        if mod == 0 and sib & 7 == 5:
            out += [rng.randrange(256) for _ in range(4)]
    if mod == 0 and rm == 5:
        out += [rng.randrange(256) for _ in range(4)]
    out += [rng.randrange(256) for _ in range({1: 1, 2: 4}.get(mod, 0))]
    return out


def synthesize(rng, it, register):
    """Returns a byte sequence for an iform, with random fields."""
    e = it.enc
    tail = [rng.randrange(256) for _ in range(12)]
    if e.space == "legacy":
        prefixes = []
        if rng.random() < 0.2:
            prefixes.append(0x67)
        if e.lock:
            prefixes.append(0xF0)
        if e.prefix in ("66", "F2", "F3"):
            prefixes.append(int(e.prefix, 16))
        elif e.prefix is None and rng.random() < 0.3:
            prefixes.append(rng.choice([0x66, 0xF2, 0xF3]))
        elif e.prefix == "NFx" and rng.random() < 0.3:
            prefixes.append(0x66)
        escape = {0: [], 1: [0x0F], 2: [0x0F, 0x38], 3: [0x0F, 0x3A]}[e.map]
        if e.map < 2 and rng.random() < 0.2:
            prefixes += [0xD5, e.map << 7 | rng.randrange(128)]
            escape = []
        elif rng.random() < 0.6:
            prefixes.append(0x40 | rng.randrange(16))
        opcode = e.opcode + (rng.randrange(8) if e.plus_r else 0)
        body = escape + [opcode]
        if e.modrm is not None:
            body += modrm_bytes(rng, e, register)
        return bytes(prefixes + body + tail)
    W = e.W if e.W is not None else rng.randrange(2)
    vvvv_field = 15 if rng.random() < 0.7 else rng.randrange(16)
    rxb = rng.randrange(8) if rng.random() < 0.5 else 7
    if e.space == "vex":
        L = e.L if e.L is not None else rng.randrange(2)
        if e.map == 1 and W == 0 and rxb & 3 == 3 and rng.random() < 0.5:
            head = [0xC5, (rxb >> 2) << 7 | vvvv_field << 3 | L << 2 | e.pp]
        else:
            head = [0xC4, rxb << 5 | e.map,
                    W << 7 | vvvv_field << 3 | L << 2 | e.pp]
    else:
        L = e.L if e.L is not None else rng.randrange(3)
        z = rng.randrange(2)
        aaa = rng.randrange(8)
        b = rng.randrange(2)
        if e.implied_length and register is True and rng.random() < 0.7:
            b = 1
        v_prime = 1 if rng.random() < 0.8 else 0
        r_prime = 1 if rng.random() < 0.8 else 0
        head = [0x62, rxb << 5 | r_prime << 4 | e.map,
                W << 7 | vvvv_field << 3 | 1 << 2 | e.pp,
                z << 7 | L << 5 | b << 4 | v_prime << 3 | aaa]
    modrm = modrm_bytes(rng, e, register) if e.modrm is not None else []
    return bytes(head + [e.opcode] + modrm + tail)


def random_sequence(rng):
    """Returns a random byte sequence with plausible prefixes, escapes, and
    VEX or EVEX prefixes."""
    head = []
    for _ in range(rng.choice([0, 0, 1, 2])):
        head.append(rng.choice([0x66, 0xF2, 0xF3, 0x67, 0xF0, 0x2E, 0x64]))
    kind = rng.random()
    if kind < 0.45:
        if rng.random() < 0.5:
            head.append(0x40 | rng.randrange(16))
        head += rng.choice([[], [0x0F], [0x0F, 0x38], [0x0F, 0x3A]])
    elif kind < 0.65:
        head = [0xC4, rng.randrange(256) & 0xE0 | rng.choice([1, 2, 3]),
                rng.randrange(256)]
    elif kind < 0.75:
        head = [0xC5, rng.randrange(256)]
    else:
        head = [0x62, rng.randrange(256) & 0xF7,
                rng.randrange(256) | 0x04, rng.randrange(256)]
    return bytes(head + [rng.randrange(256) for _ in range(14)])


def register_form(it):
    """Returns True for a register form, False for a memory form, and None
    when the iform does not use r/m."""
    for c in it.base:
        if c.isa == "mod == 0b11":
            return True
        if c.isa == "mod != 0b11":
            return False
    return None


def compile_batch(kit, work):
    source = os.path.join(work, "batch.c")
    binary = os.path.join(work, "batch")
    with open(source, "w") as f:
        f.write(BATCH)
    subprocess.run([os.environ.get("CC", "cc"), "-O2", "-I",
                    os.path.join(kit, "include"), source,
                    os.path.join(kit, "lib", "libxed.a"), "-o", binary],
                   check=True)
    return binary


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("extracted")
    parser.add_argument("xed_kit")
    parser.add_argument("--variants", type=int, default=4)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--show", type=int, default=5)
    parser.add_argument("--random", type=int, default=0, metavar="N",
                        help="also decode N random sequences and list what "
                        "XED decodes and the decoder does not")
    parser.add_argument("--tree", metavar="TREE",
                        help="decode windows drawn from the encodings of the "
                        "tree of encodings.py instead of sequences "
                        "synthesized from the iforms, and check that the "
                        "model selects the iform of each encoding")
    args = parser.parse_args()

    data, iforms = decoder.load(args.extracted)
    SDM_IFORMS.update(it.data["xed_iform"] for it in iforms
                      if it.data["page"] != "supplement")
    decoding, _ = decoder.plan(iforms)
    rng = random.Random(args.seed)
    randoms = [random_sequence(rng) for _ in range(args.random)]
    cases = []
    if args.tree:
        cases = tree_windows(args.tree, iforms, rng, args.variants)
    else:
        for it in iforms:
            register = register_form(it)
            for _ in range(args.variants):
                cases.append((it, synthesize(rng, it, register)))
    # A window of the tree decodes to the iform of its encoding, or to #UD
    # when the iform requires a destination that differs from a source.
    outside = collections.Counter()
    outside_examples = {}
    for it, code in cases if args.tree else []:
        ours = model(code, decoding)
        if ours == it.data["xed_iform"]:
            continue
        if ours == "UD":
            try:
                env, space, m, pos = decode_context(code)
            except Undefined:
                env = None
            if env and decoding.get((space, m, code[pos]), (False,))[0]:
                modrm = code[pos + 1]
                env.update(mod=modrm >> 6, reg=(modrm >> 3) & 7,
                           rm=modrm & 7)
                if equal_registers(it, env):
                    continue
        outside[it.name] += 1
        outside_examples.setdefault(it.name, (code.hex(), ours))
    if args.tree:
        print(f"xedtest.py: {len(cases)} windows of the tree, "
              f"{sum(outside.values())} that the model does not decode to "
              f"the iform of their encoding")
        for name, n in sorted(outside.items(), key=lambda x: -x[1])[:50]:
            code, ours = outside_examples[name]
            print(f"{n:6d}  {name}  {code}: model {ours}")

    with tempfile.TemporaryDirectory() as work:
        batch = compile_batch(args.xed_kit, work)
        result = subprocess.run(
            [batch], input="".join(c.hex() + "\n" for _, c in cases),
            capture_output=True, text=True, check=True)
        random_xed = subprocess.run(
            [batch], input="".join(c.hex() + "\n" for c in randoms),
            capture_output=True, text=True, check=True).stdout.split("\n")
        known = set(subprocess.run([batch, "iforms"], capture_output=True,
                                   text=True, check=True).stdout.split())
    xed = result.stdout.split("\n")[:len(cases)]
    # A window of the tree may hold an instruction longer than 15 bytes,
    # which Mem_Fetch rejects at execution.
    if not args.tree:
        xed = ["UD" if x == "LONG" else x for x in xed]

    by_xed = {}
    for it in iforms:
        by_xed.setdefault(it.data["xed_iform"], it)
    kinds = collections.Counter()
    examples = collections.defaultdict(list)
    matched = 0
    unknown = collections.Counter()
    explained = collections.Counter()
    for (it, code), theirs in zip(cases, xed):
        ours = model(code, decoding)
        if ours == theirs:
            matched += 1
            continue
        if it.data["xed_iform"] not in known:
            unknown[it.data["page"]] += 1
            continue
        try:
            env, _, _, pos = decode_context(code)
            modrm = code[pos + 1]
            env.update(mod=modrm >> 6, reg=(modrm >> 3) & 7, rm=modrm & 7)
        except (Undefined, IndexError):
            env = None
        chosen = by_xed.get(ours, it) if ours != "UD" else it
        reason = env and explain(chosen, code, theirs, env)
        if reason:
            explained[reason] += 1
            continue
        kind = ("model UD" if ours == "UD" else
                "XED UD" if theirs == "UD" else "different iform")
        key = (kind, it.data["page"])
        kinds[key] += 1
        if len(examples[key]) < args.show:
            examples[key].append((code.hex(), it.name, ours, theirs))
    print(f"xedtest.py: {matched} of {len(cases)} sequences agree, "
          f"{sum(unknown.values())} come from {len(unknown)} pages whose "
          f"iforms this XED does not know, {sum(explained.values())} "
          f"disagree for known reasons, {sum(kinds.values())} disagree "
          f"otherwise")
    for reason, n in sorted(explained.items(), key=lambda x: -x[1]):
        print(f"{n:6d}  known: {reason}")
    for (kind, page), n in sorted(kinds.items(), key=lambda x: -x[1]):
        print(f"{n:6d}  {kind:15s} {page}")
        for hexcode, name, ours, theirs in examples[(kind, page)]:
            print(f"          {hexcode}  from {name}: model {ours}, "
                  f"XED {theirs}")
    if randoms:
        sdm = {it.data["xed_iform"] for it in iforms}
        missing = collections.Counter()
        missing_examples = {}
        for code, theirs in zip(randoms, random_xed):
            ours = model(code, decoding)
            if ours == theirs or (ours == "UD" and theirs == "LONG"):
                continue
            if ours == "UD":
                kind = "not in the SDM" if theirs not in sdm else "rejected"
                if kind == "rejected":
                    kinds[("random", kind)] += 1
            else:
                it = by_xed[ours]
                if it.data["xed_iform"] not in known:
                    continue
                try:
                    env, _, _, pos = decode_context(code)
                    modrm = code[pos + 1]
                    env.update(mod=modrm >> 6, reg=(modrm >> 3) & 7,
                               rm=modrm & 7)
                except (Undefined, IndexError):
                    env = None
                if env and explain(it, code, theirs, env):
                    continue
                kind = "accepted" if theirs == "UD" else "different"
                kinds[("random", kind)] += 1
            missing[(kind, theirs if ours == "UD" else ours + " / " + theirs)] += 1
            missing_examples.setdefault(
                (kind, theirs if ours == "UD" else ours + " / " + theirs),
                code.hex())
        print(f"random: {len(randoms)} sequences, {sum(missing.values())} "
              f"where the decoder and XED differ for no known reason")
        for (kind, iform), n in sorted(missing.items(), key=lambda x: -x[1]):
            print(f"{n:6d}  {kind:15s} {iform}  {missing_examples[(kind, iform)]}")
    sys.exit(1 if kinds or outside else 0)


if __name__ == "__main__":
    main()
