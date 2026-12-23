import os
import platform
import shutil
import subprocess
import sys

import lit.formats
from lit.llvm import llvm_config

config.name = "isakit"
config.test_format = lit.formats.ShTest()
config.suffixes = [".mlir", ".asl", ".isa", ".sail", ".test"]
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
        "isakit-sail-ast",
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
# setup-aslref.sh has prepared them.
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

# Tests of the Intel ISA reader and importer against iii-serialize and iii run
# when isa-tools is in external/isa-tools and spec/x86_64/serialize/build.sh
# has built the serializer and the interpreter at its default location, as
# setup-intel.sh does. The tests of the x86-64 specification also need the
# Intel SDM in external/SDM, which setup-intel.sh checks out.
isa_tools = os.path.join(config.isakit_src_root, "external", "isa-tools")
iii_serialize = os.path.join(
    config.isakit_src_root,
    "build",
    "iii-serialize",
    "_build",
    "default",
    "serialize",
    "iii_serialize.exe",
)


# A serializer built before --decode existed cannot run the tests.
def supports_decode(serializer):
    if not os.path.exists(serializer):
        return False
    usage = subprocess.run([serializer, "--help"], capture_output=True)
    return b"--decode" in usage.stdout


if os.path.exists(os.path.join(isa_tools, "stdlib.isa")) and supports_decode(
    iii_serialize
):
    config.available_features.add("iii-serialize")
    config.substitutions.append(("%iii_serialize", iii_serialize))
    config.substitutions.append(("%isa_tools", isa_tools))
    iii = os.path.join(
        config.isakit_src_root,
        "build",
        "iii-serialize",
        "_build",
        "default",
        "isa-tools",
        "bin",
        "iii.exe",
    )
    if os.path.exists(iii):
        config.available_features.add("iii")
        config.substitutions.append(("%iii", iii))
intel_sdm = os.path.join(config.isakit_src_root, "external", "SDM")
if os.path.exists(os.path.join(intel_sdm, "data", "versions.json")):
    config.available_features.add("intel-sdm")
    config.substitutions.append(("%intel_sdm", intel_sdm))

# The tests of the x86-64 specification share the extraction, serialization,
# and encoding tree that the build generates for the default sysroot, and the
# tests of the RISC-V model one serialization of it that the build makes for
# them.
if config.x86_64_extracted:
    config.available_features.add("x86-spec")
    config.substitutions.append(("%x86_extracted", config.x86_64_extracted))
    config.substitutions.append(("%x86_ast", config.x86_64_ast))
    config.substitutions.append(("%x86_encodings", config.x86_64_encodings))
if config.riscv64_ast:
    config.available_features.add("riscv-spec")
    config.substitutions.append(("%riscv_ast", config.riscv64_ast))
    config.substitutions.append(("%riscv_encodings", config.riscv64_encodings))
    config.substitutions.append(("%riscv32_encodings", config.riscv32_encodings))

# Generated C models compile with a compiler that supports C23 bit-precise
# integers. Clang limits them to 128 bits on AArch64 without the flag.
cc = shutil.which("clang")
cc_flags = ["-std=c23"]
if platform.machine() in ("aarch64", "arm64"):
    cc_flags += ["-Xclang", "-fexperimental-max-bitint-width=8388608"]
if cc:
    probe = subprocess.run(
        [cc, *cc_flags, "-fsyntax-only", "-x", "c", "-"],
        input=b"unsigned _BitInt(512) x;\n",
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if probe.returncode == 0:
        config.available_features.add("c-compiler")
        config.substitutions.append(("%cc", " ".join([cc, *cc_flags])))

# The x86-64 user-mode runtime runs programs that clang builds for x86-64
# Linux and lld links.
if cc and shutil.which("ld.lld"):
    probe = subprocess.run(
        [cc, "--target=x86_64-linux-gnu", "-c", "-x", "assembler", "-", "-o",
         os.devnull],
        input=b"nop\n",
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if probe.returncode == 0:
        config.available_features.add("x86_64-cc")
        config.substitutions.append(
            (
                "%x86_64_cc",
                cc + " --target=x86_64-linux-gnu -nostdlib -static"
                " -fuse-ld=lld",
            )
        )

# Tests that compare a model of x86-64 with the processor run on x86-64 Linux,
# and those of AVX-512 instructions on a processor with AVX-512F and
# AVX-512VL.
if platform.system() == "Linux" and platform.machine() == "x86_64":
    config.available_features.add("x86_64-linux")
    with open("/proc/cpuinfo") as f:
        flags = next((line.split(":", 1)[1].split() for line in f
                      if line.startswith("flags")), [])
    if "avx512f" in flags and "avx512vl" in flags:
        config.available_features.add("x86_64-avx512")

# The RISC-V user-mode runtime runs programs that clang builds for RV64 and
# RV32 and lld links.
if cc and shutil.which("ld.lld"):
    probe = subprocess.run(
        [cc, "--target=riscv64-linux-gnu", "-c", "-x", "assembler", "-", "-o",
         os.devnull],
        input=b"nop\n",
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if probe.returncode == 0:
        config.available_features.add("riscv-cc")
        for name, xlen, abi in (("%riscv_cc", 64, "lp64"), ("%riscv32_cc", 32, "ilp32")):
            config.substitutions.append(
                (
                    name,
                    cc + f" --target=riscv{xlen}-linux-gnu -mabi={abi} -mno-relax"
                    " -nostdlib -static -fuse-ld=lld",
                )
            )

# The programs of riscv-tests run on the system-mode runtime after
# setup-riscv-tests.sh has checked them out.
riscv_tests = os.path.join(config.isakit_src_root, "external", "riscv-tests")
if os.path.exists(os.path.join(riscv_tests, "env", "v", "vm.c")):
    config.available_features.add("riscv-tests")
    config.substitutions.append(("%riscv_tests", riscv_tests))

# The user-mode runtime runs programs built by an AArch64 Linux compiler.
aarch64_cc = shutil.which("aarch64-linux-gnu-gcc")
if aarch64_cc:
    config.available_features.add("aarch64-cc")
    config.substitutions.append(("%aarch64_cc", aarch64_cc))

# Tests that need Sail and the isakit Sail plugin run only after setup-sail.sh
# has built the plugin in its opam switch. The substitutions for sail-riscv
# come first because %sail is a prefix of their names.
sail_riscv = os.path.join(config.isakit_src_root, "external", "sail-riscv")
if os.path.exists(os.path.join(sail_riscv, "model", "riscv.sail_project")):
    config.available_features.add("sail-riscv")
    config.substitutions.append(
        (
            "%sail_riscv_z3",
            os.path.join(config.isakit_src_root, "external", "sail-riscv-z3-cache"),
        )
    )
    config.substitutions.append(("%sail_riscv", sail_riscv))
sail_plugin = os.path.join(
    config.isakit_src_root, "build", "sail-plugin", "default", "sail_plugin_isakit.cmxs"
)
opam = shutil.which("opam")
if opam and os.path.exists(sail_plugin):
    switches = subprocess.run(
        [opam, "switch", "list", "--short"], capture_output=True, text=True
    ).stdout.split()
    if "isakit-sail" in switches:
        config.available_features.add("sail")
        config.substitutions.append(
            ("%sail", "%s exec --switch=isakit-sail -- sail -plugin %s" % (opam, sail_plugin))
        )
