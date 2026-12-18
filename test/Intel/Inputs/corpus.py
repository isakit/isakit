# Compares isakit-ast with iii-serialize on every test file of isa-tools that
# iii type-checks and on its demo, and fails if any dump differs.

import concurrent.futures
import os
import subprocess
import sys


def check(serialize, isakit_ast, isa_tools, path, work):
    name = os.path.relpath(path, isa_tools).replace(os.sep, "_")
    serialized = os.path.join(work, name + ".msgpack")
    dump = os.path.join(work, name + ".dump")
    env = dict(os.environ, ISA_PATH=os.path.dirname(path) + ":" + isa_tools)
    expected = subprocess.run(
        [serialize, "-o", serialized, "--dump", dump, os.path.basename(path)],
        cwd=os.path.dirname(path),
        env=env,
        capture_output=True,
    )
    if expected.returncode != 0:
        return "skipped", path
    actual = subprocess.run([isakit_ast, serialized], capture_output=True)
    with open(dump, "rb") as f:
        if actual.returncode != 0 or actual.stdout != f.read():
            return "failed", path
    return "passed", path


def main():
    serialize, isakit_ast, isa_tools, work = sys.argv[1:5]
    tests = os.path.join(isa_tools, "tests", "lit")
    paths = sorted(
        os.path.join(root, f)
        for root, _, files in os.walk(tests)
        for f in files
        if f.endswith(".isa")
    )
    paths.append(os.path.join(isa_tools, "demo", "demo.isa"))
    counts = {"passed": 0, "failed": 0, "skipped": 0}
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = [
            pool.submit(check, serialize, isakit_ast, isa_tools, p, work)
            for p in paths
        ]
        for job in jobs:
            status, path = job.result()
            counts[status] += 1
            if status == "failed":
                print("FAIL", path)
    print(counts)
    if counts["failed"] or not counts["passed"]:
        sys.exit(1)


main()
