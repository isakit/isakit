import os
import sys

import lit.formats
from lit.llvm import llvm_config

config.name = "isakit"
config.test_format = lit.formats.ShTest()
config.suffixes = [".mlir", ".asl", ".test"]
config.excludes = ["Inputs"]

config.test_source_root = os.path.dirname(__file__)
config.test_exec_root = os.path.join(config.isakit_obj_root, "test")

llvm_config.with_system_environment(["HOME", "TMP", "TEMP"])
llvm_config.use_default_substitutions()
llvm_config.with_environment("PATH", config.llvm_tools_dir, append_path=True)

tool_dirs = [os.path.join(config.isakit_obj_root, "bin"), config.llvm_tools_dir]
llvm_config.add_tool_substitutions(
    [
        "isakit",
        "isakit-ast",
        "isakit-c",
        "isakit-import",
        "isakit-lean",
        "isakit-opt",
        "isakit-run",
        "isakit-smt",
        "isakit-spec",
    ],
    tool_dirs,
)
config.substitutions.append(("%python", sys.executable))
config.substitutions.append(("%isakit_src", config.isakit_src_root))

# Generated Lean models elaborate against the support library in lean/.
if config.lake and not config.lake.endswith("NOTFOUND"):
    config.available_features.add("lean")
    config.substitutions.append(
        ("%lean", "%s env lean" % config.lake)
    )
    config.substitutions.append(("%lake", config.lake))
    config.substitutions.append(
        ("%isakit_lean", os.path.join(config.isakit_src_root, "lean"))
    )

# Generated SMT-LIB relations are checked with Z3.
if config.z3 and not config.z3.endswith("NOTFOUND"):
    config.available_features.add("z3")
    config.substitutions.append(("%z3", config.z3))

# Tests that need aslref or the extracted Arm specification run only after
# setup.sh has prepared them.
herdtools7 = os.path.join(config.isakit_src_root, "external", "herdtools7")
aslref = os.path.join(herdtools7, "_build", "default", "asllib", "aslref.exe")
arm_asl = os.path.join(herdtools7, "herd", "libdir", "asl-pseudocode")
if os.path.exists(aslref):
    config.available_features.add("aslref")
    config.substitutions.append(("%aslref", aslref))
    config.substitutions.append(("%herdtools7", herdtools7))
arm_files = [
    "features.asl",
    "all_system_registers.asl",
    "all_instructions.asl",
    "shared_pseudocode.asl",
    "type-checking-implementations.asl",
    "pmu_event_types.asl",
    "trbmpam_el1.asl",
]
if os.path.exists(os.path.join(arm_asl, "all_instructions.asl")):
    config.available_features.add("arm-asl")
    config.substitutions.append(("%arm_asl", arm_asl))
    config.substitutions.append(("%arm_files", " ".join(arm_files)))

# Generated C models compile with a compiler that supports C23 bit-precise
# integers.
import shutil
import subprocess

cc = shutil.which("clang")
if cc:
    probe = subprocess.run(
        [cc, "-std=c23", "-fsyntax-only", "-x", "c", "-"],
        input=b"unsigned _BitInt(100) x;\n",
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if probe.returncode == 0:
        config.available_features.add("c-compiler")
        config.substitutions.append(("%cc", cc + " -std=c23"))

# The user-mode runtime runs programs built by an AArch64 Linux compiler.
aarch64_cc = shutil.which("aarch64-linux-gnu-gcc")
if aarch64_cc:
    config.available_features.add("aarch64-cc")
    config.substitutions.append(("%aarch64_cc", aarch64_cc))
