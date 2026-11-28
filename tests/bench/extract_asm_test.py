#!/usr/bin/env python3
"""The loop selector of scripts/extract_asm.py on hand-made disassembly.

    python3 -I tests/bench/extract_asm_test.py

A sweep's loop is the backward-branch range that holds its first double multiply of the sweep's
own kind: packed for the lane sweep, scalar for the scalar one. Each function below holds one
loop of each kind, in both orders, so a selector that takes the first multiply of either kind
picks the wrong loop in one order. Exit 0 if every case finds its loop. Standard library only.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Importing must not write scripts/__pycache__ into the working tree.
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "..", "scripts"))

import extract_asm  # noqa: E402

HOW = {name: how for name, _, how, _ in extract_asm.TARGETS}


def arm_loop(start, multiply):
    """Three rows: a multiply, a decrement and a branch back to the multiply."""
    return [(start, multiply[0], multiply[1]), (start + 4, "subs", "x0, x0, #0x1"),
            (start + 8, "b.ne", f"0x{start:x} <f+0x{start:x}>")]  # fmt: skip


def x86_loop(start, multiply):
    return [(start, multiply[0], multiply[1]), (start + 4, "dec", "rcx"),
            (start + 8, "jne", f"0x{start:x} <f+0x{start:x}>")]  # fmt: skip


ARM_SCALAR = ("fmul", "d0, d1, d2")
ARM_PACKED = ("fmul.2d", "v0, v1, v2")
X86_SCALAR = ("vmulsd", "xmm0, xmm1, xmm2")
X86_PACKED = ("vmulpd", "ymm0, ymm1, ymm2")


def function(loop, first, second):
    """A function with a loop around `first` at rows 0-2, one around `second` at rows 3-5."""
    return loop(0x0, first) + loop(0xC, second) + [(0x18, "ret", "")]


CASES = []
ARCHES = (("arm", arm_loop, ARM_SCALAR, ARM_PACKED, False),
          ("x86", x86_loop, X86_SCALAR, X86_PACKED, True))  # fmt: skip
for arch, loop, scalar, packed, x86 in ARCHES:
    scalar_first = function(loop, scalar, packed)
    packed_first = function(loop, packed, scalar)
    CASES += [
        (f"{arch}: lane sweep, scalar loop first", scalar_first, x86, "lane-sweep", (3, 5)),
        (f"{arch}: lane sweep, packed loop first", packed_first, x86, "lane-sweep", (0, 2)),
        (f"{arch}: scalar sweep, scalar loop first", scalar_first, x86, "scalar-sweep", (0, 2)),
        (f"{arch}: scalar sweep, packed loop first", packed_first, x86, "scalar-sweep", (3, 5)),
    ]


def main():
    failures = 0
    for name, rows, x86, target, expected in CASES:
        got = extract_asm.find_loop(rows, x86, HOW[target])
        verdict = "ok" if got == expected else "FAILED"
        if got != expected:
            failures += 1
        print(f"{verdict:6} {name}: rows {got}, expected {expected}")
    only_other = function(arm_loop, ARM_SCALAR, ARM_SCALAR)
    got = extract_asm.find_loop(only_other, False, HOW["lane-sweep"])
    verdict = "ok" if got is None else "FAILED"
    failures += got is not None
    print(f"{verdict:6} arm: lane sweep with no packed multiply: rows {got}, expected None")
    print(f"extract_asm_test: {len(CASES) + 1 - failures} of {len(CASES) + 1} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
