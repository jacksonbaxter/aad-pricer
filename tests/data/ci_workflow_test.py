#!/usr/bin/env python3
"""Every ctest run that writes a junit file for run_tests.py keeps a passing test's whole output.

    python3 -I tests/data/ci_workflow_test.py

run_tests.py counts a passing test as skipped when its output has a "SKIP " line, and reads that
output from the junit file. ctest keeps only the first 1024 bytes of a passing test's output
there unless --test-output-size-passed says more, so a late "SKIP " line would be cut off and
the test counted as passed. This reads the shell commands of the CI workflow and of the commit
verifier, joins continued lines, and checks that each ctest command with --output-junit also
gives --test-output-size-passed of at least run_tests.py's own figure. Exit 0 if all do.
Standard library only.
"""
import importlib.util
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent
FILES = (".github/workflows/ci.yml", "scripts/verify_commits.sh")
SIZE = re.compile(r"--test-output-size-passed[ =](\d+)")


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


def main():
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


if __name__ == "__main__":
    sys.exit(main())
