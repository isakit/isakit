"""Specializes every root of a configuration on its own with checks, emits
and elaborates the Lean model of each root that specializes, and writes a
table of the results.

    python3 sweep.py MODULE.mlir CONFIG.yaml ENCODINGS.json OUTPUT_DIR [options]

MODULE.mlir is the output of isakit-import for the Arm specification,
CONFIG.yaml a configuration such as userspace.yaml, and ENCODINGS.json the
encoding tree of the specification. The roots are those that isakit --list
prints, and each is specialized with isakit-spec --only, so that it keeps the
features and the other settings of the configuration. OUTPUT_DIR receives
the static IR, the Lean model, and the log of each root, and results.tsv with one line per root: the name, the result of
isakit-spec, its seconds, the lines of static IR, the result of Lean, its
seconds, and the first error.
"""

import argparse
import concurrent.futures
import os
import re
import signal
import subprocess
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def run(command, gigabytes, timeout, cwd=None):
    """Runs a command with a limit on its memory and returns its status and
    output, or the status "timeout". The command runs in a process group of
    its own, which a timeout kills whole, since lake starts lean as a child.
    """
    process = subprocess.Popen(
        ["prlimit", f"--as={gigabytes << 30}", "--"] + command, cwd=cwd,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        start_new_session=True)
    try:
        output, _ = process.communicate(timeout=timeout)
        return process.returncode, output
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.communicate()
        return "timeout", ""


def first_error(log):
    for line in log.splitlines():
        match = re.search(r"(specialization error|internal error|lean error|"
                          r"check: \d+ differences|error).*", line)
        if match:
            return match.group(0)[:160]
    return ""


def sweep_one(name, args):
    static = os.path.join(args.output_dir, name + ".mlir")
    model = os.path.join(args.output_dir, name + ".lean")
    start = time.time()
    spec_status, log = run(
        [os.path.join(args.bin, "isakit-spec"), args.module, "--config",
         args.config, "--encodings", args.encodings, "--only", name, "--check",
         str(args.checks), "-o", static],
        args.memory, args.timeout)
    spec_seconds = time.time() - start
    lines = 0
    if spec_status == 0:
        with open(static) as f:
            lines = sum(1 for _ in f)
    lean_status, lean_seconds = "-", 0.0
    if spec_status == 0 and args.lean_tests >= 0:
        start = time.time()
        lean_status, log = run(
            [os.path.join(args.bin, "isakit-lean"), static, "--namespace",
             "M_" + name, "--tests", str(args.lean_tests), "-o", model],
            args.memory, args.timeout)
        if lean_status == 0:
            lean_status, log = run(["lake", "env", "lean", model], args.memory,
                                   args.timeout, cwd=args.lean_dir)
        lean_seconds = time.time() - start
    with open(os.path.join(args.output_dir, name + ".log"), "w") as f:
        f.write(log)
    error = first_error(log) if spec_status != 0 or lean_status not in (0, "-") else ""
    return [name, spec_status, f"{spec_seconds:.1f}", lines, lean_status,
            f"{lean_seconds:.1f}", error]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("module")
    parser.add_argument("config")
    parser.add_argument("encodings")
    parser.add_argument("output_dir")
    parser.add_argument("--bin", default=os.path.join(ROOT, "build", "isakit", "bin"))
    parser.add_argument("--lean-dir", default=os.path.join(ROOT, "lean"))
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--checks", type=int, default=50)
    parser.add_argument("--lean-tests", type=int, default=10,
                        help="checks in each Lean model, or -1 to skip Lean")
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--memory", type=int, default=6,
                        help="the memory limit of each process in gigabytes")
    args = parser.parse_args()

    os.makedirs(args.output_dir, exist_ok=True)
    listing = subprocess.run(
        [os.path.join(args.bin, "isakit"), "--config", args.config,
         "--encodings", args.encodings, "--list"],
        check=True, stdout=subprocess.PIPE, text=True).stdout
    names = sorted(line.split()[0] for line in listing.splitlines()
                   if line and not line.startswith(" "))
    # Each result is appended when it is done, so that an interrupted sweep
    # keeps the results so far, and the table is sorted at the end.
    table = os.path.join(args.output_dir, "results.tsv")
    lock = threading.Lock()
    open(table, "w").close()

    def sweep_and_record(name):
        row = sweep_one(name, args)
        with lock, open(table, "a") as f:
            f.write("\t".join(str(x) for x in row) + "\n")
        return row

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        rows = sorted(pool.map(sweep_and_record, names))
    with open(table, "w") as f:
        for row in rows:
            f.write("\t".join(str(x) for x in row) + "\n")
    spec_ok = sum(1 for r in rows if r[1] == 0)
    lean_ok = sum(1 for r in rows if r[4] == 0)
    print(f"{len(rows)} roots, {spec_ok} specialize and check, {lean_ok} in Lean")


if __name__ == "__main__":
    main()
