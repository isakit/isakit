"""Extracts the executable x86-64 specification from the Intel SDM XML.

The SDM repository holds the shared definitions in data/definitions.xml.gz and
one file per instruction page in data/instruction. This script assembles them
into source files of Intel's ISA language that the isa-tools interpreter iii
reads.

    python3 extract.py SDM_DIR OUTPUT_DIR [--iforms REGEX]

OUTPUT_DIR receives four files.

definitions.isa holds the shared definitions outside the Std namespace, which
the stdlib.isa of iii provides. Functions that the SDM publishes without a
body become builtin declarations, with a builtin setter for a getter that the
SDM publishes alone for a getter and setter pair.

operations.isa holds one function Instr_NAME for each instruction operation.
The parameters are the inputs of the operation, with the types that
INPUT_TYPES corrects, the result is its output or a tuple of its outputs, and
the function is marked as throwing when its code calls a function marked with
? or ! or throws. Operations that several pages repeat are emitted once.

iforms.isa holds one function IForm::NAME for each iform valid in 64-bit mode,
except those of the pages in INVALID_IN_64BIT, which the XML marks valid
against their pages. It takes the address after the opcode and any ModRM
byte, the decoded Instruction_Context, the last opcode byte, and the fields
of the ModRM byte, and binds address_size, operand_size, and
stack_address_size when the code reads them without binding them. The code sections follow in the order of the
XML: decode arguments, operand reads, decode checks, then the exception checks
of the iform, then the execution. An exception check names its condition and
fault instead of giving code, and becomes a conditional call of the fault.
CHECKS corrects the exception checks of iforms whose XML disagrees with their
pages, and DECODE_CHECKS adds the decode checks that the XML omits.
EVAL(e) is the expression e, CPUID(X) is the absence of CPUID_X, the VMX forms
hold in VMX non-root operation, and Eq_a_b compares the register numbers a_reg
and b_reg that the iform binds. Every other condition is a predicate
Exception_Condition::NAME that the supplement defines.

iforms.json describes each extracted iform for the decoder: its function, XED
iform, instruction page, mnemonic, encoding, opcode, encoding sizes, CPUID
groups, how it uses the r/m field, its decode checks and exception checks,
the variant kinds of the operations it calls, the fields of the context that
it and those operations read, its operands, and digests of its function.
The encodings of the pages of MANDATORY_66 have the prefix 66 where the XML
writes NFx, and the encodings of ENCODINGS are corrected.

--iforms restricts the iforms to the names that REGEX matches in full. The
extraction fails on any construct it does not understand, and on duplicate
definitions that differ.
"""

import argparse
import gzip
import hashlib
import json
import os
import re
import sys
import xml.etree.ElementTree as ET


class ExtractError(Exception):
    pass


# The parameters of every iform function. The decoder passes the address that
# follows the opcode and any ModRM byte, the decoded prefixes, the last opcode
# byte, and the fields of the ModRM byte.
IFORM_PARAMS = [
    ("ip", "Bits(64)"),
    ("context", "Instruction_Context"),
    ("opcode", "Bits(8)"),
    ("mod", "Bits(2)"),
    ("reg", "Bits(3)"),
    ("rm", "Bits(3)"),
]

# Variables that iform code reads without binding them, with the expressions
# that give their values.
IMPLICIT = {
    "address_size": "context.address_size",
    "operand_size": "context.operand_size",
    "stack_address_size": "Stack_Address_Size(SS)",
}

IFORM_SECTIONS = ["decode_args", "read_instr", "decode_checks",
                  "exception_checks"]
EXECUTE_SECTIONS = ["pre_execute", "execute", "post_execute"]

FAULTS = {
    "#UD": "Report_Invalid_Opcode!()",
    "#NM": "Report_Not_Available_Exception!()",
    "#GP": "Report_General_Protection_Exception!(Zero(32))",
    "CHECK_X87": "FP87::Check_For_Pending_Unmasked_Floating_Point_Exceptions?()",
}

# Named conditions whose arguments are operands of the iform instead of the
# context.
CONDITION_ARGS = {
    "INVPCID_Type": "src",
}

# Conditions written as a call, whose arguments are expressions of the iform.
CONDITION_CALLS = {"Tile_Not_Valid"}

# Inputs of operations whose published type contradicts the code of the
# operation, with the published and the corrected type. PCMPISTRM passes its
# sources to a function of 128-bit values, as the other PCMPxSTRx operations
# declare them.
INPUT_TYPES = {
    ("PCMPISTRM", "src1"): ("Bits(register_size)", "Bits(128)"),
    ("PCMPISTRM", "src2"): ("Bits(register_size)", "Bits(128)"),
}

# Pages whose iforms the XML marks valid in 64-bit mode although the page
# lists them as invalid in 64-bit mode and raises #UD there.
INVALID_IN_64BIT = {"BOUND", "POPA-POPAD", "PUSHA-PUSHAD"}

# Pages whose legacy encodings the XML writes with the NFx prefix although
# their opcode tables require the mandatory prefix 66.
MANDATORY_66 = {"ADCX", "GF2P8AFFINEINVQB", "GF2P8AFFINEQB", "GF2P8MULB",
                "MOVDIR64B", "PCMPESTRI", "PCMPESTRM", "PCMPISTRI",
                "PCMPISTRM", "WRUSSD-WRUSSQ"}

# Encodings that the XML writes without a constraint of the opcode table of
# their page, with the published and the corrected encoding. TILEZERO
# requires ModRM.mod = 11 and ModRM.rm = 000.
ENCODINGS = {
    "TILEZERO_TMMu32": ("VEX.L0.F2.0F38.W0 49 /r",
                        "VEX.L0.F2.0F38.W0 49 11:rrr:000"),
}

# Decode checks that the XML of an iform omits, added after the published
# ones. The moffs forms of MOV raise #UD with REX2, which the XML states for
# each of them except MOV_OrAX_MEMv, whose opcode with REX2 encodes JMPABS.
DECODE_CHECKS = {
    "MOV_OrAX_MEMv": ["not context.rex2_prefix_present"],
}

# Exception checks that the XML of an iform omits or adds against its page,
# as the checks to add after the published ones and the checks to remove.
# The legacy forms of GF2P8MULB and PCLMULQDQ omit the checks of the Type 4
# class that their pages cite, and the VEX.128 forms of the AES instructions
# require VAES although their pages require AES and AVX.
TYPE4_LEGACY = (("CR4_OSFXSR_0", "#UD"), ("CR0_EM_1", "#UD"),
                ("CR0_TS_1", "#NM"))
VAES = (("CPUID(VAES)", "#UD"),)
CHECKS = {
    "GF2P8MULB_XMMu8_MEMu8": (TYPE4_LEGACY, ()),
    "GF2P8MULB_XMMu8_XMMu8": (TYPE4_LEGACY, ()),
    "PCLMULQDQ_XMMdq_MEMdq_IMMb": (TYPE4_LEGACY, ()),
    "PCLMULQDQ_XMMdq_XMMdq_IMMb": (TYPE4_LEGACY, ()),
    "VAESDEC_XMMdq_XMMdq_MEMdq": ((), VAES),
    "VAESDEC_XMMdq_XMMdq_XMMdq": ((), VAES),
    "VAESDECLAST_XMMdq_XMMdq_MEMdq": ((), VAES),
    "VAESDECLAST_XMMdq_XMMdq_XMMdq": ((), VAES),
    "VAESENC_XMMdq_XMMdq_MEMdq": ((), VAES),
    "VAESENC_XMMdq_XMMdq_XMMdq": ((), VAES),
    "VAESENCLAST_XMMdq_XMMdq_MEMdq": ((), VAES),
    "VAESENCLAST_XMMdq_XMMdq_XMMdq": ((), VAES),
    "VAESIMC_XMMdq_MEMdq": ((), VAES),
    "VAESIMC_XMMdq_XMMdq": ((), VAES),
    "VAESKEYGENASSIST_XMMdq_MEMdq_IMMb": ((), VAES),
    "VAESKEYGENASSIST_XMMdq_XMMdq_IMMb": ((), VAES),
}

CALL_MARK = re.compile(r"[A-Za-z_][\w:]*[?!]\s*\(")
FUNCTION = re.compile(r"^function\s", re.M)
BEGIN = re.compile(r"^\s*begin\b", re.M)
GETTER = re.compile(r"function\s+([A-Za-z_][\w:]*)(\[[^\]]*\])?\s*->\s*(.+)",
                    re.S)


def code_of(element):
    """Returns the lines of the code children of an element."""
    return [c.text or "" for c in element.findall("code")]


def indent(lines, prefix="    "):
    return [prefix + line if line.strip() else "" for line in lines]


def can_throw(lines):
    """Returns whether code may throw, judged by the exception marks of its
    calls and by throw statements."""
    text = "\n".join(lines)
    return bool(CALL_MARK.search(text) or re.search(r"\bthrow\b", text))


def builtin(name, chunk, getter_setter):
    """Returns the builtin declarations for a function published without a
    body.

    The SDM publishes some getter and setter pairs as the prototype of the
    getter alone, and the setter is declared alongside it.
    """
    prototype = chunk.strip()
    if "//" in prototype or ";" in prototype:
        raise ExtractError(f"{name}: unexpected text after the prototype of "
                           f"a function without a body")
    decls = [f"__builtin {prototype};"]
    getter = GETTER.fullmatch(prototype)
    if getter_setter and getter:
        n, index, result = getter.groups()
        decls.append(f"__builtin function {n}{index or ''} := "
                     f"value : {result};")
    return "\n".join(decls) + "\n"


def definitions(root):
    """Returns the source of the shared definitions and the number of
    functions declared without a body.

    The standard library in the namespace Std is left to the stdlib.isa of
    iii. A function published without a body becomes a builtin declaration.
    """
    out = []
    builtins = 0
    for d in root.findall("definition"):
        name = d.get("name")
        if d.findtext("category") == "stdlib" and name.startswith("Std::"):
            continue
        for op in d.findall("operation"):
            text = "\n".join(code_of(op))
            starts = [m.start() for m in FUNCTION.finditer(text)]
            if not starts:
                out.append(text.rstrip())
                continue
            heads = [text[s:].split("\n", 1)[0] for s in starts]
            getter_setter = (d.get("kind") == "GetterSetter"
                             and not any(":=" in h for h in heads))
            chunks = [text[:starts[0]]]
            for start, end in zip(starts, starts[1:] + [len(text)]):
                chunk = text[start:end]
                if not BEGIN.search(chunk):
                    chunk = builtin(name, chunk, getter_setter)
                    builtins += 1
                chunks.append(chunk)
            out.append("".join(chunks).rstrip())
    return "\n\n".join(s for s in out if s) + "\n", builtins


def input_type(op, element, corrected):
    """Returns the type of an input of an operation, corrected when
    INPUT_TYPES lists it."""
    key = (op.get("name"), element.get("name"))
    published = element.get("type")
    if key not in INPUT_TYPES:
        return published
    expected, correction = INPUT_TYPES[key]
    if published != expected:
        raise ExtractError(f"Instr_{key[0]}: input {key[1]} has type "
                           f"{published} instead of {expected}")
    corrected.add(key)
    return correction


def operation(op, corrected):
    """Returns the function of an instruction operation.

    The operation lists its inputs and outputs, and its code declares the
    outputs and assigns them. The function takes the inputs as parameters
    and returns the outputs, as a tuple when there are several.
    """
    name = "Instr_" + op.get("name")
    inputs = [(i.get("name"), input_type(op, i, corrected))
              for i in op.findall("input")]
    outputs = [(o.get("name"), o.get("type")) for o in op.findall("output")]
    for n, t in inputs + outputs:
        if not n or not t:
            raise ExtractError(f"{name}: an input or output has no type")
    body = code_of(op)
    mark = "?" if can_throw(body) else ""
    params = ", ".join(f"{n} : {t}" for n, t in inputs)
    head = f"function {name}{mark}({params})"
    if len(outputs) == 1:
        head += f" -> {outputs[0][1]}"
        body = body + [f"return {outputs[0][0]};"]
    elif outputs:
        head += " -> (" + ", ".join(t for _, t in outputs) + ")"
        body = body + ["return (" + ", ".join(n for n, _ in outputs) + ");"]
    return "\n".join([head, "begin"] + indent(body) + ["end"])


def split_args(text):
    """Splits the arguments of a condition such as Name(a, b), when the
    parenthesis after the name closes at the end of the condition."""
    m = re.fullmatch(r"([A-Za-z_]\w*)\((.*)\)", text, re.S)
    if not m:
        return None, None
    depth = 0
    for i, c in enumerate(text[m.start(2) - 1:]):
        depth += {"(": 1, ")": -1}.get(c, 0)
        if depth == 0 and i < len(text) - m.start(2):
            raise ExtractError(f"unknown condition '{text}'")
    return m.group(1), m.group(2)


def condition(text):
    """Translates the condition of an exception check into an expression.

    EVAL holds an expression of the language, CPUID names a feature whose
    absence raises the fault, and the VMX forms hold in VMX non-root
    operation. Eq_a_b compares the register numbers a_reg and b_reg that the
    iform binds. Every other name is a predicate of the supplement in the
    namespace Exception_Condition.
    """
    text = text.strip()
    if text == "TRUE":
        return "True"
    head, args = split_args(text)
    non_root = "Exception_Condition::In_VMX_NonRoot(context)"
    if head == "EVAL":
        return f"({args})"
    if head == "CPUID":
        if not re.fullmatch(r"\w+", args):
            raise ExtractError(f"unknown CPUID condition '{text}'")
        return f"not CPUID_{args}"
    if head == "VMX_EVAL":
        return f"({non_root} and then ({args}))"
    m = re.fullmatch(r"VMX_EXEC_([123])\((\w+)\s*(==|!=)\s*(0b[01]+)\)", text)
    if m:
        n, field, op, value = m.groups()
        return (f"({non_root} and then "
                f"VM_Exec_Controls{n}().{field} {op} {value})")
    if head is not None:
        if head not in CONDITION_CALLS:
            raise ExtractError(f"unknown condition '{text}'")
        return f"Exception_Condition::{head}({args})"
    m = re.fullmatch(r"Eq_([a-z]\w*?)_([a-z]\w*)", text)
    if m:
        return f"({m.group(1)}_reg == {m.group(2)}_reg)"
    if not re.fullmatch(r"[A-Za-z_]\w*", text):
        raise ExtractError(f"unknown condition '{text}'")
    arg = CONDITION_ARGS.get(text, "context")
    return f"Exception_Condition::{text}({arg})"


def fault(text):
    text = text.strip()
    if text in FAULTS:
        return FAULTS[text]
    m = re.fullmatch(r"VMEXIT\((\w+)\)", text)
    if m:
        return f"VM_Exit!({m.group(1)})"
    raise ExtractError(f"unknown fault '{text}'")


def binds(lines, name):
    pattern = re.compile(r"\b(let|var)\s+\(?[^:=;]*\b" + name + r"\b")
    return any(pattern.search(line) for line in lines)


def uses(lines, name):
    pattern = re.compile(r"(?<![.\w])" + name + r"\b")
    return any(pattern.search(line) for line in lines)


def exception_checks(name, code):
    """Returns the exception checks of an iform as pairs of a condition and a
    fault, corrected when CHECKS lists the iform."""
    checks = [((c.findtext("exception_condition") or "").strip(),
               (c.findtext("exception_fault") or "").strip())
              for c in code.findall("exception_check")]
    added, removed = CHECKS.get(name, ((), ()))
    for check in added:
        if check in checks:
            raise ExtractError(f"{name}: already has the check {check}")
    for check in removed:
        if check not in checks:
            raise ExtractError(f"{name}: no check {check} to remove")
    return [c for c in checks if c not in removed] + list(added)


def iform(element):
    """Returns the function of an iform.

    The sections of its code run in the order of the XML, with the exception
    checks after the checks written as code and before the execution.
    """
    name = element.get("name")
    code = element.find("instr_code")
    if code is None:
        raise ExtractError(f"{name}: no instr_code")
    known = set(IFORM_SECTIONS + EXECUTE_SECTIONS + ["exception_check"])
    for child in code:
        if child.tag not in known:
            raise ExtractError(f"{name}: unknown section '{child.tag}'")
    body = []
    for section in IFORM_SECTIONS:
        s = code.find(section)
        if s is None:
            raise ExtractError(f"{name}: no section '{section}'")
        if section == "decode_checks":
            body += decode_check_lines(element)
        else:
            body += code_of(s)
    for text, fault_text in exception_checks(name, code):
        body.append(f"if {condition(text)} then {fault(fault_text)}; endif;")
    for section in EXECUTE_SECTIONS:
        s = code.find(section)
        if s is None:
            raise ExtractError(f"{name}: no section '{section}'")
        body += code_of(s)
    prologue = [f"let {n} := {e};" for n, e in IMPLICIT.items()
                if uses(body, n) and not binds(body, n)]
    params = ", ".join(f"{n} : {t}" for n, t in IFORM_PARAMS)
    head = f"function IForm::{name}?({params})"
    return "\n".join([head, "begin"] + indent(prologue + body) + ["end"])


DECODE_CHECK = re.compile(
    r"if not \((.*)\) then Report_Invalid_Opcode!\(\); endif;")


def decode_check_lines(element):
    """Returns the code of the decode checks of an iform, corrected when
    DECODE_CHECKS lists the iform."""
    added = DECODE_CHECKS.get(element.get("name"), [])
    return code_of(element.find("instr_code/decode_checks")) + [
        f"if not ({c}) then Report_Invalid_Opcode!(); endif;" for c in added]


def decode_checks(element):
    """Returns the conditions that the decode checks of an iform require."""
    conditions = []
    for line in decode_check_lines(element):
        m = DECODE_CHECK.fullmatch(line.strip())
        if not m:
            raise ExtractError(f"{element.get('name')}: unknown decode check "
                               f"'{line}'")
        conditions.append(m.group(1))
    return conditions


def rm_use(element):
    """Returns how the code of an iform uses the r/m field of the ModRM
    byte: to address memory, to name a register, or not at all."""
    text = "\n".join(line for s in element.find("instr_code")
                     for line in code_of(s))
    if re.search(r"\b(Effective_Address|Read_VSIB|Read_SIB)\?\(", text):
        return "memory"
    if re.search(r"(?<![.\w])rm\b", text):
        return "register"
    return "unused"


# The conditions of exception checks that test only the encoding, which the
# decoder can use to choose between iforms.
ENCODING_CONDITIONS = {"OSZ_Prefix", "REP_Not0", "VEX_W_0", "VEX_W_1",
                       "VEX_L_1"}


def digest(text):
    return hashlib.sha256(text.encode()).hexdigest()[:16]


def core(name, function):
    """Returns the function of an iform without its name, its decode checks,
    and its exception checks of ENCODING_CONDITIONS. Iforms with equal cores
    behave the same wherever both of their checks pass."""
    lines = function.replace("IForm::" + name + "?", "", 1).split("\n")
    drop = re.compile(r"\s*if (not \(|Exception_Condition::(" +
                      "|".join(ENCODING_CONDITIONS) + r")\(context\))")
    return "\n".join(l for l in lines if not drop.match(l))


def encoding(element, page):
    """Returns the encoding string of an iform, as ENCODINGS corrects it, and
    with the prefix NFx replaced by 66 on the pages of MANDATORY_66."""
    text = element.get("encoding")
    name = element.get("name")
    if name in ENCODINGS:
        published, corrected = ENCODINGS[name]
        if text != published:
            raise ExtractError(f"{name}: encoding '{text}' instead of "
                               f"'{published}'")
        return corrected
    if page in MANDATORY_66 and text.startswith("NFx "):
        return "66 " + text[len("NFx "):]
    return text


def operands(element):
    """Returns the operands of an iform as whether it reads them, their
    encodings, and their labels."""
    out = []
    for o in element.findall("operand"):
        label = o.find("label")
        out.append([o.get("is_read") == "True", o.findtext("encoding") or "",
                    "".join(label.itertext()) if label is not None else ""])
    return out


def operation_fields(function, operations):
    """Returns the fields of the context that the operations an iform calls
    read."""
    called = set(re.findall(r"\bInstr_(\w+)[?!]?\(", function))
    text = "\n".join("\n".join(code_of(operations[n][0]))
                     for n in called if n in operations)
    return sorted(set(re.findall(r"\bcontext\.(\w+)", text)))


def helpers(defs_text):
    """Returns the fields of the context that each shared function with a
    parameter of type Instruction_Context reads, directly or through the
    functions it passes its context to."""
    bodies = {}
    for chunk in re.split(r"(?m)^(?=function\s)", defs_text):
        head = re.match(r"function\s+([\w:]+)[?!]?\s*\(", chunk)
        if head and re.search(r"\bcontext\s*:\s*Instruction_Context",
                              chunk.split("begin", 1)[0]):
            bodies[head.group(1)] = chunk
    fields = {}

    def visit(name, seen):
        if name in fields:
            return fields[name]
        if name in seen:
            return set()
        body = bodies[name].split("begin", 1)[-1]
        out = set(re.findall(r"\bcontext\.(\w+)", body))
        for callee in called_with_context(body, bodies):
            out |= visit(callee, seen | {name})
        fields[name] = out
        return out

    for name in bodies:
        visit(name, frozenset())
    return fields


def called_with_context(text, bodies):
    """Returns the functions of bodies that text calls with an argument that
    names the context."""
    out = set()
    for m in re.finditer(r"\b([\w:]+)[?!]?\(", text):
        if m.group(1) not in bodies:
            continue
        depth, i = 1, m.end()
        while i < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[i], 0)
            i += 1
        if re.search(r"\bcontext\b", text[m.end():i]):
            out.add(m.group(1))
    return out


def helper_fields(function, operations, fields):
    """Returns the fields of the context that the shared functions read which
    an iform or the operations it calls pass the context to."""
    called = set(re.findall(r"\bInstr_(\w+)[?!]?\(", function))
    text = "\n".join([function] + ["\n".join(code_of(operations[n][0]))
                                   for n in called if n in operations])
    out = set()
    for name in called_with_context(text, fields):
        out |= fields[name]
    return sorted(out)


def variants(function, operations):
    """Returns the variant kinds of the operations that an iform calls."""
    called = set(re.findall(r"\bInstr_(\w+)[?!]?\(", function))
    return sorted({operations[n][0].get("variant_kind")
                   for n in called if n in operations})


def metadata(element, page, function, operations, fields):
    """Returns the description of an iform that iforms.json lists. The body
    is a digest of the function of the iform without its name, which is equal
    for iforms that behave the same, and the core a digest of core()."""
    syntax = element.find("assembly-syntax")
    if syntax is None:
        raise ExtractError(f"{element.get('name')}: no assembly-syntax")
    name = element.get("name")
    body = function.replace("IForm::" + name + "?", "", 1)
    checks = exception_checks(name, element.find("instr_code"))
    return {
        "name": element.get("name"),
        "function": "IForm::" + element.get("name"),
        "xed_iform": element.get("xed_iform"),
        "page": page,
        "mnemonic": syntax.get("mnemonic"),
        "encoding": encoding(element, page),
        "opcode": element.get("opcode"),
        "sizes": {s.get("name"): s.get("size")
                  for s in element.findall("encoding-size")},
        "cpuid": [[f.text for f in g.findall("cpuid-flag")]
                  for g in element.findall("cpuid-group")],
        "rm": rm_use(element),
        "decode_checks": decode_checks(element),
        "exception_checks": [list(c) for c in checks],
        "variants": variants(function, operations),
        "context_fields": sorted(set(re.findall(r"\bcontext\.(\w+)",
                                                function))),
        "operation_context_fields": operation_fields(function, operations),
        "helper_context_fields": helper_fields(function, operations, fields),
        "operands": operands(element),
        "vsib": any(o.findtext("encoding") == "vsib"
                    for o in element.findall("operand")),
        "body": digest(body),
        "core": digest(core(name, function)),
    }


def canonical(element, page):
    """Returns the parts of an iform that its function and its description
    depend on."""
    return (ET.tostring(element.find("instr_code")),
            json.dumps(dict(metadata(element, page, "", {}, {}), page=None)))


def signature(op):
    """Returns the parts of an operation that its function depends on."""
    return ([(i.get("name"), i.get("type")) for i in op.findall("input")],
            [(o.get("name"), o.get("type")) for o in op.findall("output")],
            code_of(op))


def header(version):
    return (f"// Generated by spec/x86_64/extract.py from the Intel SDM "
            f"({version}).\n\n")


def extract(sdm, output, select):
    data = os.path.join(sdm, "data")
    with open(os.path.join(data, "versions.json")) as f:
        version = "ia-spec " + json.load(f)["ia-spec"]
    with gzip.open(os.path.join(data, "definitions.xml.gz")) as f:
        defs_root = ET.parse(f).getroot()

    instruction_dir = os.path.join(data, "instruction")
    pages = sorted(p for p in os.listdir(instruction_dir) if p.endswith(".xml"))
    if not pages:
        raise ExtractError(f"no instruction files in {instruction_dir}")

    operations = {}
    iforms = {}
    for page in pages:
        root = ET.parse(os.path.join(instruction_dir, page)).getroot()
        stem = page[:-len(".xml")]
        for op in root.iter("operation"):
            name = op.get("name")
            prev = operations.get(name)
            if prev is not None and signature(prev[0]) != signature(op):
                raise ExtractError(f"operation {name} differs between "
                                   f"{prev[1]} and {stem}")
            operations.setdefault(name, (op, stem))
        if stem in INVALID_IN_64BIT:
            if not any(e.get("valid64") == "V" for e in root.iter("iform")):
                raise ExtractError(f"{stem}: no iform marked valid in 64-bit "
                                   f"mode to exclude")
            continue
        for element in root.iter("iform"):
            if element.get("valid64") != "V":
                continue
            name = element.get("name")
            if select and not select.fullmatch(name):
                continue
            prev = iforms.get(name)
            if prev is not None and canonical(*prev) != canonical(element, stem):
                raise ExtractError(f"iform {name} differs between "
                                   f"{prev[1]} and {stem}")
            iforms.setdefault(name, (element, stem))
    if select and not iforms:
        raise ExtractError("no iform matches the selection")

    defs_text, builtins = definitions(defs_root)
    corrected = set()
    ops_text = "\n\n".join(operation(op, corrected)
                           for op, _ in operations.values())
    for key in sorted(set(INPUT_TYPES) - corrected):
        raise ExtractError(f"Instr_{key[0]}: no input {key[1]} to correct")
    if not select:
        for page in sorted(MANDATORY_66):
            if not any(stem == page and e.get("encoding").startswith("NFx ")
                       for e, stem in iforms.values()):
                raise ExtractError(f"{page}: no NFx encoding to correct")
        for name in sorted((set(CHECKS) | set(DECODE_CHECKS) | set(ENCODINGS))
                           - set(iforms)):
            raise ExtractError(f"{name}: no iform to correct")
        for page in sorted(INVALID_IN_64BIT - set(p[:-4] for p in pages)):
            raise ExtractError(f"{page}: no such page")
    functions = [iform(e) for e, _ in iforms.values()]
    iforms_text = "\n\n".join(functions)
    fields = helpers(defs_text)
    meta = [metadata(e, page, f, operations, fields)
            for (e, page), f in zip(iforms.values(), functions)]

    os.makedirs(output, exist_ok=True)
    for name, text in [("definitions.isa", defs_text),
                       ("operations.isa", ops_text + "\n"),
                       ("iforms.isa", iforms_text + "\n")]:
        with open(os.path.join(output, name), "w") as f:
            f.write(header(version) + text)
    with open(os.path.join(output, "iforms.json"), "w") as f:
        json.dump({"version": version, "iforms": meta}, f, indent=1)
        f.write("\n")
    print(f"extract.py: {len(operations)} operations, {len(iforms)} iforms, "
          f"{builtins} functions without a body", file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("sdm", help="the root of the SDM repository")
    parser.add_argument("output", help="the directory to write")
    parser.add_argument("--iforms", metavar="REGEX",
                        help="extract only the iforms whose names REGEX "
                        "matches in full")
    args = parser.parse_args()
    try:
        select = re.compile(args.iforms) if args.iforms else None
        extract(args.sdm, args.output, select)
    except (ExtractError, OSError, ET.ParseError, KeyError, re.error,
            json.JSONDecodeError) as error:
        print(f"extract.py: error: {error}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
