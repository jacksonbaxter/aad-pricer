#!/usr/bin/env python3
"""scripts/simd_rerun_verdict.py on hand-worked inputs.

    python3 -I tests/simd/simd_rerun_verdict_test.py <scratch-dir> [<aadp_report_cell>]

For each host the test writes, under the scratch directory, a complete synthetic run of
registration 5 (32 stamped files of one commit: 29 of the first build, 3 of the second, told apart
by cxx_flags), the published files of 8bb2116 (some moved to replaced/, some left at the top level),
a step record, vectorisation records with their straight-line tables, the second build's unit record,
step records of later windows with their controls' files and, for linux-zen1, the diagnosis's
summary of figures seen. The numbers are made up so that every figure can be worked by hand: 1,024 values (or 4,096 bytes) a call and 5 x 50 calls a file, so a per-kernel
file's cycles a value is perf_cycles / 256,000; a row's mean manual time is 1,000 ns per cycle of
its figure, so a time and a cycles difference are the same. Every refusal, band case, prediction,
verdict and --check case below must come out as stated. With the reader given, cells are also read
back through aadp_report_cell, the results area's own report reader. Exit 0 if all hold.
"""

import importlib.util
import json
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "simd_rerun_verdict.py"
RUN_COMMIT = "0123456789abcdef0123456789abcdef01234567"
OTHER_COMMIT = "fedcba9876543210fedcba9876543210fedcba98"
PUBLISHED_COMMIT = "8bb2116be2fb3a66129edff1e0b1d7b2e5efcb6c"
BINARY = "ab" * 32
OLD_BINARY = "cd" * 32
SECOND_BINARY = "be" * 32
FLAGS = {"linux-zen1": "-ffp-contract=off -DHWY_COMPILE_ONLY_STATIC -march=x86-64-v3 -maes -mpclmul -O3 -DNDEBUG",
         "mac-m4max": "-ffp-contract=off -DHWY_COMPILE_ONLY_STATIC -O3 -DNDEBUG"}  # fmt: skip
OFF = " -fno-vectorize -fno-slp-vectorize"
PRICING = ("simd-european", "simd-asian252", "simd-barrier-onestep")
SECOND = [f"{w}-scalar-vectorisers-off" for w in PRICING]
# The second build's scalar mean as a multiple of the first build's (1.01e6 ns a call).
SECOND_NEW = {"linux-zen1": {"simd-european": 1.01, "simd-asian252": 1.10, "simd-barrier-onestep": 1.25},
              "mac-m4max": {"simd-european": 1.0, "simd-asian252": 1.05, "simd-barrier-onestep": 0.9}}  # fmt: skip
VALUES = 1024
BYTES = 4096
CALLS = 5 * 50
KERNELS = ("exp", "log", "inverse-normal", "normal-cdf")
WORKLOADS = {"simd-european": 20, "simd-asian252": 5, "simd-barrier-onestep": 10, "simd-math": 50}
LANES = {"linux-zen1": 4, "mac-m4max": 2}
PRICING_ROWS = {"linux-zen1": ("scalar", "lanes-1", "lanes-2", "lanes-4"), "mac-m4max": ("scalar", "lanes-1", "lanes-2")}

# Per host, variant: (new cycles a value or byte, new cv). Unlisted cvs are 0.002.
NEW = {
    "linux-zen1": {
        "exp-novec": 33.0, "exp-plain": 20.0, "exp-indirect": 41.0, "exp-lanes-1": 10.2, "exp-lanes-4": 10.4,
        "log-novec": 50.0, "log-plain": 25.0, "log-indirect": 60.0, "log-lanes-1": 12.0, "log-lanes-4": 14.0,
        "inverse-normal-novec": 48.0, "inverse-normal-plain": 46.0, "inverse-normal-indirect": 56.0,
        "inverse-normal-lanes-1": 50.0, "inverse-normal-lanes-4": 52.0,
        "normal-cdf-novec": 120.0, "normal-cdf-plain": 121.0, "normal-cdf-indirect": 125.0,
        "normal-cdf-lanes-1": 80.0, "normal-cdf-lanes-4": 40.0,
        "philox-novec": 4.0, "philox-plain": 1.2, "philox-lanes-1": 2.6, "philox-lanes-4": 1.25,
        "xoshiro256pp-scalar": 0.47,
    },
    "mac-m4max": {
        "exp-novec": 20.0, "exp-plain": 10.0, "exp-indirect": 30.0, "exp-lanes-1": 9.0, "exp-lanes-2": 5.0,
        "log-novec": 30.0, "log-plain": 15.0, "log-indirect": 30.5, "log-lanes-1": 8.0, "log-lanes-2": 4.0,
        "inverse-normal-novec": 25.0, "inverse-normal-plain": 25.2, "inverse-normal-indirect": 28.0,
        "inverse-normal-lanes-1": 50.0, "inverse-normal-lanes-2": 48.0,
        "normal-cdf-novec": 72.0, "normal-cdf-plain": 70.0, "normal-cdf-indirect": 73.0,
        "normal-cdf-lanes-1": 83.0, "normal-cdf-lanes-2": 47.0,
        "philox-novec": 1.4, "philox-plain": 1.375, "philox-lanes-1": 1.545, "philox-lanes-2": 0.95,
        "xoshiro256pp-scalar": 0.358,
    },
}  # fmt: skip
NEW_CV = {"linux-zen1": {"normal-cdf-lanes-1": 0.07}, "mac-m4max": {}}
# Published per-kernel figures and cvs (8bb2116's variant names); a variant missing has no file.
PUBLISHED = {
    "linux-zen1": {
        "exp-scalar": (44.0, 0.005), "exp-lanes-1": (10.0, 0.005), "exp-lanes-4": (10.0, 0.005),
        "log-scalar": (62.0, 0.002), "log-lanes-1": (12.0, 0.012), "log-lanes-4": (10.0, 0.14),
        "inverse-normal-scalar": (55.7, 0.009), "inverse-normal-lanes-1": (50.0, 0.001),
        "inverse-normal-lanes-4": (50.0, 0.03),
        "normal-cdf-scalar": (125.0, 0.001), "normal-cdf-lanes-1": (80.0, 0.002), "normal-cdf-lanes-4": (40.0, 0.003),
        "philox-scalar": (1.2, 0.9), "philox-lanes-1": (2.6, 0.001), "philox-lanes-4": (1.25, 0.004),
        "xoshiro256pp-scalar": (0.47, 0.004),
    },
    "mac-m4max": {
        "exp-scalar": (30.0, 0.004), "exp-lanes-1": (9.0, 0.005),
        "log-lanes-1": (8.0, 0.006), "log-lanes-2": (4.0, 0.004),
        "inverse-normal-scalar": (25.3, 0.003), "inverse-normal-lanes-2": (48.0, 0.005),
        "normal-cdf-scalar": (73.2, 0.003), "normal-cdf-lanes-1": (83.0, 0.002), "normal-cdf-lanes-2": (47.0, 0.003),
        "philox-scalar": (1.375, 0.003), "philox-lanes-1": (1.545, 0.004), "philox-lanes-2": (0.95, 0.002),
        "xoshiro256pp-scalar": (0.358, 0.003),
    },
}  # fmt: skip
# The unfiltered simd-math file of 8bb2116 has every per-kernel variant, at these figures.
UNFILTERED_ONLY = {"linux-zen1": {}, "mac-m4max": {"exp-lanes-2": (5.0, 0.004), "inverse-normal-lanes-1": (50.0, 0.001),
                                                 "log-scalar": (40.0, 0.004)}}  # fmt: skip
# The diagnosis's medians (c_indirect, c_direct, c_scalar_inline), linux-zen1.
SEEN = {"exp": (40.0, 20.0, 30.0), "log": (60.0, 25.0, 50.0), "inverse-normal": (56.0, 46.0, 48.0),
        "normal-cdf": (125.0, 121.0, 120.0)}  # fmt: skip
failures = []


def load_shared():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("report_summary", ROOT / "scripts" / "report_summary.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rs = load_shared()


def check(what, ok):
    print(("ok: " if ok else "FAILED: ") + what)
    if not ok:
        failures.append(what)


def stems(host):
    wide = f"lanes-{LANES[host]}"
    kernel = [f"simd-math-{k}-{v}" for k in KERNELS for v in ("novec", "plain", "indirect", "lanes-1", wide)]
    rng = [f"simd-math-philox-{v}" for v in ("novec", "plain", "lanes-1", wide)] + ["simd-math-xoshiro256pp-scalar"]
    return list(WORKLOADS) + kernel + rng + SECOND


def math_rows(host, published):
    if published:
        wide = f"lanes-{LANES[host]}"
        names = [f"{k}-{v}" for k in KERNELS for v in ("scalar", "lanes-1", wide)]
        return names + ["philox-scalar", "philox-lanes-1", f"philox-{wide}", "xoshiro256pp-scalar"]
    return [s[len("simd-math-"):] for s in stems(host)[4:29]]


def section(workload, host, check_lines=None):
    wide = LANES[host]
    if workload != "simd-math":
        lines = [f"@section simd_{workload}", "a pricing workload", "paths: 4096 in 4 batches, one thread, seed 1"]
        return "\n".join(lines + [f"check lanes-{w}-bits: pass, mean" for w in (1, 2, wide)]) + "\n"
    lines = ["@section simd_simd-math", "each math kernel", f"values per call: {VALUES}; time per call"]
    if check_lines is None:
        check_lines = []
        for k in KERNELS:
            for form in ("novec", "plain", "lanes-1", f"lanes-{wide}"):
                check_lines.append(f"check {k}-{form}-bits: pass, {VALUES} values")
    lines += check_lines
    lines.append(f"philox: 256 Philox4x32-10 blocks a call, {BYTES} bytes a call; time per byte is the time over {BYTES}")
    lines += [f"check philox-{form}-bits: pass, 1024 words" for form in ("novec", "lanes-1", f"lanes-{wide}")]
    lines.append(f"xoshiro256pp: 512 outputs of 64 bits a call, {BYTES} bytes a call; time per 64 bits")
    lines.append("check xoshiro256pp-kat: pass, the first 4 outputs")
    return "\n".join(lines) + "\n"


def stamped(path, header, workload, rows, host, check_lines=None):
    """rows: [(variant, mean ns, cv)]."""
    runs = []
    for variant, mean, cv in rows:
        name = f"{workload}.{variant}/iterations:{WORKLOADS[workload]}/repeats:5/manual_time"
        runs += [{"run_name": name, "run_type": "iteration", "real_time": mean, "time_unit": "ns"},
                 {"run_name": name, "aggregate_name": "mean", "real_time": mean, "time_unit": "ns"},
                 {"run_name": name, "aggregate_name": "cv", "real_time": cv, "time_unit": "ns"}]  # fmt: skip
    lines = ["aadp-results 1"] + [f"{k}: {v}" for k, v in header.items()]
    lines += ["@section benchmark_json", json.dumps({"benchmarks": runs})]
    path.write_text("\n".join(lines) + "\n" + section(workload, host, check_lines), encoding="utf-8")


def header(host, commit, workload, cycles=1000):
    return {"claim": "result", "reportable": "yes", "host_label": host, "compiler_id": "Clang",
            "compiler_version": "23.1.4", "cxx_flags": FLAGS[host], "build_type": "Release",
            "simd_cmake_target": "avx2" if host == "linux-zen1" else "baseline",
            "simd_target": "AVX2" if host == "linux-zen1" else "NEON", "simd_double_lanes": LANES[host],
            "repetitions": 5, "batches_per_repetition": WORKLOADS[workload], "commit": commit,
            "simd_check": "pass", "perf_cycles": cycles}  # fmt: skip


def units(variant):
    return BYTES if variant.startswith(("philox", "xoshiro")) else VALUES


def new_file(directory, host, stem, stamp, overrides=None):
    o = overrides or {}
    second = stem in SECOND
    workload = stem.split("-scalar-")[0] if second else stem if stem in WORKLOADS else "simd-math"
    h = header(host, o.get("commit", RUN_COMMIT), workload)
    if second:
        h["cxx_flags"] += OFF
        rows = [("scalar", 1.01e6 * SECOND_NEW[host][workload], 0.002)]
    elif workload == "simd-math" and stem != "simd-math":
        variant = stem[len("simd-math-"):]
        h["perf_cycles"] = round(NEW[host][variant] * CALLS * units(variant))
        rows = [(variant, NEW[host][variant] * 1000.0, NEW_CV[host].get(variant, 0.002))]
    elif workload == "simd-math":
        rows = [(v, NEW[host][v] * 1000.0, NEW_CV[host].get(v, 0.002)) for v in math_rows(host, False)]
    else:
        rows = [(v, 1.01e6, 0.002) for v in PRICING_ROWS[host]]
    h.update(o.get("header", {}))
    path = directory / f"{stem}-{stamp}.txt"
    stamped(path, h, workload, rows, host, o.get("checks", {}).get(stem))
    return path


def published_file(directory, host, stem, n):
    workload = stem if stem in WORKLOADS else "simd-math"
    h = header(host, PUBLISHED_COMMIT, workload)
    figures = dict(PUBLISHED[host], **UNFILTERED_ONLY[host])
    if workload == "simd-math" and stem != "simd-math":
        variant = stem[len("simd-math-"):]
        figure, cv = PUBLISHED[host][variant]
        h["perf_cycles"] = round(figure * CALLS * units(variant))
        rows = [(variant, figure * 1000.0, cv)]
        checks = [f"check {k}-lanes-1-bits: pass, x" for k in KERNELS]
    elif workload == "simd-math":
        rows = [(v, figures[v][0] * 1000.0, figures[v][1]) for v in math_rows(host, True)]
        checks = [f"check {k}-lanes-1-bits: pass, x" for k in KERNELS]
    else:
        rows = [(v, 1.0e6, 0.004 if v == "lanes-1" else 0.02) for v in PRICING_ROWS[host]]
        checks = None
    stamped(directory / f"{stem}-2026111{n % 10}T1{n // 60 % 10}{n % 60:02d}00Z.txt", h, workload, rows, host, checks)


def step_stamp(i, second):
    return f"20261202T10{i:02d}{second:02d}Z"


# Withdrawal reasons as the runner writes them in the step record. A step never run to its end has none
# in its file, end, exit and CPU cells (and in its start, unless it was cut off once started); a
# step withdrawn after it wrote its file names that file.
UNFINISHED = ("not-run", "cut-off")
NAMED_FILE = ("cpu5-busy", "header-", "stamp-outside-step", "move-changed", "proc-stat-unreadable")


def step_record(directory, host, withdrawn=(), sha_after=BINARY, ran_busy=None, start_second=0,
                commit=RUN_COMMIT, name="simd-rerun-steps-20261202T100000Z.txt", second_after=SECOND_BINARY):  # fmt: skip
    lines = ["aadp-results 1", "record: simd-rerun-steps 1", f"host_label: {host}", f"commit: {commit}",
             "binary: build/release/bin/aadp_bench_simd", f"binary_sha256_before: {BINARY}",
             f"binary_sha256_after: {sha_after}", "second_binary: build/release-vectorisers-off/bin/aadp_bench_simd",
             f"second_binary_sha256_before: {SECOND_BINARY}", f"second_binary_sha256_after: {second_after}",
             "started_at: 2026-12-02T10:00:00Z", "ended_at: 2026-12-02T10:40:00Z", "steps: 32"]  # fmt: skip
    linux = host == "linux-zen1"
    if linux:
        lines += ["measured_cpu: 4", "sibling_cpu: 5", "withdrawal_rule: sibling busy share above 0.02 in the step"]
    else:
        lines.append("withdrawal_rule: the night's rule, as it stands")
    columns = [("file", "text", "none"), ("started", "text", "utc"), ("ended", "text", "utc"),
               ("exit", "integer", "none"), ("status", "text", "none"), ("reason", "text", "none")]  # fmt: skip
    if linux:
        columns += [(f"cpu{c}_busy", "real", "share") for c in range(8)]
    rows = []
    for i, stem in enumerate(stems(host)):
        reason = withdrawn.get(stem) if isinstance(withdrawn, dict) else None
        if reason in UNFINISHED:  # as the runner writes a step never run to its end: none where nothing was read
            cells = ["none", step_stamp(i, start_second) if reason == "cut-off" else "none", "none", "none",
                     "withdrawn", reason] + (["none"] * 8 if linux else [])  # fmt: skip
            rows.append((stem, cells))
            continue
        status, code = ("withdrawn", "9" if reason == "exit-9" else "0") if reason else ("ran", "0")
        # The runner names a withdrawn step's file when it wrote one (it is kept apart, not in the run's folder).
        file = f"{stem}-{step_stamp(i, 1)}.txt" if not reason or reason.startswith(NAMED_FILE) else "none"
        cells = [file, step_stamp(i, start_second), step_stamp(i, 50), code, status, reason or "none"]
        if linux and reason == "proc-stat-unreadable":
            cells += ["none"] * 8
        elif linux:
            sibling = 0.031 if reason and reason.startswith("cpu5") else (ran_busy or {}).get(stem, 0.001)
            cells += [rs.real_cell(1.0 if c == 4 else sibling if c == 5 else 0.003) for c in range(8)]
        rows.append((stem, cells))
    table = rs.table("simd_rerun_steps", "The run's steps in order", columns, rows)
    (directory / name).write_text("\n".join(lines) + "\n\n" + table, encoding="utf-8")


def later_record(directory, host, rows, start, header=None, columns=None, busy=None):
    """A later window's step record, started at `start` (20261205T1000Z, to the minute): rows [(stem,
    role, reason or None if it ran)], one step a minute; a step that ran names its file, stamped a
    second after its start. `header` changes header lines (None: left out), `columns` the name of the
    last column, `busy` {stem: cpu5's busy share}."""
    day, hour = f"{start[:4]}-{start[4:6]}-{start[6:8]}", int(start[9:11])
    keys = {"record": "simd-rerun-steps-named 1", "host_label": host, "commit": RUN_COMMIT,
            "binary": "build/release/bin/aadp_bench_simd", "binary_sha256_before": BINARY,
            "binary_sha256_after": BINARY, "second_binary": "build/release-vectorisers-off/bin/aadp_bench_simd",
            "second_binary_sha256_before": SECOND_BINARY, "second_binary_sha256_after": SECOND_BINARY,
            "started_at": f"{day}T{hour:02d}:00:00Z", "ended_at": f"{day}T{hour:02d}:30:00Z", "steps": len(rows)}  # fmt: skip
    keys |= {"measured_cpu": 4, "sibling_cpu": 5} if host == "linux-zen1" else {}
    keys |= {f"{k}_{w}": "made-up-1" for k in ("kernel", "libc6", "microcode") for w in ("start", "end")}
    keys = {k: v for k, v in (keys | (header or {})).items() if v is not None}
    cols = [("file", "text", "none"), ("started", "text", "utc"), ("ended", "text", "utc"),
            ("exit", "integer", "none"), ("status", "text", "none"), ("reason", "text", "none")]  # fmt: skip
    cols += [(f"cpu{c}_busy", "real", "share") for c in range(8)] if host == "linux-zen1" else []
    cols += [(columns or "role", "text", "none")]
    cells = []
    for i, (stem, role, reason) in enumerate(rows):
        at = f"{start[:11]}{i:02d}"
        row = [f"{stem}-{at}01Z.txt" if reason is None else "none", f"{at}00Z", f"{at}50Z",
               "0" if reason is None else "1", "ran" if reason is None else "withdrawn", reason or "none"]  # fmt: skip
        shares = [rs.real_cell((busy or {}).get(stem, 0.001) if c == 5 else 0.001) for c in range(8)]
        cells.append((stem, row + (shares if host == "linux-zen1" else []) + [role]))
    text = rs.summary_file(list(keys.items()), [rs.table("simd_rerun_steps", "The window's steps in order", cols, cells)])
    path = directory / f"simd-rerun-steps-{start[:11]}0000Z.txt"
    path.write_text(text, encoding="utf-8")
    return path


LOOPS = [f"{k}-{f}" for k in KERNELS for f in ("novec", "plain", "indirect")] + [
    "philox-novec", "philox-plain", "xoshiro256pp-scalar"]  # fmt: skip
# The straight-line sites of the draft's records: the normal CDF in both its loops, and on
# linux-zen1 the copy of each Philox block's words in philox-novec.
SLP = {"normal-cdf-novec": [("aadp::pricer::NormalCdf", "common.hpp:40"), ("aadp::pricer::NormalCdf", "exp.hpp:99")],
       "normal-cdf-plain": [("aadp::pricer::NormalCdf", "common.hpp:40"), ("aadp::pricer::NormalCdf", "exp.hpp:99")]}  # fmt: skip
SITES = [("function", "text", "-"), ("source_line", "text", "-")]


def slp_rows(sites, key):
    return [(f"{key}.{n}", [f, w]) for n, (f, w) in enumerate(sites, 1)] or [(f"{key}.0", ["none", "none"])]


def record(directory, host, sha=BINARY, novec_vectorised=(), name="simd-vectorisation-20261202T110000Z.txt",
           philox_novec_inlined="yes"):  # fmt: skip
    wide = LANES[host]
    vectorised = {"exp-plain", "log-plain"} | ({"philox-plain"} if host == "linux-zen1" else set())
    vectorised |= set(novec_vectorised)
    out = {"normal-cdf": "aadp::pricer::NormalCdf", "inverse-normal": "aadp::math::inverse_normal_detail::SelectForm"}
    rows = []
    for loop in LOOPS:
        kernel = loop.rsplit("-", 1)[0]
        if loop.endswith("indirect"):
            inlined, callee = "none", "through_a_pointer"
        elif loop == "philox-novec" and philox_novec_inlined != "yes":
            inlined, callee = "no", "aadp::Philox4x32_10"
        else:
            inlined, callee = ("no", out[kernel]) if kernel in out else ("yes", "none")
        yes = loop in vectorised
        rows.append((loop, ["yes" if yes else "no", str(wide if yes else 1), inlined, callee]))
    columns = [("vectorised", "text", "none"), ("width", "integer", "lanes"), ("inlined", "text", "none"),
               ("out_of_line", "text", "none")]  # fmt: skip
    table = rs.table("simd_vectorisation", "Each loop as the compiler's record gives it", columns, rows)
    slp = dict(SLP, **({"philox-novec": [("anon::PhiloxNovec", "constexpr_c_functions.h:227")]} if host == "linux-zen1" else {}))
    slp_table = rs.table("simd_slp", "Straight-line sites", SITES, [x for loop in LOOPS for x in slp_rows(slp.get(loop, []), loop)])
    pricer = rs.table("pricer_vectorised_loops", "The pricer's vectorised loops",
                      [("function", "text", "none"), ("source_line", "text", "none"), ("width", "integer", "lanes")],
                      [("none", ["none", "none", "0"])])  # fmt: skip
    pricer_slp = rs.table("pricer_slp", "Straight-line sites", SITES, slp_rows([("aadp::pricer::NormalCdf", "exp.hpp:99")], "site"))
    lines = ["aadp-results 1", "summary: simd_vectorisation 1", "summary_tool: scripts/simd_vectorisation_record.py",
             "registration: docs/REGISTERED-RUNS.md, 5", f"commit: {RUN_COMMIT}", f"host_label: {host}",
             f"binary_sha256: {sha}", f"object_sha256: {'ef' * 32}"]  # fmt: skip
    (directory / name).write_text("\n".join(lines) + "\n\n" + table + slp_table + pricer + pricer_slp, encoding="utf-8")


def unit_record(directory, host, loops=(), sites=(), sha=SECOND_BINARY, name="unit-vectorisation-pricer-20261202T111000Z.txt"):
    """The second build's record of the pricer's unit: loops [(function, line, width)], sites [(function, line)]."""
    columns = [("function", "text", "-"), ("source_line", "text", "-"), ("width", "integer", "lanes")]
    rows = [(f"loop-{n}", [f, w, str(v)]) for n, (f, w, v) in enumerate(loops, 1)] or [("none", ["none", "none", "0"])]
    lines = ["aadp-results 1", "summary: unit_vectorisation 1", "summary_tool: scripts/simd_vectorisation_record.py",
             f"commit: {RUN_COMMIT}", f"host_label: {host}", "build_dir: release-vectorisers-off",
             "unit: src/pricer/pricer.cpp", f"unit_sha256: {'aa' * 32}", "binary: bin/aadp_bench_simd",
             f"binary_sha256: {sha}"]  # fmt: skip
    text = rs.summary_file([tuple(line.split(": ", 1)) for line in lines[1:]],
                           [rs.table("unit_vectorised_loops", "Loops", columns, rows),
                            rs.table("unit_slp", "Straight-line sites", SITES, slp_rows(list(sites), "site"))])  # fmt: skip
    (directory / name).write_text(text, encoding="utf-8")


def seen(path):
    columns = [("c_indirect", "real", "cycles/value"), ("c_direct", "real", "cycles/value"),
               ("c_scalar_inline", "real", "cycles/value")]  # fmt: skip
    rows = [(k, [rs.real_cell(x) for x in v]) for k, v in SEEN.items()]
    text = rs.summary_file([("summary", "simd_call_verdict 2")], [rs.table("simd_call_kernels", "Seen", columns, rows)])
    path.write_text(text, encoding="utf-8")


def fixture(root, host, withdrawn=None, skip_record=False, skip_unit=False, **step_options):
    if root.exists():
        shutil.rmtree(root)
    run_dir, replaced, records = root / "run", root / "run" / "replaced", root / "run" / "records"
    for d in (run_dir, replaced, records):
        d.mkdir(parents=True)
    withdrawn = withdrawn or {}
    for i, stem in enumerate(stems(host)):
        if stem not in withdrawn:
            new_file(run_dir, host, stem, step_stamp(i, 1))
    old = list(WORKLOADS) + [f"simd-math-{v}" for v in PUBLISHED[host]]
    for n, stem in enumerate(old):
        # The pricing files stay at the top level; the rest has moved to replaced/.
        published_file(run_dir if stem in ("simd-european", "simd-asian252", "simd-barrier-onestep") else replaced, host,
                       stem, n)  # fmt: skip
    step_record(records, host, withdrawn, **step_options)
    record(records, host, sha=OLD_BINARY, name="simd-vectorisation-20261117T120000Z.txt")
    if not skip_record:
        record(records, host)
    if not skip_unit:
        unit_record(records, host)
    seen(root / "seen.txt")
    return root


def run(root, host, *extra):
    done = subprocess.run(
        [sys.executable, "-I", str(SCRIPT), "--host", host, "--run", str(root / "run"),
         "--published", str(root / "run" / "replaced"), "--records", str(root / "run" / "records"),
         "--summary", str(root / "run" / "records" / "simd-rerun-summary.txt"), "--seen", str(root / "seen.txt"),
         *extra],
        capture_output=True, text=True, check=False,
    )  # fmt: skip
    return done.returncode, done.stdout, done.stderr


def cells(text, table):
    try:
        return rs.read_table(text, table)
    except (rs.Refused, ValueError):
        return {}


def linux(scratch, reader):
    root = fixture(scratch / "linux", "linux-zen1")
    code, out, err = run(root, "linux-zen1")
    check("linux-zen1: a complete run gives a summary", code == 0)
    if code != 0:
        print(err)
    u = cells(out, "rerun_unchanged")
    row = u.get("simd-math-exp-lanes-1.cycles", {})
    check("cv under 1%: band 3%, +2% inside",
          (row.get("published"), row.get("new"), row.get("difference"), row.get("band"), row.get("result"))
          == ("1e+01", "10.2", "0.02", "0.03", "inside"))  # fmt: skip
    check("cv under 1%: +4% outside", u.get("simd-math-exp-lanes-4.cycles", {}).get("result") == "outside")
    row = u.get("simd-math-inverse-normal-lanes-4.cycles", {})
    check("inverse-normal-lanes-4: cv 3% gives a band of 6%, +4% inside",
          row.get("band") == "0.06" and row.get("result") == "inside")
    row = u.get("simd-math-log-lanes-1.cycles", {})
    check("cv 1.2%: the band is 3%, the wider of 3% and 2.4%", row.get("band") == "0.03" and row.get("result") == "inside")
    row = u.get("simd-math-log-lanes-4.time", {})
    check("cv 14%: no band", row.get("band") == "none" and row.get("result") == "no_band" and row.get("new") == "1.4e+04")
    row = u.get("simd-math-philox-plain.cycles", {})
    check("philox-plain is held to the published philox-scalar, its listed predecessor",
          row.get("published_file", "").startswith("simd-math-philox-scalar-") and row.get("result") == "no_band")
    row = u.get("simd-math.philox-plain.time", {})
    check("the unfiltered file's philox-plain row reads philox-scalar's", row.get("published") == "1.2e+03")
    check("the unfiltered file's changed rows are not compared", "simd-math.exp-novec.time" not in u)
    row = u.get("simd-european.lanes-4.time", {})
    check("a pricing row: +1% inside a 4% band (cv 2%)", row.get("band") == "0.04" and row.get("result") == "inside")
    row = u.get("simd-math-normal-cdf-lanes-1.cycles", {})
    check("normal-cdf-lanes-1 cv 7% is unsteady", row.get("cv_new") == "0.07" and row.get("unsteady") == "yes")
    r = cells(out, "rerun_rows")
    check("every row of the run is listed with its cv",
          len(r) == 25 + 25 + 3 * 4 + 3 and r.get("simd-math.normal-cdf-lanes-1", {}).get("unsteady") == "yes")
    row = r.get("simd-asian252-scalar-vectorisers-off", {})
    check("the second build's row is listed, published with its record",
          row.get("record_line") == "pricer-vectorisers-off" and row.get("published") == "yes" and row.get("mean") == "1.111e+06")
    check("novec rows are published with a record", r.get("simd-math-exp-novec", {}).get("published") == "yes")
    f = cells(out, "rerun_forms_seen")
    check("exp novec 33 against seen 30: +10% outside the 5% band",
          f.get("exp-novec", {}).get("seen") == "3e+01" and f["exp-novec"].get("result") == "outside")
    check("exp indirect 41 against seen 40: inside", f.get("exp-indirect", {}).get("result") == "inside")
    check("log plain against the diagnosis's direct form", f.get("log-plain", {}).get("seen") == "25")
    p = cells(out, "rerun_forms_predicted")
    check("linux-zen1 predicts Philox only: novec 4.0 above plain 1.2 beyond the band, met",
          set(p) == {"philox-novec-above-plain"} and p["philox-novec-above-plain"].get("result") == "met")
    rec = cells(out, "rerun_record")
    check("the record's line for exp-plain: vectorised 4 wide, as seen",
          rec.get("exp-plain") == {"vectorised": "yes", "width": "4", "inlined": "yes", "out_of_line": "none",
                                   "as_registered": "same", "straight_line_sites": "0"})  # fmt: skip
    check("the inverse normal's helper out of line, spelt as the record script spells it, as seen",
          rec.get("inverse-normal-novec", {}).get("as_registered") == "same")
    check("philox-plain vectorised 4 wide on linux-zen1, as seen", rec.get("philox-plain", {}).get("as_registered") == "same")
    check("philox-novec: the generator inlined, as seen", rec.get("philox-novec", {}).get("as_registered") == "same")
    check("the normal CDF's loops: two straight-line sites each", rec.get("normal-cdf-novec", {}).get("straight_line_sites") == "2")
    pricer = cells(out, "rerun_record_pricer")
    check("the pricer's table: none vectorised in either build",
          pricer.get("as-built.none", {}).get("width") == "0" and pricer.get("vectorisers-off.none", {}).get("width") == "0")
    slp = cells(out, "rerun_record_slp")
    check("the straight-line table: each loop's sites by function and line, the pricer in each build",
          slp.get("normal-cdf-novec.2") == {"function": "aadp::pricer::NormalCdf", "source_line": "exp.hpp:99"}
          and slp.get("philox-novec.1", {}).get("source_line") == "constexpr_c_functions.h:227"
          and slp.get("exp-novec.0") == {"function": "none", "source_line": "none"}
          and slp.get("pricer.as-built.1", {}).get("source_line") == "exp.hpp:99"
          and slp.get("pricer.vectorisers-off.0") == {"function": "none", "source_line": "none"})  # fmt: skip
    off = cells(out, "rerun_vectorisers_off")
    row = off.get("simd-european", {})
    check("linux-zen1 european: vectorisers off 1% slower, equal within the 3% band, met",
          (row.get("difference"), row.get("band"), row.get("predicted"), row.get("result")) == ("0.01", "0.03", "equal", "met"))
    row = off.get("simd-asian252", {})
    check("linux-zen1 asian252: 10% slower, slower met, inside the expected 5% to 20%",
          (row.get("difference"), row.get("predicted"), row.get("expected_size"), row.get("size"), row.get("result"))
          == ("0.1", "slower", "0.05-0.2", "inside", "met"))  # fmt: skip
    row = off.get("simd-barrier-onestep", {})
    check("linux-zen1 barrier: 25% slower, met, outside the expected size above it (not a miss)",
          (row.get("size"), row.get("result"), row.get("gap")) == ("outside-above", "met", "0.2"))
    p1 = cells(out, "rerun_simd1_pricing").get("simd-asian252", {})
    check("SIMD-1 pricing: over the scalar as built from one file, over the scalar with the vectorisers off over the same lanes",
          (p1.get("over_scalar_as_built"), p1.get("over_scalar_vectorisers_off"), p1.get("over_lanes_1"))
          == ("1", "1.1", "1") and p1.get("second_file", "").startswith("simd-asian252-scalar-vectorisers-off-"))  # fmt: skip
    status = cells(out, "rerun_record_status").get("unit-record", {})
    check("the second record is chosen by the second binary's sha256",
          status.get("status") == "used" and status.get("binary_sha256") == SECOND_BINARY)
    v = cells(out, "rerun_verdicts")
    rng4 = v.get("RNG-4", {})
    check("RNG-4: novec 48 and plain 46 straddle 47, the verdict is novec's",
          (rng4.get("novec"), rng4.get("plain"), rng4.get("novec_side"), rng4.get("plain_side"), rng4.get("straddle"),
           rng4.get("verdict")) == ("48", "46", "missed", "met", "yes", "missed"))  # fmt: skip
    rng1 = v.get("RNG-1", {})
    check("RNG-1: philox-novec 4.0 against 3.6, philox-plain 1.2 beside",
          rng1.get("verdict") == "missed" and rng1.get("straddle") == "yes" and rng1.get("plain_vectorised") == "yes")
    m = cells(out, "rerun_margins")
    check("the margins: novec 48 against 47, the difference and the larger over the smaller, by the row read",
          m.get("RNG-4.47_scalar", {}) == {"unit": "cycles/value", "measured": "48", "bar": "47", "side": "missed", "gap": "1",
                                           "times": "1.021", "row": "simd-math-inverse-normal-novec.cycles",
                                           "file": r.get("simd-math-inverse-normal-novec", {}).get("file")})  # fmt: skip
    row = m.get("MC-4.scalar", {})
    check("MC-4 as a rate against its bar, more is better: 4096 paths over 1.01 ms, 4.055 million a second, missed",
          (row.get("measured"), row.get("bar"), row.get("side"), row.get("times"), row.get("row"))
          == ("4.055", "18.2", "missed", "4.488", "simd-european.scalar.time"))  # fmt: skip
    row, mean = m.get("RNG-2.ns_per_64_bits", {}), float(r.get("simd-math.xoshiro256pp-scalar", {}).get("mean", 0))
    check("RNG-2 in ns an output, the unit of its bar: the mean time over the 512 outputs a call",
          row.get("bar") == "0.58" and row.get("measured") == f"{mean / 512:.4g}")
    clock = cells(out, "rerun_clocks").get("simd-math-exp-lanes-1", {})
    check("the clocks: cycles over the measured calls' time, in both files",
          (clock.get("published"), clock.get("new")) == ("1.024", "1.024") and "simd-math-exp-novec" not in cells(out, "rerun_clocks"))
    s = cells(out, "rerun_simd1")
    exp = s.get("exp", {})
    check("SIMD-1 exp: means of the unfiltered file, novec / lanes-4 and plain / lanes-4 (plain vectorised)",
          exp.get("over_novec") == "3.173" and exp.get("over_plain") == "1.923" and exp.get("over_lanes_1") == "0.9808")
    check("SIMD-1 inverse normal: no ratio over plain, plain not vectorised",
          s.get("inverse-normal", {}).get("over_plain") == "not-vectorised")
    check("SIMD-1 normal CDF names the unsteady row it reads", s.get("normal-cdf", {}).get("unsteady") == "lanes-1")
    check("the summary's header counts every input",
          f"inputs: {32 + 20 + 1 + 1 + 1 + 1} files" in out and "run_commit: " + RUN_COMMIT in out
          and f"cxx_flags_vectorisers_off: {FLAGS['linux-zen1']}{OFF}\n" in out)  # fmt: skip
    groups = cells(out, "rerun_group_outcomes")
    check("linux-zen1: the outcomes in two groups apart, blind 5 predictions (4 met, RNG-1 missed), not blind 8",
          set(groups) == {"blind", "not-blind"}
          and groups["blind"] == {"predictions": "5", "met": "4", "missed": "1", "other": "0"}
          and groups["not-blind"].get("predictions") == "8")  # fmt: skip
    check("no line gives one total of the two groups", not re.search(r"^row (total|all)\b", out, re.MULTILINE))
    by = cells(out, "rerun_prediction_groups")
    check("each prediction with its group: the second build's rows blind, RNG-1 blind on linux-zen1",
          by.get("lin-voff-asian252", {}).get("group") == "blind" and by.get("lin-rng1", {}).get("group") == "blind"
          and by.get("lin-rng4", {}).get("group") == "not-blind" and "mac-rng1" not in by)  # fmt: skip
    rng1 = cells(out, "rerun_verdicts").get("RNG-1", {})
    check("RNG-1's line: philox-novec's generator inlined, its one straight-line site, plain's none",
          (rng1.get("novec_inlined"), rng1.get("novec_out_of_line"), rng1.get("novec_straight_line_sites"),
           rng1.get("plain_straight_line_sites")) == ("yes", "none", "1", "0"))  # fmt: skip
    if reader:
        path = scratch / "linux-summary.txt"
        path.write_text(out, encoding="utf-8")
        read = subprocess.run([reader, str(path), "report_rerun_verdicts", "RNG-4", "novec"],
                              capture_output=True, text=True, check=False)  # fmt: skip
        check("the results area's report reader reads RNG-4's novec figure", read.returncode == 0 and read.stdout == "48\n")


def mac(scratch):
    root = fixture(scratch / "mac", "mac-m4max")
    code, out, err = run(root, "mac-m4max")
    check("mac-m4max: a complete run gives a summary", code == 0)
    if code != 0:
        print(err)
    u = cells(out, "rerun_unchanged")
    row = u.get("simd-math-exp-lanes-2.cycles", {})
    check("exp-lanes-2: no published per-kernel file, no band",
          row.get("result") == "no_published" and row.get("band") == "none")
    check("exp-lanes-2's time is compared in the unfiltered file",
          u.get("simd-math.exp-lanes-2.time", {}).get("result") == "inside")
    p = cells(out, "rerun_forms_predicted")
    check("exp indirect reproduces the published scalar row within 3%: met",
          p.get("exp-indirect-vs-published", {}).get("result") == "met")
    check("inverse normal indirect 28 against published 25.3: missed",
          p.get("inverse-normal-indirect-vs-published", {}).get("result") == "missed")
    check("log has no published scalar row: no prediction", "log-indirect-vs-published" not in p)
    check("exp novec below indirect beyond the band: met", p.get("exp-novec-below-indirect", {}).get("result") == "met")
    check("log novec 30 against indirect 30.5, inside the band: missed",
          p.get("log-novec-below-indirect", {}).get("result") == "missed")
    check("exp plain (vectorised) below novec: met", p.get("exp-plain-below-novec", {}).get("result") == "met")
    row = p.get("normal-cdf-plain-equals-novec", {})
    check("normal CDF plain 70 equals novec 72 within 3%: met", row.get("result") == "met" and row.get("band") == "0.03")
    row = p.get("normal-cdf-novec-and-indirect", {})
    check("normal CDF novec against indirect: both figures, no prediction",
          row.get("result") == "not-predicted" and row.get("a") == "72" and row.get("b") == "73")
    check("Philox on mac-m4max, plain not vectorised: plain 1.375 equals novec 1.4 within the band, met",
          p.get("philox-plain-equals-novec", {}).get("result") == "met")
    check("no seen table on mac-m4max", not cells(out, "rerun_forms_seen"))
    v = cells(out, "rerun_verdicts").get("RNG-4", {})
    check("RNG-4 on mac-m4max: novec 25 met, no straddle", v.get("verdict") == "met" and v.get("straddle") == "no")
    groups = cells(out, "rerun_group_outcomes")
    check("mac-m4max: blind 6 predictions, not blind 5, RNG-1 not blind here",
          groups.get("blind", {}).get("predictions") == "6" and groups.get("not-blind", {}).get("predictions") == "5"
          and cells(out, "rerun_prediction_groups").get("mac-rng1", {}).get("group") == "not-blind")  # fmt: skip
    off = cells(out, "rerun_vectorisers_off")
    check("mac-m4max european: equal, met", off.get("simd-european", {}).get("result") == "met")
    row = off.get("simd-asian252", {})
    check("mac-m4max asian252: 5% slower against equal, beyond the 3% band: missed",
          (row.get("difference"), row.get("predicted"), row.get("result"), row.get("size")) == ("0.05", "equal", "missed", "none"))
    row = off.get("simd-barrier-onestep", {})
    check("mac-m4max barrier: no prediction, both figures and the difference printed",
          (row.get("predicted"), row.get("result"), row.get("difference")) == ("none", "no-prediction", "-0.1"))

    record(root / "run" / "records", "mac-m4max", philox_novec_inlined="no")
    code, out, _ = run(root, "mac-m4max")
    p = cells(out, "rerun_forms_predicted")
    check("Philox on mac-m4max with the generator out of line in philox-novec: no prediction",
          code == 0 and "philox-plain-equals-novec" not in p
          and p.get("philox-plain-and-novec", {}).get("result") == "not-predicted")  # fmt: skip
    v = cells(out, "rerun_verdicts").get("RNG-1", {})
    check("RNG-1's line says the generator was not inlined into philox-novec",
          v.get("novec_inlined") == "no" and v.get("novec_out_of_line") == "aadp::Philox4x32_10")


def variants(scratch):
    root = fixture(scratch / "withdrawn", "linux-zen1",
                   withdrawn={"simd-math-inverse-normal-novec": "cpu5-busy-0.031", "simd-math-exp-lanes-4": "exit-9"})
    code, out, err = run(root, "linux-zen1")
    check("withdrawn steps: a summary", code == 0)
    if code != 0:
        print(err)
    r = cells(out, "rerun_rows").get("simd-math-inverse-normal-novec", {})
    check("a withdrawn step's row says withdrawn with its reason",
          r.get("published") == "withdrawn" and r.get("reason") == "cpu5-busy-0.031")
    check("a withdrawn step's row is not judged against its band",
          cells(out, "rerun_unchanged").get("simd-math-exp-lanes-4.cycles", {}).get("result") == "withdrawn")
    row = cells(out, "rerun_margins").get("RNG-4.47_scalar", {})
    check("a withdrawn step's margin gives no figure and no side",
          (row.get("measured"), row.get("side"), row.get("gap"), row.get("bar")) == ("none", "none", "none", "47"))
    v = cells(out, "rerun_verdicts").get("RNG-4", {})
    check("RNG-4 needs the withdrawn novec step: not judged", v.get("verdict") == "not-judged-withdrawn")

    root = fixture(scratch / "otherbinary", "linux-zen1", skip_record=True)
    code, out, err = run(root, "linux-zen1")
    check("only a record of another binary: a summary", code == 0)
    status = cells(out, "rerun_record_status").get("record", {})
    check("a record of another binary is not used", status.get("status") == "none")
    check("no record: novec rows not published",
          cells(out, "rerun_rows").get("simd-math-exp-novec", {}).get("published") == "not-published-no-record")
    check("no record: RNG-4 not judged", cells(out, "rerun_verdicts").get("RNG-4", {}).get("verdict") == "not-judged-no-record")
    check("no record: SIMD-1's ratio over novec not judged",
          cells(out, "rerun_simd1").get("exp", {}).get("over_novec") == "not-judged-no-record")

    for name, options, reason in (
            ("nounit", {}, "no-record"),
            ("unitloop", {"loops": [("aadp::pricer::Price", "runner.hpp:103", 2)]}, "record-shows-a-vectorised-loop"),
            ("unitslp", {"sites": [("aadp::pricer::NormalCdf", "exp.hpp:99")]}, "record-shows-straight-line-packing")):  # fmt: skip
        root = fixture(scratch / name, "linux-zen1", skip_unit=True)
        if options:
            unit_record(root / "run" / "records", "linux-zen1", **options)
        code, out, err = run(root, "linux-zen1")
        rows = cells(out, "rerun_rows").get("simd-european-scalar-vectorisers-off", {})
        off = cells(out, "rerun_vectorisers_off").get("simd-asian252", {})
        p1 = cells(out, "rerun_simd1_pricing").get("simd-asian252", {})
        check(f"second record {reason}: its rows not published, their comparisons and ratio not judged, the as-built ratio given",
              code == 0 and (rows.get("published"), rows.get("reason")) == ("not-published", reason)
              and (off.get("result"), off.get("reason")) == ("not-judged", reason)
              and (p1.get("over_scalar_vectorisers_off"), p1.get("over_scalar_as_built"), p1.get("reason"))
              == ("not-judged", "1", reason))  # fmt: skip
        if code != 0:
            print(err)
    SECOND_NEW["linux-zen1"]["simd-barrier-onestep"] = 0.9
    root = fixture(scratch / "faster", "linux-zen1")
    SECOND_NEW["linux-zen1"]["simd-barrier-onestep"] = 1.25
    code, out, _ = run(root, "linux-zen1")
    row = cells(out, "rerun_vectorisers_off").get("simd-barrier-onestep", {})
    check("linux-zen1 barrier 10% faster with the vectorisers off, slower predicted: missed, below the expected size",
          code == 0 and (row.get("result"), row.get("size")) == ("missed", "outside-below"))
    root = fixture(scratch / "novec", "linux-zen1")
    record(root / "run" / "records", "linux-zen1", novec_vectorised=("log-novec",))
    code, out, _ = run(root, "linux-zen1")
    status = cells(out, "rerun_record_status").get("record", {})
    check("a record that says a novec loop is vectorised is refused, with its consequences",
          code == 0 and status.get("status") == "refused" and status.get("reason") == "novec-vectorised:log"
          and cells(out, "rerun_verdicts").get("RNG-4", {}).get("verdict") == "not-judged-no-record")  # fmt: skip


def runner_form(scratch):
    """Step records as the linux-zen1 runner writes them: a step withdrawn after it wrote its file
    names that file (kept apart, not among the run's); a step never run to its end has none in its
    file, end, exit and CPU cells; a run stopped part-way records every later step not-run. The
    same unfinished rows, with no CPU cells, on mac-m4max."""
    reasons = {"simd-math-exp-plain": "cpu5-busy-0.0201", "simd-math-log-plain": "exit-9",
               "simd-math-philox-novec": "header-reportable", "simd-math-philox-lanes-1": "header-commit",
               "simd-math-xoshiro256pp-scalar": "header-cxx-flags", "simd-math-normal-cdf-lanes-1": "proc-stat-unreadable",
               "simd-math-normal-cdf-plain": "stamp-outside-step", "simd-math-log-lanes-1": "move-changed"}  # fmt: skip
    root = fixture(scratch / "runner-mixed", "linux-zen1", withdrawn=reasons)
    code, out, err = run(root, "linux-zen1")
    rows = cells(out, "rerun_rows")
    check("the runner's withdrawal reasons: a summary, each step's row withdrawn with its reason",
          code == 0 and all((rows.get(stem, {}).get("published"), rows.get(stem, {}).get("reason")) == ("withdrawn", why)
                            for stem, why in reasons.items()))  # fmt: skip
    if code != 0:
        print(err)
    for host in ("linux-zen1", "mac-m4max"):
        order = stems(host)
        cut = order.index("simd-math-philox-plain")
        stopped = {order[cut]: "cut-off"} | {stem: "not-run" for stem in order[cut + 1 :]}
        root = fixture(scratch / f"runner-stopped-{host}", host, withdrawn=stopped)
        code, out, err = run(root, host)
        rows = cells(out, "rerun_rows")
        off = cells(out, "rerun_vectorisers_off").get("simd-asian252", {})
        check(f"a run stopped part-way on {host}: a summary; the cut-off step and every later one withdrawn with "
              "their reasons, the second build's rows not judged",
              code == 0 and rows.get("simd-math-philox-plain", {}).get("reason") == "cut-off"
              and all(rows.get(stem, {}).get("reason") == "not-run" for stem in order[cut + 1 :])
              and off.get("result") == "not-judged-withdrawn")  # fmt: skip
        if code != 0:
            print(err)


# Two steps the first window withdrew, and the control: made up, as every record here.
OWED = {"simd-math-philox-plain": "cpu5-busy-0.031", "simd-math-xoshiro256pp-scalar": "cpu5-busy-0.022"}
CONTROL = "simd-math-philox-novec"
LATER = "20261205T10"
AGAIN = "20261205T14"
NOT_MEASURED = "difference-between-the-two-windows-not-measured"
DIFFERENT = {"windows": "different-windows:2026-12-02+2026-12-05", "windows_table": "rerun_windows"}
ONE = {"windows": "none", "windows_table": "none"}


def window(root, host, start, steps, control=CONTROL, control_reason=None, control_cycles=4.4, **options):
    """A later window's record and files: steps {stem: reason or None if it ran}, the control last."""
    records = root / "run" / "records"
    rows = [(stem, "named", reason) for stem, reason in steps.items()]
    rows += [(control, "control", control_reason)] if control else []
    later_record(records, host, rows, start, **options)
    for i, (stem, role, reason) in enumerate(rows):
        if reason is None and role == "named":
            new_file(root / "run", host, stem, f"{start}{i:02d}01Z")
        elif reason is None:
            variant = stem[len("simd-math-"):]
            kept = NEW[host][variant]
            NEW[host][variant] = control_cycles
            new_file(records, host, stem, f"{start}{i:02d}01Z")
            NEW[host][variant] = kept


def append(root, start, text):
    path = root / "run" / "records" / f"simd-rerun-steps-{start}0000Z.txt"
    path.write_text(path.read_text(encoding="utf-8") + text, encoding="utf-8")


def no_end_column(root):
    """Both records with the column `ended` named otherwise."""
    for path in (root / "run" / "records").glob("simd-rerun-steps-*.txt"):
        path.write_text(path.read_text(encoding="utf-8").replace("column ended ", "column finished "), encoding="utf-8")


def pick(row, *names):
    return tuple(row.get(name) for name in names)


def later_windows(scratch):
    """Steps withdrawn in the first window and run in a later one, with its control."""
    host = "linux-zen1"
    ran = dict.fromkeys(OWED)
    root = fixture(scratch / "later", host, withdrawn=OWED)
    code, before, _ = run(root, host)
    check("one record: no line says anything of windows", code == 0 and "window" not in before)
    # The first of two later windows of one date runs no step to its end; the second runs all three.
    window(root, host, LATER, dict.fromkeys(OWED, "exit-1"), control_reason="exit-1")
    code, none_ran, err = run(root, host)
    check("a later window that ran nothing: a summary", code == 0)
    if code != 0:
        print(err)
    check("a step takes its reason from the latest record that names it, though it withdrew it again",
          cells(none_ran, "rerun_rows").get("simd-math-philox-plain", {}).get("reason") == "exit-1")
    check("a verdict with one figure left says nothing of windows",
          pick(cells(none_ran, "rerun_verdicts").get("RNG-1", {}), *ONE) == ("none", "none"))
    w = cells(none_ran, "rerun_windows")
    check("a withdrawn control: no figure, and the difference between the windows is not measured",
          pick(w.get(f"{CONTROL}.20261205T100000Z", {}), "later_state", "first_mean", "later_mean", "later_cycles", "note")
          == ("exit-1", "none", "none", "none", NOT_MEASURED))  # fmt: skip
    window(root, host, AGAIN, ran)
    code, out, err = run(root, host)
    check("a later window that ran the steps: a summary", code == 0)
    if code != 0:
        print(err)
    r = cells(out, "rerun_rows")
    check("a step the later window ran is read from that window's file, the control's row from the first's",
          r.get("simd-math-philox-plain", {}).get("file") == f"simd-math-philox-plain-{AGAIN}0001Z.txt"
          and pick(r.get(CONTROL, {}), "file", "cycles") == (f"{CONTROL}-{step_stamp(stems(host).index(CONTROL), 1)}.txt", "4"))
    v = cells(out, "rerun_verdicts")
    check("RNG-1 is judged as written on the first window's novec 4, and says its rows are of different windows",
          pick(v.get("RNG-1", {}), "novec", "plain", "verdict", *DIFFERENT) == ("4", "1.2", "missed", *DIFFERENT.values()))
    check("RNG-4 reads one window and says nothing", pick(v.get("RNG-4", {}), *ONE) == ("none", "none"))
    p = cells(out, "rerun_forms_predicted").get("philox-novec-above-plain", {})
    check("the prediction of philox-novec against philox-plain: met as written, of different windows",
          pick(p, "a", "b", "result", *DIFFERENT) == ("4", "1.2", "met", *DIFFERENT.values()))
    groups = cells(out, "rerun_prediction_groups")
    check("the lines that count those outcomes say so too, and no other",
          {k for k, row in groups.items() if pick(row, *DIFFERENT) == tuple(DIFFERENT.values())}
          == {"lin-philox-novec-above-plain", "lin-rng1"}
          and {k: row.get("windows") for k, row in cells(out, "rerun_group_outcomes").items()}
          == {"blind": DIFFERENT["windows"], "not-blind": "none"})  # fmt: skip
    w = cells(out, "rerun_windows")
    check("the table of the windows: a line a step taken from a later record and a line a control",
          set(w) == {*OWED, f"{CONTROL}.20261205T100000Z", f"{CONTROL}.20261205T140000Z"})
    check("a step's line gives both dates and the record it is taken from, and no figure",
          pick(w.get("simd-math-philox-plain", {}), "role", "first_window", "later_window", "later_record", "later_state",
               "later_mean") == ("step", "2026-12-02", "2026-12-05", f"simd-rerun-steps-{AGAIN}0000Z.txt", "ran", "none"))  # fmt: skip
    line = w.get(f"{CONTROL}.20261205T140000Z", {})
    check("the control's line gives its figures of both windows, each from its own file",
          pick(line, "first_file", "first_mean", "first_cv", "first_cycles")
          == (r.get(CONTROL, {}).get("file"), "4e+03", "0.002", "4")
          and pick(line, "later_file", "later_mean", "later_cv", "later_cycles", "cycles_unit")
          == (f"{CONTROL}-{AGAIN}0201Z.txt", "4.4e+03", "0.002", "4.4", "cycles/byte"))  # fmt: skip
    check("nothing is computed from the control's two figures",
          set(line) == {"role", "first_window", "later_window", "later_record", "later_state", "cycles_unit", "note"}
          | {f"{a}_{b}" for a in ("first", "later") for b in ("file", "mean", "cv", "cycles")}
          and line.get("note") == "nothing-computed-from-the-two")  # fmt: skip
    root2 = fixture(scratch / "later-control", host, withdrawn=OWED)
    window(root2, host, LATER, dict.fromkeys(OWED, "exit-1"), control_reason="exit-1")
    window(root2, host, AGAIN, ran, control_cycles=9.9)
    _, other, _ = run(root2, host)
    changed = [a for a, b in zip(out.split("\n"), other.split("\n"), strict=True) if a != b]
    check("another figure of the control changes its own line and the digest of the inputs, and nothing else",
          len(changed) == 2 and changed[0].startswith("inputs_sha256: ") and changed[1].startswith(f"row {CONTROL}.20261205T140000Z "))
    check("the later records and the control's file are inputs", "inputs: 59 files" in out)

    root = fixture(scratch / "later-none", host, withdrawn=OWED)
    window(root, host, LATER, {"simd-math-philox-plain": None}, control=None)
    code, out, _ = run(root, host)
    check("a later window of one step and no control: the other step stays withdrawn, the difference not measured",
          code == 0
          and cells(out, "rerun_rows").get("simd-math-xoshiro256pp-scalar", {}).get("reason") == OWED["simd-math-xoshiro256pp-scalar"]
          and cells(out, "rerun_windows").get("no-control.20261205T100000Z", {}).get("note") == NOT_MEASURED)  # fmt: skip

    off = "simd-asian252-scalar-vectorisers-off"
    root = fixture(scratch / "later-off", host, withdrawn={off: "exit-9"})
    window(root, host, LATER, {off: None})
    code, out, _ = run(root, host)
    check("a pricing workload's two builds of different windows: its comparison and its ratio say so, and no other's",
          code == 0 and all({k: row.get("windows") for k, row in cells(out, table).items()}
                            == {"simd-european": "none", "simd-asian252": DIFFERENT["windows"], "simd-barrier-onestep": "none"}
                            for table in ("rerun_vectorisers_off", "rerun_simd1_pricing")))  # fmt: skip

    for end in (None, "none"):
        root = fixture(scratch / "later-cut-off", host, withdrawn=OWED)
        window(root, host, LATER, {"simd-math-philox-plain": None, "simd-math-xoshiro256pp-scalar": "cut-off"},
               control_reason="not-run", header={"ended_at": end})  # fmt: skip
        window(root, host, AGAIN, {"simd-math-xoshiro256pp-scalar": None})
        code, out, err = run(root, host)
        if code != 0:
            print(err)
        r = cells(out, "rerun_rows")
        check(f"a cut-off window whose record gives {'no end' if end is None else 'an end of none'}: its step that ran stands, "
              "the one cut off waits for the next window",
              code == 0 and r.get("simd-math-philox-plain", {}).get("file") == f"simd-math-philox-plain-{LATER}0001Z.txt"
              and r.get("simd-math-xoshiro256pp-scalar", {}).get("file") == f"simd-math-xoshiro256pp-scalar-{AGAIN}0001Z.txt")  # fmt: skip
    one_line = {f"{k}_{w}": None for k in ("kernel", "libc6", "microcode") for w in ("start", "end")}
    for what, value in (("both values", "6.12.1+deb13-amd64 6.12.2+deb13-amd64"), ("each named", "start 2.41-12+deb13u6, end 2.41-12+deb13u6")):
        root = fixture(scratch / "later-one-line", host, withdrawn=OWED)
        window(root, host, LATER, ran, header={**one_line, **dict.fromkeys(("kernel", "libc6", "microcode"), value)})
        check(f"a record that gives the host's software on one line each, {what}: a summary", run(root, host)[0] == 0)

    # The night's hold ended at 10:00:20Z: a step that ended after it is withdrawn, and the runner ended later.
    root = fixture(scratch / "later-mac-hold", "mac-m4max", withdrawn={"simd-math-exp-novec": "browser-busy"})
    window(root, "mac-m4max", LATER, {"simd-math-exp-novec": "ended-after-the-hold"}, control=None, header={"hold_ends_at": "2026-12-05T10:00:20Z"})
    check("mac-m4max: a step that ended after the hold and before the runner did is withdrawn, not its record refused",
          cells(run(root, "mac-m4max")[1], "rerun_rows").get("simd-math-exp-novec", {}).get("reason") == "ended-after-the-hold")  # fmt: skip

    root = fixture(scratch / "later-mac", "mac-m4max", withdrawn={"simd-math-exp-novec": "browser-busy"})
    window(root, "mac-m4max", LATER, {"simd-math-exp-novec": None}, control_cycles=1.5)
    code, out, _ = run(root, "mac-m4max")
    p = cells(out, "rerun_forms_predicted")
    check("mac-m4max: a later window's record with no CPU cells; the predictions that read its step say so",
          code == 0 and {k for k, row in p.items() if row.get("windows") != "none"}
          == {"exp-novec-below-indirect", "exp-plain-below-novec"})  # fmt: skip


def several_windows(scratch):
    """A run whose owed steps came from two later windows: each line, and each line that counts lines,
    gives the date of every window it reads, two of one date both given."""
    host = "linux-zen1"
    off = "simd-asian252-scalar-vectorisers-off"
    plain = "simd-math-philox-plain"
    first, fifth, sixth = "2026-12-02", "2026-12-05", "2026-12-06"
    for name, last, dates in (("two dates", "20261206T10", (first, fifth, sixth)), ("one date", AGAIN, (first, fifth, fifth))):
        root = fixture(scratch / ("several-" + name.replace(" ", "-")), host, withdrawn={plain: "cpu5-busy", off: "exit-9"})
        window(root, host, LATER, {plain: None})
        window(root, host, last, {off: None})
        code, out, err = run(root, host)
        if code != 0:
            print(err)
        said = {(table, k): row.get("windows", "").partition(":")[2] for table in
                ("rerun_verdicts", "rerun_vectorisers_off", "rerun_prediction_groups", "rerun_group_outcomes")
                for k, row in cells(out, table).items()}  # fmt: skip
        early, late, every = f"{first}+{fifth}", f"{first}+{dates[2]}", "+".join(dates)
        check(f"two later windows of {name}: a prediction's line gives the windows its own lines read",
              said.get(("rerun_prediction_groups", "lin-rng1")) == said.get(("rerun_verdicts", "RNG-1")) == early
              and said.get(("rerun_prediction_groups", "lin-voff-asian252"))
              == said.get(("rerun_vectorisers_off", "simd-asian252")) == late)  # fmt: skip
        check(f"two later windows of {name}: a group's line gives every window its lines read, each once",
              said.get(("rerun_group_outcomes", "blind")) == every)
    both = {"simd-asian252": "exit-1", off: "exit-9"}
    root = fixture(scratch / "several-later", host, withdrawn=both)
    window(root, host, LATER, {"simd-asian252": None})
    window(root, host, AGAIN, {off: None})
    code, out, _ = run(root, host)
    said = [cells(out, table).get(k, {}).get("windows") for table, k in
            (("rerun_vectorisers_off", "simd-asian252"), ("rerun_prediction_groups", "lin-voff-asian252"),
             ("rerun_group_outcomes", "blind"))]  # fmt: skip
    check("a line that reads two later windows of one date reads the same in the lines that count it",
          code == 0 and said == [f"different-windows:{fifth}+{fifth}"] * 3)


def later_refusals(scratch):
    """Each record of a later window that the entry's rules refuse, and each file out of its place."""
    host = "linux-zen1"
    ran = dict.fromkeys(OWED)

    def no(name, mutate, words, withdrawn=None):
        root = fixture(scratch / ("later-" + re.sub(r"[^a-z0-9]+", "-", name)), host, withdrawn=withdrawn or OWED)
        mutate(root)
        code, _, err = run(root, host)
        check(f"refused, later window: {name}", code == 2 and words in err)
        if code != 2 or words not in err:
            print(f"  exit {code}: {err.strip()}")

    def rows(*named, **options):
        return lambda root: later_record(root / "run" / "records", host, list(named), LATER + "00Z", **options)

    plain, scalar = ((stem, "named", None) for stem in OWED)
    control = (CONTROL, "control", None)
    no("a step the first record gives as ran", rows(("simd-math-exp-novec", "named", None), control),
       "names simd-math-exp-novec, which simd-rerun-steps-20261202T100000Z.txt gives as ran")  # fmt: skip

    def twice(root):
        window(root, host, LATER, ran)
        later_record(root / "run" / "records", host, [("simd-math-philox-plain", "named", "exit-1")], AGAIN + "00Z")

    no("a step an earlier later window ran", twice, f"names simd-math-philox-plain, which simd-rerun-steps-{LATER}0000Z.txt gives as ran")
    no("a step that is not the run's", rows(("simd-math-exp-scalar", "named", "exit-1")), "simd-math-exp-scalar is not a step of the run")
    no("a control the first record gives as withdrawn", rows(plain, control),
       f"its control {CONTROL} is no step simd-rerun-steps-20261202T100000Z.txt gives as ran",
       withdrawn={**OWED, CONTROL: "exit-1"})  # fmt: skip
    no("a control that is not the one registered", rows(plain, ("simd-math-exp-novec", "control", None)),
       f"its control is simd-math-exp-novec, not {CONTROL}, the one registered")  # fmt: skip
    for word in ("kernel", "libc6", "microcode"):
        gone = {f"{word}_start": None, f"{word}_end": None}
        for what, header in (
            ("no {} at its end", {f"{word}_end": None}),
            ("no {} at its start", {f"{word}_start": ""}),
            ("no {} at all", gone),
            ("another line of the {} for its end", {f"{word}_end": None, f"{word}_config": "made-up-1"}),
            ("a {} of none at its end", {f"{word}_end": "none"}),
            ("a {} unknown at its end", {f"{word}_end": "unknown"}),
            ("one line of the {} with one value", {**gone, word: "made-up-1"}),
            ("one line of the {} with no end value", {**gone, word: "start made-up-1, end none"}),
        ):  # fmt: skip
            no(what.format(word), rows(plain, control, header=header),
               f"its header does not give the {word} at its start and at its end")  # fmt: skip
    no("two controls", rows(plain, ("simd-math-exp-novec", "control", None), control), "roles named+control+control")
    no("a control before a step", rows(control, plain), "roles control+named")
    no("a role that is neither", rows((CONTROL, "again", None)), "roles again")
    no("a column that is not role", rows(plain, columns="kind"), "its columns are not those of")
    no("a count of steps not its own", rows(plain, scalar, control, header={"steps": 32}), "steps 32, and it names 3")
    no("another first binary", rows(plain, header=dict.fromkeys(("binary_sha256_before", "binary_sha256_after"), OLD_BINARY)),
       f"binary_sha256_before {OLD_BINARY}, not the {BINARY}")  # fmt: skip
    no("another second binary",
       rows(plain, header=dict.fromkeys(("second_binary_sha256_before", "second_binary_sha256_after"), OLD_BINARY)),
       f"second_binary_sha256_before {OLD_BINARY}, not the {SECOND_BINARY}")  # fmt: skip
    no("a kind of record that is neither", rows(plain, header={"record": "simd-rerun-steps-named 2"}), "not a step record")
    no("a start before the first window's", rows(plain, header={"started_at": "2026-12-01T10:00:00Z"}), "not after")
    no("no start", rows(plain, header={"started_at": "today"}), "started_at today, not a UTC time")
    no("an end that is no time", rows(plain, header={"ended_at": "later"}), "ended_at later, not a UTC time")
    for what, header in (("no end", {"ended_at": None}), ("its end", {})):
        no(f"a start on no day of the calendar, and {what}", rows(plain, header={"started_at": "2026-13-45T10:00:00Z", **header}),
           "started_at 2026-13-45T10:00:00Z, not a UTC time")  # fmt: skip
    no("no end, and steps of another day", rows(plain, control, header={"started_at": "2026-12-03T10:00:00Z", "ended_at": None}),
       "started 20261205T100000Z, not within its window, 2026-12-03T10:00:00Z to 2026-12-04T10:00:00Z")  # fmt: skip
    no("no end, and steps before its start", rows(plain, control, header={"started_at": "2026-12-05T10:20:00Z", "ended_at": None}),
       "started 20261205T100000Z, not within its window")  # fmt: skip

    no("no end, and a start on the calendar's last day",
       rows(plain, control, header={"started_at": "9999-12-31T10:00:00Z", "ended_at": None}),
       "started_at 9999-12-31T10:00:00Z with no ended_at: the calendar has no day after it")  # fmt: skip

    def after_no_end(root):
        window(root, host, LATER, {"simd-math-philox-plain": None}, header={"ended_at": None})
        window(root, host, AGAIN, {"simd-math-xoshiro256pp-scalar": None}, header={"started_at": "2026-12-05T10:01:30Z"})

    no("a window that starts before the last step of one with no end", after_no_end,
       f"started at 2026-12-05T10:01:30Z, not after simd-rerun-steps-{LATER}0000Z.txt, which ended at 2026-12-05T10:01:50Z")  # fmt: skip
    no("a start before the first window ended",
       lambda root: later_record(root / "run" / "records", host, [plain, control], "20261202T1200Z",
                                 header={"started_at": "2026-12-02T10:30:00Z"}),
       "not after simd-rerun-steps-20261202T100000Z.txt, which ended at 2026-12-02T10:40:00Z")  # fmt: skip
    no("a start after its steps", rows(plain, control, header={"started_at": "2026-12-05T10:20:00Z"}),
       "simd-math-philox-plain: started 20261205T100000Z, not within its window, 2026-12-05T10:20:00Z to")  # fmt: skip
    no("a date that is not its steps'", rows(plain, control, header={"started_at": "2026-12-20T10:00:00Z",
                                                                     "ended_at": "2026-12-20T10:30:00Z"}),
       "started 20261205T100000Z, not within its window, 2026-12-20T10:00:00Z to 2026-12-20T10:30:00Z")  # fmt: skip
    no("an end before its last step ended", rows(plain, control, header={"ended_at": "2026-12-05T10:01:30Z"}),
       f"{CONTROL}: ended 20261205T100150Z, not within its window")  # fmt: skip

    def overlapping(root):
        window(root, host, LATER, {"simd-math-philox-plain": None}, header={"ended_at": "2026-12-05T14:30:00Z"})
        window(root, host, AGAIN, {"simd-math-xoshiro256pp-scalar": None})

    no("a later window that starts before the one before it ended", overlapping,
       f"started at 2026-12-05T14:00:00Z, not after simd-rerun-steps-{LATER}0000Z.txt, which ended at")  # fmt: skip
    no("a step that ran with cpu5 more than 2% busy", lambda root: window(root, host, LATER, ran,
                                                                         busy={"simd-math-philox-plain": 0.0201}),
       "simd-math-philox-plain: cpu5 busy 0.0201, yet it ran")  # fmt: skip
    no("a control that ran with cpu5 more than 2% busy", lambda root: window(root, host, LATER, ran, busy={CONTROL: 0.03}),
       f"{CONTROL}: cpu5 busy 0.03, yet it ran")  # fmt: skip

    def cut(mark, keep):
        def mutate(root):
            window(root, host, LATER, ran)
            path = root / "run" / "records" / f"simd-rerun-steps-{LATER}0000Z.txt"
            text = path.read_text(encoding="utf-8")
            path.write_text(text[: text.rindex(mark) + keep], encoding="utf-8")
        return mutate

    no("a record cut in the middle of a row", cut(f"row {CONTROL} ", 60), "cut short: its last line does not end")
    no("a record cut in its last cell", cut(" control\n", 8), "cut short: its last line does not end")
    no("a record with a row cut", lambda root: (cut(f"row {CONTROL} ", 60)(root), append(root, LATER, "\n")),
       f"report_simd_rerun_steps: row {CONTROL} has 1 cells, not 15")  # fmt: skip
    no("a record with no column of its steps' ends", lambda root: (window(root, host, LATER, ran), no_end_column(root)),
       "no ended")  # fmt: skip
    no("a record of another commit", rows(plain, control, header={"commit": PUBLISHED_COMMIT}),
       f"a step record of commit {PUBLISHED_COMMIT}, not the run's {RUN_COMMIT}")  # fmt: skip
    for name in ("simd-rerun-steps-again.txt", "steps-20261205T100000Z.txt"):
        no(f"a record in the misnamed file {name}",
           lambda root, name=name: rows(plain, control)(root).rename(root / "run" / "records" / name),
           f"{name}: a step record, and its file is not named simd-rerun-steps-<stamp>.txt")  # fmt: skip
    no("a file named as a step record that is none",
       lambda root: (root / "run" / "records" / f"simd-rerun-steps-{LATER}0000Z.txt").write_text("cut", encoding="utf-8"),
       "not a step record")  # fmt: skip

    def second_first(root):
        window(root, host, LATER, ran)
        step_record(root / "run" / "records", host, OWED, name="simd-rerun-steps-20261206T100000Z.txt")

    no("a second record of the 32 steps beside it", second_first, "2 step records of the run's commit")
    no("no record of the 32 steps", lambda root: (window(root, host, LATER, ran),
                                                  (root / "run" / "records" / "simd-rerun-steps-20261202T100000Z.txt").unlink()),
       "0 step records of the run's commit")  # fmt: skip

    def restamped(root):
        window(root, host, LATER, ran)
        path = root / "run" / f"simd-math-philox-plain-{LATER}0001Z.txt"
        path.rename(path.with_name(f"simd-math-philox-plain-{LATER}0101Z.txt"))
        record_path = root / "run" / "records" / f"simd-rerun-steps-{LATER}0000Z.txt"
        text = record_path.read_text(encoding="utf-8")
        record_path.write_text(text.replace(path.name, f"simd-math-philox-plain-{LATER}0101Z.txt"), encoding="utf-8")

    no("a file stamped outside its step in the later record", restamped, "is not within its step")

    def first_file(root):
        window(root, host, LATER, dict.fromkeys(OWED, "exit-1"))
        new_file(root / "run", host, "simd-math-philox-plain", step_stamp(stems(host).index("simd-math-philox-plain"), 1))

    no("the file of a step its latest record withdrew", first_file, "simd-math-philox-plain: the step was withdrawn but its file")

    def among(root):
        window(root, host, LATER, ran)
        name = f"{CONTROL}-{LATER}0201Z.txt"
        (root / "run" / "records" / name).rename(root / "run" / name)

    no("the control's file among the run's", among, f"{CONTROL}: two files")

    def lost(root):
        window(root, host, LATER, ran)
        (root / "run" / "records" / f"{CONTROL}-{LATER}0201Z.txt").unlink()

    no("the control's file missing", lost, f"{CONTROL}-{LATER}0201Z.txt: the control ran but its file is not in records/")

    def kept(root):
        window(root, host, LATER, ran)
        new_file(root / "run" / "records", host, "simd-math-philox-plain", "20261202T102501Z")

    no("another step's file in records/", kept, "records/simd-math-philox-plain-20261202T102501Z.txt: a file of a step, and no later")

    def flags(root):
        window(root, host, LATER, ran)
        path = root / "run" / "records" / f"{CONTROL}-{LATER}0201Z.txt"
        path.write_text(path.read_text(encoding="utf-8").replace(" -maes", ""), encoding="utf-8")

    no("a control's file of other flags", flags, "not the first build's -ffp-contract=off")

    def control_line(old, new):
        def mutate(root):
            window(root, host, LATER, ran)
            path = root / "run" / "records" / f"{CONTROL}-{LATER}0201Z.txt"
            text = path.read_text(encoding="utf-8")
            path.write_text(text.replace(old, new), encoding="utf-8")
            check(f"the control's file has {old}", old in text)
        return mutate

    name = f"{CONTROL}-{LATER}0201Z.txt"
    for what, old, new, words in (
        ("of another commit", f"commit: {RUN_COMMIT}", f"commit: {PUBLISHED_COMMIT}", f"commit {PUBLISHED_COMMIT}, not"),
        ("of another host", f"host_label: {host}", "host_label: mac-m4max", "host_label mac-m4max, not"),
        ("not reportable", "reportable: yes", "reportable: no", "not reportable"),
        ("of fewer repetitions", "repetitions: 5", "repetitions: 4", "repetitions 4, not 5"),
        ("whose bits failed", "check philox-novec-bits: pass", "check philox-novec-bits: fail", "check philox-novec-bits: fail"),
        ("of another compiler", "compiler_version: 23.1.4", "compiler_version: 23.1.3", "compiler_version 23.1.3, not"),
        ("of another row", "simd-math.philox-novec/", "simd-math.philox-plain/", "times ['philox-plain'], not philox-novec alone"),
    ):  # fmt: skip
        no(f"a control's file {what}", control_line(old, new), f"{name}: {words}")


def refused(scratch, name, mutate, words, host="linux-zen1"):
    root = fixture(scratch / re.sub(r"[^a-z0-9]+", "-", name), host)
    mutate(root)
    code, _, err = run(root, host)
    check(f"refused: {name}", code == 2 and words in err)
    if code != 2 or words not in err:
        print(f"  exit {code}: {err.strip()}")


def first(root, stem):
    """The run's file of a stem (the run's stamps are of 2026-12-02; 8bb2116's of November)."""
    return next((root / "run").glob(f"{stem}-20261202T*.txt"))


def refusals(scratch):
    def stray(root):
        text = first(root, "simd-math-exp-novec").read_text(encoding="utf-8")
        (root / "run" / "simd-math-exp-scalar-20261202T103500Z.txt").write_text(text, encoding="utf-8")

    refused(scratch, "a stray file of the run's commit", stray, "not a step of the run")

    def two_commits(root):
        path = first(root, "simd-math-log-plain")
        path.write_text(path.read_text(encoding="utf-8").replace(RUN_COMMIT, OTHER_COMMIT), encoding="utf-8")

    refused(scratch, "two commits", two_commits, "two commits")

    refused(scratch, "a ran step's file missing", lambda root: first(root, "simd-math-log-plain").unlink(),
            "simd-math-log-plain: the step ran but its file")  # fmt: skip

    def failed_check(root):
        path = first(root, "simd-math")
        path.write_text(path.read_text(encoding="utf-8").replace("check exp-novec-bits: pass", "check exp-novec-bits: FAILED"),
                        encoding="utf-8")  # fmt: skip

    refused(scratch, "a failed check", failed_check, "check exp-novec-bits: FAILED")

    def no_bits(root):
        path = first(root, "simd-math-exp-plain")
        path.write_text(path.read_text(encoding="utf-8").replace("check log-plain-bits: pass, 1024 values\n", ""),
                        encoding="utf-8")  # fmt: skip

    refused(scratch, "a plain bit check missing", no_bits, "no check log-plain-bits")

    def batches(root):
        path = first(root, "simd-asian252")
        path.write_text(path.read_text(encoding="utf-8").replace("batches_per_repetition: 5", "batches_per_repetition: 10"),
                        encoding="utf-8")  # fmt: skip

    refused(scratch, "batches not the entry's", batches, "batches_per_repetition 10, not 5")

    def pricing_row(root):
        path = first(root, "simd-barrier-onestep")
        path.write_text(path.read_text(encoding="utf-8").replace("simd-barrier-onestep.lanes-2/", "simd-barrier-onestep.lanes-3/"),
                        encoding="utf-8")  # fmt: skip

    refused(scratch, "a pricing row missing", pricing_row, "its rows are not the published file's")

    def host(root):
        path = first(root, "simd-math-exp-novec")
        path.write_text(path.read_text(encoding="utf-8").replace("host_label: linux-zen1", "host_label: mac-m4max"),
                        encoding="utf-8")  # fmt: skip

    refused(scratch, "another host's file", host, "host_label mac-m4max")

    def unreportable(root):
        path = first(root, "simd-math-log-novec")
        path.write_text(path.read_text(encoding="utf-8").replace("reportable: yes", "reportable: no"), encoding="utf-8")

    refused(scratch, "a file not reportable", unreportable, "not reportable")

    refused(scratch, "the binary changed during the run",
            lambda root: step_record(root / "run" / "records", "linux-zen1", sha_after=OLD_BINARY),
            "the binary's sha256 changed")  # fmt: skip
    refused(scratch, "a step that ran with cpu5 busy",
            lambda root: step_record(root / "run" / "records", "linux-zen1", ran_busy={"simd-math-log-novec": 0.025}),
            "simd-math-log-novec: cpu5 busy 0.025")  # fmt: skip
    refused(scratch, "a file stamped outside its step",
            lambda root: step_record(root / "run" / "records", "linux-zen1", start_second=2), "not within its step")
    refused(scratch, "a second step record of the run's commit",
            lambda root: step_record(root / "run" / "records", "linux-zen1", name="simd-rerun-steps-20261203T100000Z.txt"),
            "2 step records")  # fmt: skip
    refused(scratch, "no step record",
            lambda root: next((root / "run" / "records").glob("simd-rerun-steps-*.txt")).unlink(), "0 step records")
    refused(scratch, "two records of the binary",
            lambda root: record(root / "run" / "records", "linux-zen1", name="simd-vectorisation-20261203T110000Z.txt"),
            "2 vectorisation records")  # fmt: skip

    def both(root):
        published_file(root / "run" / "replaced", "linux-zen1", "simd-european", 0)

    refused(scratch, "a published stem in replaced/ and at the top level", both, "simd-european: published in both")

    def withdrawn_present(root):
        step_record(root / "run" / "records", "linux-zen1", {"simd-math-exp-lanes-1": "exit-9"})

    refused(scratch, "a withdrawn step's file present", withdrawn_present, "withdrawn but its file")

    def edit(stem, old, new):
        def mutate(root):
            path = first(root, stem)
            text = path.read_text(encoding="utf-8")
            if old not in text:
                raise SystemExit(f"test fixture: {old!r} not in {path.name}")
            path.write_text(text.replace(old, new), encoding="utf-8")

        return mutate

    refused(scratch, "a second-build file whose cxx_flags lacks -fno-slp-vectorize",
            edit("simd-asian252-scalar-vectorisers-off", " -fno-slp-vectorize\n", "\n"),
            "cxx_flags is not the first build's followed by -fno-vectorize -fno-slp-vectorize")  # fmt: skip
    refused(scratch, "a second-build file with the first build's flags",
            edit("simd-european-scalar-vectorisers-off", OFF + "\n", "\n"), "cxx_flags is not the first build's followed by")
    refused(scratch, "a first-build file carrying the vectorisers-off flags",
            edit("simd-math-log-plain", "-DNDEBUG\n", "-DNDEBUG" + OFF + "\n"),
            "a step of the first build, but its cxx_flags has -fno-vectorize")  # fmt: skip
    refused(scratch, "a first-build file with other flags", edit("simd-math-log-plain", " -maes", ""),
            "not the first build's -ffp-contract=off")  # fmt: skip
    refused(scratch, "a second-build file of another compiler version",
            edit("simd-barrier-onestep-scalar-vectorisers-off", "compiler_version: 23.1.4", "compiler_version: 23.1.5"),
            "compiler_version 23.1.5, not the first build's 23.1.4")  # fmt: skip
    refused(scratch, "a second-build file timing another row",
            edit("simd-asian252-scalar-vectorisers-off", "simd-asian252.scalar/", "simd-asian252.lanes-1/"),
            "not simd-asian252.scalar alone")  # fmt: skip
    refused(scratch, "the second build's binary changed during its steps",
            lambda root: step_record(root / "run" / "records", "linux-zen1", second_after=OLD_BINARY),
            "the second build's binary's sha256 changed")  # fmt: skip
    refused(scratch, "two unit records of the second binary",
            lambda root: unit_record(root / "run" / "records", "linux-zen1", name="unit-vectorisation-pricer-20261203T111000Z.txt"),
            "2 unit records")  # fmt: skip


def ungrouped(scratch):
    """A prediction with no group is refused: the summary's own group_tables on a table with one."""
    spec = importlib.util.spec_from_file_location("simd_rerun_verdict", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    columns = [("predicted", "text", "none"), ("result", "text", "none")]
    for name, rows, refused in (("a prediction of no group", [("exp-novec-above-log", ["above", "met"])], True),
                                ("a row the entry predicts nothing for", [("normal-cdf-novec-and-indirect",
                                                                          ["none", "not-predicted"])], False)):  # fmt: skip
        text = rs.summary_file([("summary", "x")], [rs.table("rerun_forms_predicted", "Predictions", columns, rows)])
        try:
            module.group_tables("mac-m4max", text, {})
            outcome = False
        except module.Refused as error:
            outcome = "has no group" in str(error)
        check(f"{name}: {'refused' if refused else 'not refused'}", outcome == refused)


def check_mode(scratch):
    root = fixture(scratch / "check", "mac-m4max")
    summary = root / "run" / "records" / "simd-rerun-summary.txt"
    code, _, _ = run(root, "mac-m4max", "--write")
    check("--write writes the summary", code == 0 and summary.exists())
    code, out, _ = run(root, "mac-m4max", "--check")
    check("--check passes on the written summary", code == 0 and "matches" in out)
    text = summary.read_text(encoding="utf-8")
    summary.write_text(text[:-2] + ("1" if text[-2] == "0" else "0") + "\n", encoding="utf-8")
    code, _, _ = run(root, "mac-m4max", "--check")
    check("--check fails on a changed byte of the summary", code == 1)
    run(root, "mac-m4max", "--write")
    path = first(root, "simd-math-xoshiro256pp-scalar")
    path.write_bytes(path.read_bytes() + b" ")
    code, _, _ = run(root, "mac-m4max", "--check")
    check("--check fails when a byte of an input changes", code == 1)
    summary.unlink()
    code, _, _ = run(root, "mac-m4max", "--check")
    check("--check fails with the run's files but no summary", code == 1)
    for path in (root / "run").glob("simd-*.txt"):
        with path.open(encoding="utf-8") as handle:
            if PUBLISHED_COMMIT not in handle.read():
                path.unlink()
    code, out, _ = run(root, "mac-m4max", "--check")
    check("--check passes, saying so, with no file of the run (8bb2116's still there)",
          code == 0 and "NO FILES OF THE RUN YET" in out)
    code, _, err = run(root, "mac-m4max")
    check("printing with no file of the run is refused", code == 2 and "no file of the run" in err)


def main():
    scratch = pathlib.Path(sys.argv[1]).resolve()
    reader = sys.argv[2] if len(sys.argv) > 2 else None
    linux(scratch, reader)
    mac(scratch)
    variants(scratch)
    runner_form(scratch)
    later_windows(scratch)
    several_windows(scratch)
    refusals(scratch)
    later_refusals(scratch)
    ungrouped(scratch)
    check_mode(scratch)
    if failures:
        print(f"simd_rerun_verdict_test: {len(failures)} FAILED")
        return 1
    print("simd_rerun_verdict_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
