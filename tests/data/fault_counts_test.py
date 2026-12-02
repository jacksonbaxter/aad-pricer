#!/usr/bin/env python3
"""scripts/check_fault_counts.py on made-up READMEs and manifests in a scratch directory.

    python3 -I tests/data/fault_counts_test.py <scratch-dir>

The scratch directory is emptied. Exit 0 when every case gives its expected exit code and line.
Standard library only.
"""
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, "..", "..", "scripts", "check_fault_counts.py")


def manifest(oracle, check, fuzz):
    kinds = ["oracle"] * oracle + ["check"] * check + ["fuzz"] * fuzz
    faults = [{"id": f"made-up-{number}", "kind": kind} for number, kind in enumerate(kinds)]
    return json.dumps({"schema": 1, "faults": faults}, indent=2) + "\n"


def readme(total, oracle, check, fuzz, times=1):
    sentence = (
        f"There are {total} faults: {oracle} against the oracles, {check} against the checks and"
        f" {fuzz} against the fuzz targets."
    )
    return "# A made-up project\n\n" + "\n\n".join([sentence] * times) + "\n"


def run(scratch, readme_text, manifest_text):
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(os.path.join(scratch, "faults"))
    with open(os.path.join(scratch, "README.md"), "w", encoding="utf-8") as file:
        file.write(readme_text)
    with open(os.path.join(scratch, "faults", "manifest.json"), "w", encoding="utf-8") as file:
        file.write(manifest_text)
    done = subprocess.run(
        [sys.executable, "-I", CHECK, "--root", scratch], capture_output=True, text=True,
        check=False,
    )  # fmt: skip
    return done.returncode, done.stdout + done.stderr


AGREE = "check_fault_counts: the counts agree"
DIFFER = "check_fault_counts: FAILED, README.md:3 does not state the manifest's counts"

CASES = [
    ("counts that agree pass", readme(6, 2, 3, 1), manifest(2, 3, 1), 0, AGREE),
    ("a total off by one fails", readme(7, 2, 3, 1), manifest(2, 3, 1), 1, DIFFER),
    ("a kind's count off by one fails", readme(6, 3, 2, 1), manifest(2, 3, 1), 1, DIFFER),
    ("a fault added to the manifest alone fails", readme(6, 2, 3, 1), manifest(2, 4, 1), 1, DIFFER),
    (
        "a README without the sentence fails",
        "# A made-up project\n\nSix faults.\n",
        manifest(2, 3, 1),
        1,
        "check_fault_counts: FAILED, README.md states the fault counts 0 times, not once",
    ),
    (
        "a README with the sentence twice fails",
        readme(6, 2, 3, 1, times=2),
        manifest(2, 3, 1),
        1,
        "check_fault_counts: FAILED, README.md states the fault counts 2 times, not once",
    ),
]


def main():
    if len(sys.argv) != 2:
        print("usage: fault_counts_test.py <scratch-dir>", file=sys.stderr)
        return 2
    scratch = os.path.abspath(sys.argv[1])
    failures = 0
    for name, readme_text, manifest_text, code, line in CASES:
        got, output = run(scratch, readme_text, manifest_text)
        ok = got == code and line in output.splitlines()
        print(f"{'ok' if ok else 'FAILED':6} {name}: exit {got}, expected {code}")
        if not ok:
            failures += 1
            for text in output.splitlines():
                print("       " + text)
    print(f"fault_counts_test: {len(CASES) - failures} of {len(CASES)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
