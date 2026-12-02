#!/usr/bin/env python3
"""Fails unless README.md states the fault manifest's own counts.

    python3 -I scripts/check_fault_counts.py [--root <dir>]

README.md says, in one sentence, "There are N faults: O against the oracles, C against the
checks and F against the fuzz targets." Each number must equal the count in
faults/manifest.json: all faults, and those of kind oracle, check and fuzz. The sentence must
appear exactly once. The docs tool writes the sentence from faults/manifest.json
(aadp_results_table --docs . --write), so a fault added to the manifest fails here until the
README is written again, and so does a count edited by hand. Other counts in the README, such as
how many faults an earlier run caught, are history and are not read. Standard library only.

Exit codes: 0 the counts agree, 1 they do not or the sentence is missing or repeated, 2 a file
could not be read.
"""
import argparse
import json
import os
import re
import sys

SENTENCE = re.compile(
    r"There are (\d+) faults: (\d+) against the oracles, (\d+) against the checks and (\d+)"
    r" against the fuzz targets\."
)
KINDS = ("oracle", "check", "fuzz")


def read(path):
    try:
        with open(path, encoding="utf-8") as file:
            return file.read()
    except OSError as error:
        print(f"check_fault_counts: could not run: cannot read {path}: {error}", file=sys.stderr)
        return None


def manifest_counts(text):
    faults = json.loads(text)["faults"]
    by_kind = [sum(1 for fault in faults if fault.get("kind") == kind) for kind in KINDS]
    return (len(faults), *by_kind)


def describe(counts):
    total, oracle, check, fuzz = counts
    return f"{total} faults ({oracle} oracle, {check} check, {fuzz} fuzz)"


def run(root):
    readme = read(os.path.join(root, "README.md"))
    manifest = read(os.path.join(root, "faults", "manifest.json"))
    if readme is None or manifest is None:
        return 2
    try:
        counted = manifest_counts(manifest)
    except (ValueError, KeyError, TypeError) as error:
        print(f"check_fault_counts: could not run: the manifest does not parse: {error}")
        return 2
    print(f"check_fault_counts: faults/manifest.json has {describe(counted)}")
    found = list(SENTENCE.finditer(readme))
    if len(found) != 1:
        print(f"check_fault_counts: FAILED, README.md states the fault counts {len(found)} times,"
              " not once")  # fmt: skip
        return 1
    match = found[0]
    line = readme.count("\n", 0, match.start()) + 1
    stated = tuple(int(group) for group in match.groups())
    print(f"check_fault_counts: README.md:{line} states {describe(stated)}")
    if stated != counted:
        print(f"check_fault_counts: FAILED, README.md:{line} does not state the manifest's counts")
        return 1
    print("check_fault_counts: the counts agree")
    return 0


def main():
    parser = argparse.ArgumentParser(description="Checks README.md's fault counts.")
    default_root = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
    parser.add_argument("--root", default=default_root, help="repository root")
    return run(parser.parse_args().root)


if __name__ == "__main__":
    sys.exit(main())
