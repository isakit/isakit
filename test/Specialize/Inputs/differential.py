# Runs every herdtools7 test file that aslref type-checks through aslref and
# through isakit-run, on the imported module and again after simplification,
# in the default revision and under EAC1 and EAC2. The runs agree when their
# standard output, exit status, and dynamic error code are equal. A file
# listed in the expected differences must disagree, so the list cannot go
# stale. A file on which aslref times out is reported and does not fail.
#
# Usage: differential.py aslref isakit-import isakit-opt isakit-run tests work
#        differences

import concurrent.futures
import os
import re
import subprocess
import sys

REVISIONS = {
    "dev": [],
    "eac1": ["--version-eac1"],
    "eac2": ["--version-eac2"],
}
PIPELINE = [
    "--inline",
    "--mem2reg",
    "--canonicalize",
    "--cse",
    "--sccp",
    "--canonicalize",
    "--cse",
]
CODE = re.compile(rb"ASL [A-Za-z ]*error \((\w+)\)")
# Diagnostics of isakit-run that never agree with aslref, whose exit status
# could otherwise match a status returned by main.
FAILURE = re.compile(rb"internal error:|resource limit:")


def outcome(result):
    match = CODE.search(result.stderr)
    code = match.group(1).decode() if match else None
    return result.stdout, result.returncode, code


def run(command, timeout):
    try:
        return subprocess.run(command, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return None


def describe(expected, actual):
    lines = []
    if expected[1] != actual[1] or expected[2] != actual[2]:
        lines.append(
            "status %s %s, expected %s %s"
            % (actual[1], actual[2], expected[1], expected[2])
        )
    if expected[0] != actual[0]:
        lines.append("output differs")
    return ", ".join(lines)


def check(tools, path, revision, work):
    aslref, importer, opt, runner = tools
    flags = REVISIONS[revision]
    name = os.path.relpath(path).replace(os.sep, "_") + "." + revision
    serialized = os.path.join(work, name + ".msgpack")
    imported = os.path.join(work, name + ".mlir")
    simplified = os.path.join(work, name + ".opt.mlir")
    serialize = [aslref, *flags, "--no-exec", "--serialize-bin", serialized]
    typed = run([*serialize, path], 60)
    if typed is None or typed.returncode != 0:
        return "skipped", ""
    reference = run([aslref, *flags, path], 60)
    if reference is None:
        return "timeout", "aslref timed out"
    expected = outcome(reference)
    if run([importer, serialized, "-o", imported], 60).returncode != 0:
        return "failed", "import failed"
    if run([opt, imported, *PIPELINE, "-o", simplified], 120).returncode != 0:
        return "failed", "simplification failed"
    for module, label in [(imported, "imported"), (simplified, "simplified")]:
        result = run([runner, module], 120)
        if result is None:
            return "failed", label + ": timeout"
        actual = outcome(result)
        if actual != expected or FAILURE.search(result.stderr):
            detail = result.stderr.decode(errors="replace").strip()[:300]
            difference = describe(expected, actual)
            return "failed", "%s: %s %s" % (label, difference, detail)
    return "passed", ""


def main():
    aslref, importer, opt, runner, tests, work, differences = sys.argv[1:8]
    tools = (aslref, importer, opt, runner)
    expected_failures = {}
    with open(differences) as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                path, revision, reason = line.split(None, 2)
                expected_failures[(path, revision)] = reason
    paths = sorted(
        os.path.join(root, f)
        for root, _, files in os.walk(tests)
        for f in files
        if f.endswith(".asl")
    )
    counts = {"passed": 0, "failed": 0, "expected": 0, "skipped": 0}
    counts["timeout"] = 0
    unexpected = 0
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = {
            (os.path.relpath(p, tests), r): pool.submit(
                check, tools, p, r, work
            )
            for p in paths
            for r in REVISIONS
        }
        for key, job in sorted(jobs.items()):
            status, detail = job.result()
            listed = key in expected_failures
            if status == "failed" and listed:
                counts["expected"] += 1
                continue
            counts[status] += 1
            if status == "failed":
                unexpected += 1
                print("FAIL %s %s: %s" % (key[0], key[1], detail))
            elif status == "timeout":
                print("TIMEOUT %s %s: %s" % (key[0], key[1], detail))
            elif listed:
                unexpected += 1
                print("STALE %s %s: listed as a difference but agrees" % key)
    print(counts)
    if unexpected or not counts["passed"]:
        sys.exit(1)


main()
