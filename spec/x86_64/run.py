"""Runs instructions in the x86-64 specification with the isa-tools
interpreter.

    python3 run.py EXTRACTED_DIR HEXBYTES [--set NAME=VALUE ...] [--steps N]
        [--print EXPR ...]

EXTRACTED_DIR holds the output of extract.py and decoder.py. The script
copies it to a temporary directory and replaces paging and physical memory
in the copy with the flat memory of harness.isa: the linear address is the
physical address, and physical memory is Test::Memory. It then sets up
64-bit mode with Test::Setup, places HEXBYTES at address 0, applies the
assignments of --set, executes Step N times, and prints each --print
expression. The interpreter is taken from $III and its standard library from
$ISA_PATH, as for check.sh.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))

# Functions of definitions.isa that the copy replaces, with their new
# bodies. A repeated string instruction performs one iteration per step.
REPLACEMENTS = {
    "Translate_Linear_To_Physical?": """\
function Translate_Linear_To_Physical?(linear : Address_Translation, access_type : Memory_Access_Type) -> Address_Translation
begin
    var physical := linear;
    physical.translation1.physical_address := linear.linear_address;
    physical.translation1.memory_type := Memory_Type_Write_Back;
    return physical;
end""",
    "Physical_Mem_Fetch": """\
function Physical_Mem_Fetch(physical : Address_Translation) -> Bits(8)
begin
    return Test::Read(physical.translation1.physical_address, 8);
end""",
    "Physical_Mem_Read": """\
function Physical_Mem_Read(physical : Address_Translation, size : Integer) -> Bits(size)
begin
    return Test::Read(physical.translation1.physical_address, size);
end""",
    "Get_Repeat_String_Stride": """\
function Get_Repeat_String_Stride(operand_size : Integer, count : Integer) -> Integer
begin
    return 1;
end""",
    "Physical_Mem_Write": """\
function Physical_Mem_Write(physical : Address_Translation, size : Integer, value : Bits(size))
begin
    Test::Write(physical.translation1.physical_address, size, value);
end""",
}


# Hooks of the simulator in the supplement that the copy turns into functions
# that do nothing.
HOOKS = ["__Trace_Physical_Mem", "__Trace_Next_Cycle", "__Trace_Error_Message",
         "__Fuzz_Next_Mem_Write"]


def disable_hooks(text):
    """Returns system.isa with the hooks of HOOKS defined as doing nothing."""
    for name in HOOKS:
        pattern = re.compile(r"^__builtin (function " + re.escape(name) +
                             r"\(.*?\));$", re.M | re.S)
        text, n = pattern.subn(r"\1\nbegin\nend", text)
        if n != 1:
            raise RuntimeError(f"{name}: expected one declaration")
    return text


def replace_functions(text, replacements):
    """Returns the text with the functions of the replacements replaced."""
    for name, body in replacements.items():
        pattern = re.compile(r"^(?:__builtin function " + re.escape(name) +
                             r"\([^;]*;$|function " + re.escape(name) +
                             r"\(.*?^end$)", re.M | re.S)
        matches = list(pattern.finditer(text))
        if len(matches) != 1:
            raise RuntimeError(f"{name}: expected one definition, found "
                               f"{len(matches)}")
        m = matches[0]
        text = text[:m.start()] + body + text[m.end():]
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("extracted")
    parser.add_argument("bytes", help="instruction bytes in hexadecimal")
    parser.add_argument("--set", action="append", default=[],
                        metavar="NAME=VALUE")
    parser.add_argument("--steps", type=int, default=1)
    parser.add_argument("--print", action="append", default=[],
                        dest="prints", metavar="EXPR")
    args = parser.parse_args()

    code = bytes.fromhex(args.bytes)
    supplement = os.path.join(HERE, "supplement")
    with tempfile.TemporaryDirectory() as work:
        for name in ("operations.isa", "iforms.isa", "decoder.isa"):
            shutil.copy(os.path.join(args.extracted, name), work)
        with open(os.path.join(args.extracted, "definitions.isa")) as f:
            text = replace_functions(f.read(), REPLACEMENTS)
        with open(os.path.join(work, "definitions.isa"), "w") as f:
            f.write(text)
        shutil.copy(os.path.join(HERE, "harness.isa"), work)
        supplement_copy = os.path.join(work, "supplement")
        shutil.copytree(supplement, supplement_copy)
        system = os.path.join(supplement_copy, "system.isa")
        with open(system) as f:
            text = disable_hooks(f.read())
        with open(system, "w") as f:
            f.write(text)
        supplement = supplement_copy

        commands = ["Test::Setup();"]
        commands += [f"Test::Memory[{i}] := 0x{b:02X};"
                     for i, b in enumerate(code)]
        commands += [f"{s.split('=', 1)[0]} := {s.split('=', 1)[1]};"
                     for s in args.set]
        commands += ["Step?();"] * args.steps
        commands += args.prints
        exec_args = []
        for c in commands + [":quit"]:
            exec_args += ["--exec", c]

        files = sorted(f for f in os.listdir(supplement) if f.endswith(".isa"))
        env = dict(os.environ)
        env["ISA_PATH"] = ":".join([supplement, work] +
                                   ([env["ISA_PATH"]] if env.get("ISA_PATH")
                                    else []))
        result = subprocess.run(
            [env.get("III", "iii"), "--nobanner", "--batchmode",
             "--lang-hex-is-bits", *files, "definitions.isa",
             "operations.isa", "iforms.isa", "decoder.isa", "harness.isa",
             *exec_args],
            env=env, capture_output=True, text=True)
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        sys.exit(result.returncode)


if __name__ == "__main__":
    main()
