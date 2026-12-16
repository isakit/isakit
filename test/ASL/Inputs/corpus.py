# Compares isakit-ast with aslref on every herdtools7 test file that aslref
# type-checks, and fails if any output differs.

import concurrent.futures
import os
import subprocess
import sys


def check(aslref, isakit_ast, path, work):
    name = os.path.relpath(path).replace(os.sep, "_")
    serialized = os.path.join(work, name + ".msgpack")
    expected = subprocess.run(
        [aslref, "--no-exec", "--serialize-typed", "--serialize-bin", serialized, path],
        capture_output=True,
    )
    if expected.returncode != 0:
        return "skipped", path
    actual = subprocess.run([isakit_ast, serialized], capture_output=True)
    if actual.returncode != 0 or actual.stdout != expected.stdout:
        return "failed", path
    return "passed", path


def main():
    aslref, isakit_ast, tests, work = sys.argv[1:5]
    paths = sorted(
        os.path.join(root, f)
        for root, _, files in os.walk(tests)
        for f in files
        if f.endswith(".asl")
    )
    counts = {"passed": 0, "failed": 0, "skipped": 0}
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = [pool.submit(check, aslref, isakit_ast, p, work) for p in paths]
        for job in jobs:
            status, path = job.result()
            counts[status] += 1
            if status == "failed":
                print("FAIL", path)
    print(counts)
    if counts["failed"] or not counts["passed"]:
        sys.exit(1)


main()
