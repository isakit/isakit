"""Generates a configuration of A64 userspace instructions from the Arm ISA
XML: the instructions outside of floating point and SIMD, or with --set
fpsimd the floating-point and Advanced SIMD instructions.

The configuration has one root for every encoding class of the instruction
classes of its set, except the excluded ones, with the features any of them
needs, EL0 and EL1 implemented, and the processor pinned to EL0 in AArch64.
The floating-point set also pins FPCR to its default modes and CPACR_EL1 to
enable floating point at EL0. Fixed and should-be bits of an encoding are
fixed in its pattern, and every other bit is free. Roots with more fixed bits
come first, so that step, which runs the first root whose pattern matches,
decodes an instruction to the most specific encoding. With --split, the same
configuration is also written as one file per root, for sweeps that
specialize roots in parallel.

    python3 generate.py ISA_XML_DIR OUTPUT.yaml [--set SET] [--split DIR]
"""

import argparse
import os
import re
import sys
import textwrap
import xml.etree.ElementTree as ET

# Encodings left out, by the feature that introduces them.
EXCLUDED = {
    "FEAT_MOPS": "the copy and set stage sizes are ARBITRARY and loop over "
    "memory with dynamic counts",
}

# Encodings left out, by their function.
EXCLUDED_FUNCTIONS = {
    "instr_msr_imm": "its residual function carries the 256 rows of the SME "
    "array ZA as separate values, which exhausts the Lean elaborator",
}

# Functions left abstract: memory, memory tags, the exclusive monitors, the
# generation of MPAM partition identifiers, and exception entry.
CUTS = [
    "Mem",
    "MemAtomic",
    "MemAtomicRCW",
    "MemLoad64B",
    "MemStore64B",
    "MemStore64BWithRet",
    "AArch64_MemTag",
    "AArch64_SetExclusiveMonitors",
    "AArch64_ExclusiveMonitorsPass",
    "GenPARTID",
    "AArch64_TakeException",
]


# The instruction classes of each set, its description in the header of the
# configuration, the features it implements besides those its roots need, and
# the values it pins besides the fields of PSTATE every set pins.
SETS = {
    "userspace": {
        "classes": ("general", "system"),
        "description": "A64 userspace instructions outside of floating point and SIMD",
        "features": (),
        "pinned": {},
    },
    "fpsimd": {
        "classes": ("float", "fpsimd", "advsimd"),
        "description": "A64 floating-point and Advanced SIMD instructions",
        "features": ("FEAT_FP", "FEAT_AdvSIMD"),
        "pinned": {
            # Round to nearest, no flushing, no default NaN, and no traps.
            "_FPCR": "0" * 64,
            # FPEN is 11, which enables floating point at EL0.
            "_CPACR_EL1": "0" * 42 + "11" + "0" * 20,
        },
    },
}


def encodings(xml_dir, classes):
    """Yields the encoding classes of the A64 ISA in some instruction
    classes."""
    for file in sorted(os.listdir(xml_dir)):
        if not file.endswith(".xml"):
            continue
        try:
            root = ET.parse(os.path.join(xml_dir, file)).getroot()
        except ET.ParseError as error:
            print(f"skipping {file}: {error}", file=sys.stderr)
            continue
        if root.tag != "instructionsection" or root.get("type") != "instruction":
            continue
        stem = file[: -len(".xml")]
        iclasses = root.findall("./classes/iclass")
        for iclass in iclasses:
            if iclass.get("isa") != "A64":
                continue
            docvars = {
                d.get("key"): d.get("value")
                for d in iclass.findall("./docvars/docvar")
            }
            if docvars.get("instr-class") not in classes:
                continue
            # The function names follow bundler.py of herdtools7.
            function = "instr_" + stem
            if len(iclasses) > 1:
                function += "_" + iclass.get("id")
            bits = ["x"] * 32
            for box in iclass.find("./regdiagram").findall("./box"):
                position = int(box.get("hibit"))
                for c in box.findall("./c"):
                    text = (c.text or "").strip()
                    if text in ("0", "1"):
                        bits[31 - position] = text
                    elif text in ("(0)", "(1)"):
                        bits[31 - position] = text[1]
                    position -= int(c.get("colspan", "1"))
            features = set()
            for variant in iclass.findall(".//arch_variant"):
                features |= set(re.findall(r"FEAT_\w+", variant.get("feature") or ""))
            yield {
                "name": re.sub(r"\W", "_", function[len("instr_") :]).lower(),
                "function": function,
                "encoding": "".join(bits),
                "features": features,
            }


def configuration(features, roots, pinned):
    lines = ["features:", "  default: false"]
    lines += [f"  {f}: true" for f in sorted(features)]
    lines += [
        "impdef:",
        '  "Maximum Physical Address Size": 48',
        "pinned:",
        "  PSTATE.nRW: '0'",
        "  PSTATE.EL: '00'",
        "  PSTATE.SP: '0'",
    ]
    lines += [f"  {path}: '{value}'" for path, value in pinned.items()]
    lines += [
        "cuts:",
    ]
    lines += [f"  - {cut}" for cut in CUTS]
    lines.append("roots:")
    for root in roots:
        lines += [
            f"  - name: {root['name']}",
            f"    function: {root['function']}",
            f"    encoding: '{root['encoding']}'",
        ]
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("xml_dir")
    parser.add_argument("output")
    parser.add_argument("--set", choices=sorted(SETS), default="userspace")
    parser.add_argument("--split", metavar="DIR")
    args = parser.parse_args()
    chosen = SETS[args.set]

    roots, excluded = [], []
    for root in encodings(args.xml_dir, chosen["classes"]):
        reasons = [EXCLUDED[f] for f in sorted(root["features"]) if f in EXCLUDED]
        if root["function"] in EXCLUDED_FUNCTIONS:
            reasons.append(EXCLUDED_FUNCTIONS[root["function"]])
        (excluded if reasons else roots).append(root)
    roots.sort(key=lambda r: -sum(c != "x" for c in r["encoding"]))
    features = {"FEAT_AA64EL0", "FEAT_AA64EL1"} | set(chosen["features"])
    for root in roots:
        features |= root["features"]

    command = "spec/aarch64/generate.py"
    if args.set != "userspace":
        command += f" --set {args.set}"
    summary = (
        f"{chosen['description']}, at EL0 in AArch64, generated by {command} "
        f"from the Arm ISA XML. {len(roots)} encodings, {len(excluded)} "
        f"excluded{':' if excluded else '.'}"
    )
    header = textwrap.indent(textwrap.fill(summary, width=68), "# ") + "\n"
    used = set()
    for root in excluded:
        used |= root["features"] | {root["function"]}
    for key, reason in list(EXCLUDED.items()) + list(EXCLUDED_FUNCTIONS.items()):
        if key in used:
            header += f"# {key}, since {reason}.\n"
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "w") as f:
        f.write(header + configuration(features, roots, chosen["pinned"]))
    if args.split:
        os.makedirs(args.split, exist_ok=True)
        for root in roots:
            with open(os.path.join(args.split, root["name"] + ".yaml"), "w") as f:
                f.write(configuration(features, [root], chosen["pinned"]))
    print(f"{len(roots)} roots, {len(excluded)} excluded, {len(features)} features")


if __name__ == "__main__":
    main()
