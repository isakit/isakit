"""Extracts the accesses to the A64 System registers and the System
instructions from the Arm System register XML as ASL.

The Arm pseudocode leaves the functions that execute MRS, MSR, SYS, and their
relatives unimplemented, and the XML gives the pseudocode of each access with
its encoding. The output has one function for each access and implements the
functions that the instructions call by selecting on the encoding. An encoding
that no access has is UNDEFINED, unless it is reserved for an identification
register.

    python3 sysregs.py SYSREG_XML_DIR OUTPUT.asl

The extraction fails on any construct it does not understand, and on accesses
that share an encoding and differ.
"""

import argparse
import glob
import itertools
import os
import re
import sys
import xml.etree.ElementTree as ET

FIELDS = [("op0", 2), ("op1", 3), ("CRn", 4), ("CRm", 4), ("op2", 3)]

# The implemented functions, with whether each takes a second register.
FUNCTIONS = {
    "AArch64_SysRegRead": False,
    "AArch64_SysRegWrite": False,
    "AArch64_SysRegRead128": True,
    "AArch64_SysRegWrite128": True,
    "AArch64_SysInstr": False,
    "AArch64_SysInstrWithResult": False,
    "AArch64_SysInstr128": True,
}

# The elements of an access.
TAGS = {
    "access_mechanism", "encoding", "access_instruction", "enc", "acc_array",
    "acc_array_range", "access_condition", "access_permission", "ps", "pstext",
}

REGISTER_ACCESSES = {
    "MRS": "AArch64_SysRegRead",
    "MSRregister": "AArch64_SysRegWrite",
    "MRRS": "AArch64_SysRegRead128",
    "MSRRregister": "AArch64_SysRegWrite128",
}

# The bits of the fields that CNTHCTL_EL2 has in only one of its layouts. The
# type of the register has the fields that both layouts share.
CNTHCTL_EL2_BITS = {
    "EL0PCTEN": "[0]",
    "EL0VCTEN": "[1]",
    "EL0VTEN": "[8]",
    "EL0PTEN": "[9]",
    "EL1PCTEN": "[if EffectiveHCR_EL2_E2H() == '1' then 10 else 0]",
    "EL1PCEN": "[1]",
    "EL1PTEN": "[11]",
}

# The features that the list of features leaves out, because they belong to the
# GIC architecture. They are IMPLEMENTATION DEFINED choices.
GIC_FEATURES = ["FEAT_GICv3", "FEAT_GICv3_NMI"]

# The encodings that are reserved for identification registers, those with op0
# 3, op1 0, CRn 0, and CRm from 1 to 7, which read as zero when they have none.
RESERVED_IDS = ["1100000000001xxx", "110000000001xxxx", "11000000001xxxxx"]

# The statements that use operations and registers that the ASL specification
# does not define: those of FEAT_S1POE2, the registers of the System PMUs, and
# a memory-mapped register. They are unimplemented.
UNIMPLEMENTED = re.compile(
    r"^( *)(?=.*\b(?:AArch64_PLBI_\w+|AArch64_FGDTSystemAccessTrap"
    r"|AArch64_nLSTGTrap|A?FGDT[PU]_EL\d|ERRGSR"
    r"|SPM\w+(?=\(UInt\(SPMSELR_EL0\(\)\.SYSPMUSEL\)))\()"
    r"(?!.*\bthen$).*;$", re.M)

# The statements whose effects the XML describes only in text: the flags that a
# random number sets, the RES0 bits of FPCR and ICC_PMR_EL1, the read-only
# fields of ICC_CTLR_EL1, the view that the Non-secure state has of ICC_PMR_EL1,
# the minimum and the sharing of the binary points, and the fields of registers
# of EL3 that are those of registers of EL1.
STATED_EFFECTS = {
    re.compile(r"\bX\{64\}\(t\) = RNDR\(\);"): "isakit_read_random(t, FALSE);",
    re.compile(r"\bX\{64\}\(t\) = RNDRRS\(\);"): "isakit_read_random(t, TRUE);",
    re.compile(r"\bFPCR\(\) = X\{64\}\(t\);"): "isakit_write_fpcr(X{64}(t));",
    re.compile(r"\bICC_PMR_EL1\(\) = X\{64\}\(t\);"):
        "isakit_write_priority_mask(X{64}(t));",
    re.compile(r"\bX\{64\}\(t\) = ICC_PMR_EL1\(\);"):
        "X{64}(t) = isakit_read_priority_mask();",
    re.compile(r"\bX\{64\}\(t\) = (ICC_(?:CTLR|IGRPEN1)_EL3)\(\);"):
        r"X{64}(t) = isakit_read_\1();",
    re.compile(r"\b(ICC_(?:CTLR|IGRPEN1)_EL3)\(\) = X\{64\}\(t\);"):
        r"isakit_write_\1(X{64}(t));",
    re.compile(r"\bICC_CTLR_EL1\(\) = X\{64\}\(t\);"):
        "ICC_CTLR_EL1().[PMHE, EOImode, CBPR] = X{64}(t)[6] :: X{64}(t)[1:0];",
    re.compile(r"\b(ICC_CTLR_EL1_N?S)\(\) = X\{64\}\(t\);"):
        r"\1().EOImode = X{64}(t)[1];",
    re.compile(r"\bX\{64\}\(t\) = (ICC_BPR1_EL1(?:_N?S)?)\(\);"):
        r"X{64}(t) = isakit_read_\1();",
    re.compile(r"\b(ICC_BPR(?:0_EL1|1_EL1(?:_N?S)?))\(\) = X\{64\}\(t\);"):
        r"isakit_write_\1(X{64}(t));",
}


class ExtractError(Exception):
    pass


def rewrite(text, unmatched):
    """Replaces the names of the pseudocode that the ASL specification does
    not define, and adds the stated effects, which it removes from the unmatched
    ones."""
    def field(match):
        if match[1] in CNTHCTL_EL2_BITS:
            return "CNTHCTL_EL2()" + CNTHCTL_EL2_BITS[match[1]]
        return match[0]

    for feature in GIC_FEATURES:
        text = text.replace(f"IsFeatureImplemented({feature})",
                            f'ImpDefBool("{feature}")')
    text = text.replace("CNTHCTL_EL2().[EL0PCTEN,EL0VCTEN]",
                        "(CNTHCTL_EL2().EL0PCTEN :: CNTHCTL_EL2().EL0VCTEN)")
    text = UNIMPLEMENTED.sub(r"\1Unimplemented();", text)
    # The registers of the AArch32 modes have the types of their AArch32 views.
    text = re.sub(r"\bX\{64\}\(t\) = (SPSR_(?:abt|fiq|irq|und)\(\));",
                  r"X{64}(t) = ZeroExtend{64}(\1[31:0]);", text)
    text = re.sub(r"\b(SPSR_(?:abt|fiq|irq|und)\(\)) = X\{64\}\(t\);",
                  r"\1[31:0] = X{32}(t);", text)
    for statement in STATED_EFFECTS:
        if statement.search(text):
            unmatched.discard(statement)
            text = statement.sub(STATED_EFFECTS[statement], text)
    return re.sub(r"\bCNTHCTL_EL2\(\)\.(\w+)", field, text)


def function_of(kind, op0, instruction, text):
    """Returns the function that executes an access."""
    if kind in REGISTER_ACCESSES:
        return REGISTER_ACCESSES[kind]
    if op0 != "0b01":
        raise ExtractError(f"instruction {instruction} has op0 {op0}")
    if "X{128}(t, t2)" in text or kind == "SYSP":
        return "AArch64_SysInstr128"
    if re.search(r"X\{64\}\(t\)\s*=[^=]", text) or kind == "SYSL":
        return "AArch64_SysInstrWithResult"
    return "AArch64_SysInstr"


def ranges(mechanism):
    """Returns the values of each index of an array of registers."""
    result = {}
    for array in mechanism.iter("acc_array"):
        values = []
        for r in array.iter("acc_array_range"):
            match = re.fullmatch(r"(\d+)(?:-(\d+))?", r.text.strip())
            if not match:
                raise ExtractError(f"unknown range {r.text}")
            low = int(match[1])
            values.extend(range(low, int(match[2] or low) + 1))
        result[array.get("var")] = values
    return result


def field_pattern(value, width, index):
    """Returns the pattern of a field at the given values of the indices."""
    part = r"(?:0b[01x]+|\w+\[\d+(?::\d+)?\])"
    if not re.fullmatch(f"{part}(?::{part})*", value):
        raise ExtractError(f"unknown value {value} of a field")
    pattern = ""
    for part in re.findall(part, value):
        if part.startswith("0b"):
            pattern += part[2:]
            continue
        name, high, low = re.fullmatch(r"(\w+)\[(\d+)(?::(\d+))?\]", part).groups()
        high, low = int(high), int(low or high)
        if name in index:
            pattern += format((index[name] >> low) & ((2 << (high - low)) - 1),
                              f"0{high - low + 1}b")
        else:
            pattern += "x" * (high - low + 1)
    if len(pattern) != width:
        raise ExtractError(f"unknown value {value} of a field of {width} bits")
    return pattern


def patterns(mechanism):
    """Returns the patterns of the encodings of an access."""
    fields = {e.get("n"): e.get("v") for e in mechanism.iter("enc")}
    if set(fields) != {name for name, _ in FIELDS}:
        raise ExtractError(f"unknown fields {sorted(fields)}")
    arrays = ranges(mechanism)
    result = []
    for values in itertools.product(*arrays.values()):
        index = dict(zip(arrays, values))
        pattern = "".join(field_pattern(fields[name], width, index)
                          for name, width in FIELDS)
        if pattern not in result:
            result.append(pattern)
    return result


def condition_of(mechanism):
    """Returns the condition under which an access exists, or None when it
    always does. The pseudocode of an access need not test it."""
    conditions = [" ".join("".join(c.itertext()).split())
                  for c in mechanism.iter("access_condition")]
    if not conditions:
        return None
    if len(conditions) != 1 or not conditions[0].startswith("When "):
        raise ExtractError(f"unknown conditions {conditions}")
    terms = []
    for term in re.split(r" and (?=FEAT_)", conditions[0][len("When "):]):
        feature = re.fullmatch(r"(FEAT_\w+) is implemented", term)
        if feature:
            terms.append(f"IsFeatureImplemented({feature[1]})")
        elif term == "an implementation implements ACTLR_ELx accessor behavior":
            terms.append('ImpDefBool("IMPLEMENTED_ACTLR_ELx accessor behavior")')
        else:
            raise ExtractError(f"unknown condition {term}")
    return " && ".join(terms)


def overlaps(a, b):
    return all(x == y or "x" in (x, y) for x, y in zip(a, b))


class Access:
    def __init__(self, mechanism, file, unmatched):
        unknown = {e.tag for e in mechanism.iter()} - TAGS
        if unknown:
            raise ExtractError(f"unknown elements {sorted(unknown)}")
        self.accessor = mechanism.get("accessor")
        self.file = file
        kind = self.accessor.split()[0]
        sections = list(mechanism.iter("pstext"))
        if len(sections) != 1:
            raise ExtractError("an access needs one section of pseudocode")
        self.text = rewrite("".join(sections[0].itertext()).strip(), unmatched)
        op0 = next(e.get("v") for e in mechanism.iter("enc") if e.get("n") == "op0")
        self.function = function_of(kind, op0, self.accessor, self.text)
        self.patterns = patterns(mechanism)
        self.condition = condition_of(mechanism)
        self.name = "_".join([self.function] + re.findall(
            r"\w+", self.accessor.replace("<", "").replace(">", ""))[
                1 if kind in REGISTER_ACCESSES else 0:])


def load(directory):
    """Returns the accesses of each function, by name."""
    accesses = {function: {} for function in FUNCTIONS}
    files = sorted(glob.glob(os.path.join(directory, "AArch64-*.xml")))
    if not files:
        raise ExtractError(f"no System registers in {directory}")
    unmatched = set(STATED_EFFECTS)
    for path in files:
        file = os.path.basename(path)
        for mechanism in ET.parse(path).getroot().iter("access_mechanism"):
            accessor = mechanism.get("accessor")
            # The decoder of MSR (immediate) selects the PSTATE field itself.
            if accessor.startswith("MSRimmediate "):
                continue
            try:
                access = Access(mechanism, file, unmatched)
            except ExtractError as e:
                raise ExtractError(f"{file}: {accessor}: {e}") from None
            # The page of each register an accessor name can reach repeats the
            # access.
            known = accesses[access.function].setdefault(access.name, access)
            if (known.text, known.patterns) != (access.text, access.patterns):
                raise ExtractError(
                    f"{accessor} differs between {known.file} and {file}")
            # A register that another one redirects to has a condition for
            # the redirection only on the page of the other.
            if None in (known.condition, access.condition):
                known.condition = None
            elif known.condition != access.condition:
                raise ExtractError(f"the conditions of {accessor} differ "
                                   f"between {known.file} and {file}")
    if unmatched:
        raise ExtractError("no access matches "
                           + ", ".join(sorted(s.pattern for s in unmatched)))
    return accesses


def check_overlaps(accesses):
    """Fails when two accesses share an encoding, unless one of them has the
    encodings left to the implementation, which are selected last."""
    owners = {}
    for access in accesses:
        for pattern in access.patterns:
            if "x" in pattern:
                continue
            if pattern in owners:
                raise ExtractError(f"{access.accessor} and "
                                   f"{owners[pattern].accessor} share {pattern}")
            owners[pattern] = access
    open_patterns = [(p, a) for a in accesses for p in a.patterns if "x" in p]
    for (p, a), (q, b) in itertools.combinations(open_patterns, 2):
        if overlaps(p, q):
            raise ExtractError(f"{a.accessor} and {b.accessor} overlap")


def emit(accesses, out):
    for function, two in FUNCTIONS.items():
        group = list(accesses[function].values())
        check_overlaps(group)
        group.sort(key=lambda a: (any("x" in p for p in a.patterns), a.patterns))
        parameters = ", ".join(f"{name} : bits({width})" for name, width in FIELDS)
        parameters += ", t : integer" + (", t2 : integer" if two else "")
        # An implementation takes the parameter names of the declaration.
        declared = parameters.replace("CRn", "crn").replace("CRm", "crm")
        arguments = "op0, op1, crn, crm, op2, t" + (", t2" if two else "")
        for access in group:
            out.append(f"// {access.accessor}")
            out.append(f"func {access.name}({parameters})")
            out.append("begin")
            if access.condition:
                out.append(f"    if !({access.condition}) then Undefined(); end;")
            out.append(re.sub(r"^(?=.)", "    ", access.text, flags=re.M))
            out.append("end;\n")
        out.append(f"implementation func {function}({declared})")
        out.append("begin")
        out.append("    case op0 :: op1 :: crn :: crm :: op2 of")
        for access in group:
            values = ", ".join(f"'{p}'" for p in access.patterns)
            out.append(f"        when {values} => {access.name}({arguments});")
        if function == "AArch64_SysRegRead":
            values = ", ".join(f"'{p}'" for p in RESERVED_IDS)
            out.append(f"        when {values} => isakit_read_reserved_id(t);")
        out.append("        otherwise => Undefined();")
        out.append("    end;")
        out.append("end;\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("directory", help="the extracted System register XML")
    parser.add_argument("output", help="the ASL file to write")
    args = parser.parse_args()
    try:
        out = ["// Generated by spec/aarch64/sysregs.py from the Arm System "
               "register XML.\n"]
        emit(load(args.directory), out)
    except ExtractError as e:
        sys.exit(f"error: {e}")
    with open(args.output, "w") as f:
        f.write("\n".join(out))


if __name__ == "__main__":
    main()
