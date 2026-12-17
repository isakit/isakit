# Imports every herdtools7 test file that aslref type-checks, and simplifies
# the result with mem2reg, canonicalize, and cse. Fails if any step fails.

import concurrent.futures
import os
import subprocess
import sys


def check(aslref, importer, opt, path, work):
    name = os.path.relpath(path).replace(os.sep, "_")
    serialized = os.path.join(work, name + ".msgpack")
    imported = os.path.join(work, name + ".mlir")
    typed = subprocess.run(
        [aslref, "--no-exec", "--serialize-bin", serialized, path],
        capture_output=True,
    )
    if typed.returncode != 0:
        return "skipped", path, b""
    steps = [
        [importer, serialized, "-o", imported],
        [opt, imported, "--mem2reg", "--canonicalize", "--cse", "-o", os.devnull],
    ]
    for step in steps:
        result = subprocess.run(step, capture_output=True)
        if result.returncode != 0:
            return "failed", path, result.stderr[:500]
    return "passed", path, b""


def main():
    aslref, importer, opt, tests, work = sys.argv[1:6]
    paths = sorted(
        os.path.join(root, f)
        for root, _, files in os.walk(tests)
        for f in files
        if f.endswith(".asl")
    )
    counts = {"passed": 0, "failed": 0, "skipped": 0}
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = [pool.submit(check, aslref, importer, opt, p, work) for p in paths]
        for job in jobs:
            status, path, error = job.result()
            counts[status] += 1
            if status == "failed":
                print("FAIL", path, error.decode(errors="replace"))
    print(counts)
    if counts["failed"] or not counts["passed"]:
        sys.exit(1)


main()
