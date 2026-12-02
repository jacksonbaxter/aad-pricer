#!/usr/bin/env python3
"""The QuantLib flag check (scripts/check_quantlib_flags.py) on synthetic compile databases.

    python3 -I tests/bench/quantlib_flags_test.py

Exit 0 when every case gives its expected verdict. Standard library only.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Importing must not write scripts/__pycache__ into the working tree.
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "..", "scripts"))

import check_quantlib_flags as flags  # noqa: E402

BASE = ["clang++", "-ffp-contract=off", "-O3", "-DNDEBUG", "-std=gnu++23"]
# Outside the build tree, as FETCHCONTENT_SOURCE_DIR_QUANTLIB puts it under the fault runner.
QL_SOURCE = "/cache/0123456789abcdef/quantlib-src"
QL = QL_SOURCE + "/" + flags.QUANTLIB_SAMPLE
QL_DEFAULT = "/b/_deps/quantlib-src/" + flags.QUANTLIB_SAMPLE  # FetchContent's own place.


def database(ql_args, bench_args, use_command=False, drop=None, ql_path=QL, per_unit=None,
             ql_others=None):  # fmt: skip
    """per_unit: {path suffix: extra args} for single units; ql_others: {QuantLib unit relative
    to its source dir: its args}, more QuantLib units beside the sample."""
    entries = []
    others = {QL_SOURCE + "/" + unit: args for unit, args in (ql_others or {}).items()}
    units = [ql_path] + list(others) + ["/repo/" + unit for unit in flags.BENCH_UNITS]
    for path in units:
        args = list(ql_args if path == ql_path else others.get(path, bench_args))
        for suffix, extra in (per_unit or {}).items():
            if path.endswith(suffix):
                args += extra
        args += ["-o", "x.o", "-c", path]
        if drop is not None and path.endswith(drop):
            continue
        directory = "/b"
        if path == ql_path and not path.startswith("/"):
            directory = QL_SOURCE
        entry = {"directory": directory, "file": path}
        if use_command:
            entry["command"] = " ".join(args)
        else:
            entry["arguments"] = args
        entries.append(entry)
    return entries


def bench_variant(extra, remove=()):
    return [a for a in BASE if a not in remove] + extra


CASES = [
    ("identical", database(BASE, BASE), 0),
    ("QuantLib in the build tree",
     database(BASE, BASE, ql_path=QL_DEFAULT), 0, "/b/_deps/quantlib-src"),
    ("QuantLib unit named relative to its directory",
     database(BASE, BASE, ql_path=flags.QUANTLIB_SAMPLE), 0),
    ("QuantLib unit only under another source dir",
     database(BASE, BASE, ql_path=QL_DEFAULT), 2),
    ("identical, command strings", database(BASE, BASE, use_command=True), 0),
    ("warnings, includes and definitions differ",
     database(BASE + ["-Wall", "-Wno-unknown-pragmas", "-DBOOST_ALL_NO_LIB", "-isystem", "/x"],
              BASE + ["-Wall", "-Wextra", "-Werror", "-I", "/y", "-DAADP=1"]), 0),
    ("bench at -O2", database(BASE, bench_variant(["-O2"], remove=("-O3",))), 1),
    ("bench adds a later -O1", database(BASE, bench_variant(["-O1"])), 1),
    ("QuantLib without -ffp-contract=off",
     database([a for a in BASE if a != "-ffp-contract=off"], BASE), 1),
    ("LTO on QuantLib only", database(BASE + ["-flto=thin"], BASE), 1),
    ("a CPU on the bench only", database(BASE, bench_variant(["-mcpu=apple-m4"])), 1),
    ("AVX2 on QuantLib only", database(BASE + ["-mavx2", "-mfma"], BASE), 1),
    ("NDEBUG missing on the bench", database(BASE, bench_variant([], remove=("-DNDEBUG",))), 1),
    ("fast math on the bench", database(BASE, bench_variant(["-ffast-math"])), 1),
    ("different -arch", database(BASE + ["-arch", "arm64"], BASE + ["-arch", "x86_64"]), 1),
    ("no QuantLib unit", database(BASE, BASE, drop="mcbarrierengine.cpp"), 2),
    ("a bench unit missing", database(BASE, BASE, drop="quantlib_side.cpp"), 2),
    # Code generation set on one target or one file, not through the global flags.
    ("-funroll-loops on one bench unit",
     database(BASE, BASE, per_unit={"bench/quantlib/ours.cpp": ["-funroll-loops"]}), 1),
    ("-fno-vectorize on QuantLib only", database(BASE + ["-fno-vectorize"], BASE), 1),
    ("-fno-slp-vectorize on the bench only", database(BASE, bench_variant(["-fno-slp-vectorize"])),
     1),
    ("-fomit-frame-pointer on one bench unit",
     database(BASE, BASE, per_unit={"src/pricer/pricer.cpp": ["-fno-omit-frame-pointer"]}), 1),
    ("-fstrict-aliasing on QuantLib only", database(BASE + ["-fno-strict-aliasing"], BASE), 1),
    ("-fno-exceptions on the bench only", database(BASE, bench_variant(["-fno-exceptions"])), 1),
    ("an -mllvm value that differs",
     database(BASE + ["-mllvm", "-inline-threshold=100"],
              bench_variant(["-mllvm", "-inline-threshold=500"])), 1),
    ("an -Xclang option on the bench only",
     database(BASE, bench_variant(["-Xclang", "-fno-pch-timestamp"])), 1),
    ("another QuantLib unit at -O2",
     database(BASE, BASE,
              ql_others={"ql/math/matrix.cpp": bench_variant(["-O2"], remove=("-O3",))}), 1),
    ("another QuantLib unit with the sample's flags",
     database(BASE, BASE, ql_others={"ql/math/matrix.cpp": BASE}), 0),
    # CMake gives a library -fPIC and an executable -fPIE by its target type, on both sides.
    ("-fPIC on libraries, -fPIE on the bench's executable",
     database(BASE + ["-fPIC"], BASE + ["-fPIC"],
              per_unit={"bench/quantlib/main.cpp": ["-fPIE"]}), 0),
    ("colour and diagnostics flags differ",
     database(BASE + ["-fdiagnostics-show-option"], BASE + ["-fcolor-diagnostics"]), 0),
]


def main():
    failures = 0
    for name, db, expected, *source in CASES:
        status, lines = flags.check(db, source[0] if source else QL_SOURCE)
        verdict = "ok" if status == expected else "FAILED"
        if status != expected:
            failures += 1
        print(f"{verdict:6} {name}: exit {status}, expected {expected}")
        if status != expected:
            for line in lines:
                print("       " + line)
    print(f"quantlib_flags_test: {len(CASES) - failures} of {len(CASES)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
