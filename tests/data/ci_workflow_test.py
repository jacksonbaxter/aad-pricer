#!/usr/bin/env python3
"""Static checks of the CI workflow: junit output kept whole, and every simd test runnable.

    python3 -I tests/data/ci_workflow_test.py
    python3 -I tests/data/ci_workflow_test.py simd <ctest> <build dir>

The rule of the second form: the lane jobs run every test that `ctest -L simd` lists in a
configured build. The native jobs build only the targets in the workflow's list (the `for target
in ...` of simd-lanes' Build step), so a listed test's command must be a program the build makes,
under the build directory, whose name, its target's, is on that list. The emulated job builds
everything but runs each test through the test launcher, which wraps a test only when its
command is a target, so there too the command must be a program the build makes, not a script
run by another program. A test that breaks the rule is named with the half it breaks. Made-up
cases run first, so that a check that passes everything fails here. Run it on a built tree:
until its target is built, a gtest target's tests are not listed, and so not checked.

The first form: run_tests.py counts a passing test as skipped when its output has a "SKIP "
line, and reads that output from the junit file. ctest keeps only the first 1024 bytes of a
passing test's output there unless --test-output-size-passed says more, so a late "SKIP " line
would be cut off and the test counted as passed. This reads the shell commands of the CI
workflow and of the commit verifier, joins continued lines, and checks that each ctest command
with --output-junit also gives --test-output-size-passed of at least run_tests.py's own figure.

Exit 0 if all pass. Standard library only.
"""
import importlib.util
import json
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent
FILES = (".github/workflows/ci.yml", "scripts/verify_commits.sh")
SIZE = re.compile(r"--test-output-size-passed[ =](\d+)")
WORKFLOW = ".github/workflows/ci.yml"
LANE_JOB = re.compile(r"^  simd-lanes:\n(.*?)(?=^  [A-Za-z0-9_-]+:\n|\Z)", re.MULTILINE | re.DOTALL)
TARGET_LIST = re.compile(r"for target in ([A-Za-z0-9_ ]+); do\b")


def runner_bytes():
    sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
    spec = importlib.util.spec_from_file_location("run_tests", REPO / "scripts" / "run_tests.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.PASSED_OUTPUT_BYTES


def commands(text):
    """(first line number, command) for each logical line, continued lines joined."""
    out = []
    start, parts = None, []
    for number, line in enumerate(text.splitlines(), start=1):
        if start is None:
            start = number
        stripped = line.rstrip()
        parts.append(stripped[:-1] if stripped.endswith("\\") else stripped)
        if not stripped.endswith("\\"):
            out.append((start, " ".join(part.strip() for part in parts)))
            start, parts = None, []
    return out


def junit_check():
    wanted = runner_bytes()
    failures = 0
    for name in FILES:
        found = 0
        for number, command in commands((REPO / name).read_text(encoding="utf-8")):
            if not re.search(r"(^|[\s(])ctest\s", command) or "--output-junit" not in command:
                continue
            found += 1
            size = SIZE.search(command)
            if size is None or int(size.group(1)) < wanted:
                failures += 1
                kept = f"{size.group(1)} bytes" if size else "1024 bytes (ctest's default)"
                print(f"FAILED {name}:{number}: a ctest run with --output-junit keeps {kept} "
                      f"of a passing test's output, not {wanted}")  # fmt: skip
            else:
                print(f"ok     {name}:{number}: keeps {size.group(1)} bytes")
        if found == 0:
            failures += 1
            print(f"FAILED {name}: no ctest run with --output-junit found; the check read nothing")
    print(f"ci_workflow_test: {'FAILED' if failures else 'passed'}, {failures} failures")
    return 1 if failures else 0


def lane_targets(workflow):
    """The targets the native lane jobs build, or None unless exactly one list is found."""
    job = LANE_JOB.search(workflow)
    if job is None:
        return None
    lists = [m for _, c in commands(job.group(1)) if (m := TARGET_LIST.search(c.strip()))]
    return set(lists[0].group(1).split()) if len(lists) == 1 else None


def simd_problems(tests, targets, build):
    """(test, problem) for each listed test that a lane job could not run."""
    problems = []
    for test in tests:
        command = test.get("command") or []
        program = Path(command[0]).resolve() if command else None
        if program is None or build not in program.parents:
            made = Path(command[0]).name if command else "nothing"
            problems.append((test["name"], f"its command runs {made}, not a program the build "
                             "makes, so the emulated job's launcher does not wrap it"))  # fmt: skip
        elif program.name not in targets:
            problems.append((test["name"], f"its target {program.name} is not on the lane "
                             "jobs' list, so the native jobs do not build it"))  # fmt: skip
    return problems


def self_cases():
    build = Path("/made-up/build")
    workflow = (
        "jobs:\n  simd-lanes:\n    steps:\n      - run: |\n"
        "          for target in aadp_a aadp_b \\\n            aadp_c; do\n"
        "            targets+=(--target \"$target\")\n          done\n"
        "  other:\n    steps:\n      - run: for target in aadp_z; do echo; done\n"
    )  # fmt: skip
    targets = lane_targets(workflow) or set()

    def count(*commands_):
        tests = [{"name": f"t{i}", "command": c} for i, c in enumerate(commands_)]
        return len(simd_problems(tests, targets, build))

    on_list = [str(build / "bin" / "aadp_c"), "--flag"]
    yield "the list is read across continued lines", sorted(targets), ["aadp_a", "aadp_b", "aadp_c"]
    yield "a test of a listed target passes", count(on_list), 0
    yield "a target off the list is refused", count(on_list, [str(build / "bin" / "aadp_d")]), 1
    yield "a script run by python is refused", count(["/usr/bin/python3", "-I", "x.py"]), 1
    yield "a listed name outside the build is refused", count(["/usr/bin/aadp_a"]), 1
    yield "a test with no command is refused", count([]), 1
    yield "a workflow with no lane job has no list", lane_targets("jobs:\n  other:\n"), None
    two = workflow.replace("  other:\n", "      - run: for target in aadp_y; do echo; done\n")
    yield "a lane job with two lists has no list", lane_targets(two), None


def simd_check(ctest, build_dir):
    failures = 0
    for name, got, expected in self_cases():
        ok = got == expected
        failures += not ok
        print(f"{'ok    ' if ok else 'FAILED'} {name}: {got}, expected {expected}")
    targets = lane_targets((REPO / WORKFLOW).read_text(encoding="utf-8"))
    if targets is None:
        failures += 1
        print(f"FAILED {WORKFLOW}: not exactly one target list in simd-lanes")
        targets = set()
    build = Path(build_dir).resolve()
    listed = subprocess.run(
        [ctest, "--test-dir", str(build), "-L", "simd", "--show-only=json-v1"],
        capture_output=True, text=True,
    )  # fmt: skip
    if listed.returncode != 0:
        print(f"ci_workflow_test: could not list the simd tests: {listed.stderr.strip()}")
        return 2
    tests = json.loads(listed.stdout).get("tests", [])
    if not tests:
        failures += 1
        print(f"FAILED {build}: ctest lists no simd test; the check read nothing")
    problems = dict(simd_problems(tests, targets, build))
    for test in tests:
        if test["name"] in problems:
            failures += 1
            print(f"FAILED {test['name']}: {problems[test['name']]}")
        else:
            print(f"ok     {test['name']}: {Path(test['command'][0]).name} is on the list")
    print(f"ci_workflow_test: simd {'FAILED' if failures else 'passed'}, {len(tests)} tests, "
          f"{failures} failures")  # fmt: skip
    return 1 if failures else 0


def main():
    if len(sys.argv) == 1:
        return junit_check()
    if len(sys.argv) == 4 and sys.argv[1] == "simd":
        return simd_check(sys.argv[2], sys.argv[3])
    print(__doc__.split("\n\n")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
