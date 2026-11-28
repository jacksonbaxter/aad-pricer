#!/usr/bin/env python3
"""scripts/simd_call_verdict.py on hand-worked inputs.

    python3 -I tests/simd/simd_call_verdict_test.py <scratch-dir> [<aadp_report_cell>]

Diagnosis and published files are written under the scratch directory with made-up numbers
chosen so that every figure can be worked by hand: 1,024 values a call and 5 x 50 calls a run, so
a run's cycles a value is perf_cycles / 256,000; the published rows have 2^20 values a call. Each
kernel's five indirect runs are 100, 100, 100, 101 and 99.5 cycles a value: median 100, range
1.5%. The counted runs miss 256 (scrambled) and 8 (sorted) branches a call of 1,024 values,
over 50 and 250 calls. The summary's cells, its verdict, each validity failure and each refusal
must come out as below. With the reader given, cells are also read back through
aadp_report_cell, the results area's own report reader. Exit 0 if all hold.
"""

import importlib.util
import json
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "simd_call_verdict.py"
KERNELS = ("exp", "log", "inverse-normal", "normal-cdf")
INDIRECT = (100.0, 100.0, 100.0, 101.0, 99.5)
CALLS = 5 * 50
VALUES = 1024
PATHS = 4096
STEPS = 252
# kernel: (published cv, C direct, C scalar-inline)
CASES = {
    "exp": (0.005, 50.0, 99.0),  # delta 1%, s 1.5% (range): within
    "log": (0.005, 60.0, 96.0),  # delta 4% > 2 x 1.5%: outside
    "inverse-normal": (0.025, 70.0, 96.0),  # s 2.5% (published cv), delta 4%: within
    "normal-cdf": (0.005, 80.0, 100.0),  # delta 0: within
}
SORTED = 90.0  # C of the sorted form: S = 96 - 90 = 6
LIBM = 60.0
REFERENCE = 25.0  # cycles a path step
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


def results_file(header, runs, extra=""):
    lines = ["aadp-results 1"] + [f"{k}: {v}" for k, v in header.items()]
    lines += ["@section benchmark_json", json.dumps({"benchmarks": runs})]
    return "\n".join(lines) + "\n" + extra


def body(bits="pass", libm="pass"):
    lines = ["@section simd_call_diagnosis", f"values per call: {VALUES}"]
    for k in KERNELS:
        for f in ("direct", "scalar-inline"):
            lines.append(f"check {k}-{f}-bits: {bits if (k, f) == ('exp', 'direct') else 'pass'}, {VALUES} values")
    lines.append(f"check inverse-normal-scalar-inline-sorted-multiset: pass, {VALUES} values ascending")
    lines.append(f"check exp-libm-ulps: {libm}, largest difference 1 ULP, bound 2, 9 of {VALUES} values differ")
    lines.append(f"check reference-loop-price: pass, price 5.3 (SE 0.06) on {PATHS} paths against the bench's")
    lines.append(f"reference-loop paths per call: {PATHS}, steps {STEPS}")
    return "\n".join(lines) + "\n"


def stamp(n):
    return f"20261201T{n // 10000 % 100:02d}{n // 100 % 100:02d}{n % 100:02d}Z"


def diagnosis(directory, workload, file_stem, n, per_unit, bits="pass", libm="pass", unit=VALUES):
    header = {"reportable": "no", "repetitions": 5, "batches_per_repetition": 50,
              "perf_cycles": round(per_unit * CALLS * unit),
              "call_diagnosis_check": "pass" if bits == "pass" else "FAILED: 1"}  # fmt: skip
    run_name = f"{workload}/iterations:50/repeats:5/manual_time"
    path = directory / f"{file_stem}-{stamp(n)}.txt"
    path.write_text(results_file(header, [{"run_name": run_name}], body(bits, libm)), encoding="utf-8")


def counted(directory, form, reps, misses_a_call, n, multiplexed=False):
    header = {"reportable": "no", "repetitions": reps, "batches_per_repetition": 50, "perf_cycles": 1000 * reps,
              "call_diagnosis_check": "pass"}  # fmt: skip
    calls = reps * 50 + 7  # seven calls of warm-up, the same in both runs
    running = 50 if multiplexed else 100
    section = ("@section branch_counters\ntool aadp_count_branches\ntool_commit 0123\n"
               "wrapped aadp_simd_call_diagnosis\nwrapped_sha256 ab\n"
               f"event instructions {calls * 5000} 100 {running}\nevent branches {calls * 900} 100 {running}\n"
               f"event branch-misses {calls * misses_a_call} 100 {running}\n"
               f"multiplexed {'yes' if multiplexed else 'no'}\n")  # fmt: skip
    run_name = f"simd-call.{form}/iterations:50/repeats:{reps}/manual_time"
    path = directory / f"simd-call-count-{form}-r{reps}-{stamp(n)}.txt"
    path.write_text(results_file(header, [{"run_name": run_name}], body() + section), encoding="utf-8")


def published(directory, kernel, cv, per_value=100.0):
    header = {"reportable": "yes", "repetitions": 5, "batches_per_repetition": 50,
              "perf_cycles": round(per_value * CALLS * (1 << 20))}  # fmt: skip
    name = f"simd-math.{kernel}-scalar/iterations:50/repeats:5/manual_time"
    runs = [{"run_name": name}, {"run_name": name, "aggregate_name": "cv", "real_time": cv}]
    path = directory / f"simd-math-{kernel}-scalar-20261117T100000Z.txt"
    path.write_text(results_file(header, runs), encoding="utf-8")


def fixture(root, cases=CASES, bits=None, drift=None, sorted_misses=8):
    if root.exists():
        shutil.rmtree(root)
    iteration, pub = root / "iteration", root / "published"
    iteration.mkdir(parents=True)
    pub.mkdir()
    n = 0
    for kernel, (cv, direct, inline) in cases.items():
        published(pub, kernel, cv, drift if drift and kernel == "log" else 100.0)
        for run in range(5):
            mark = bits if bits and kernel == "exp" and run == 2 else "pass"
            for form, value in (("indirect", INDIRECT[run]), ("direct", direct), ("scalar-inline", inline)):
                n += 1
                diagnosis(iteration, f"simd-call.{kernel}-{form}", f"simd-call-{kernel}-{form}", n, value, mark)
    for run in range(5):
        n += 3
        diagnosis(iteration, "simd-call.inverse-normal-scalar-inline-sorted",
                  "simd-call-inverse-normal-scalar-inline-sorted", n, SORTED)  # fmt: skip
        diagnosis(iteration, "simd-call.exp-libm", "simd-call-exp-libm", n + 1, LIBM)
        diagnosis(iteration, "simd-call.reference-loop", "simd-call-reference-loop", n + 2, REFERENCE,
                  unit=PATHS * STEPS)  # fmt: skip
    for i, reps in enumerate((1, 5)):
        counted(iteration, "inverse-normal-scalar-inline", reps, 256, 9000 + i)
        counted(iteration, "inverse-normal-scalar-inline-sorted", reps, sorted_misses, 9100 + i)
    return iteration, pub


def run(iteration, pub, *extra):
    done = subprocess.run(
        [sys.executable, "-I", str(SCRIPT), "--iteration", str(iteration), "--published", str(pub), *extra],
        capture_output=True, text=True, check=False,
    )  # fmt: skip
    return done.returncode, done.stdout, done.stderr


def cells(text, table):
    try:
        return rs.read_table(text, table)
    except (rs.Refused, ValueError):
        return {}


def complete_set(scratch, reader):
    iteration, pub = fixture(scratch / "base")
    code, out, err = run(iteration, pub)
    check("a complete set gives a summary", code == 0)
    k = cells(out, "simd_call_kernels")
    check(
        "exp: medians, no drift, delta 1%, s from the indirect range, within",
        list(k.get("exp", {}).values())
        == ["1e+02", "5e+01", "99", "1e+02", "0", "0.01", "0.005", "0.015", "0.015", "indirect-range", "yes", "pass",
            "simd-math-exp-scalar-20261117T100000Z.txt"],
    )  # fmt: skip
    check("log: delta 4% is outside 2 x 1.5%", k.get("log", {}).get("delta") == "0.04" and k["log"]["within"] == "no")
    inv = k.get("inverse-normal", {})
    check("inverse normal: s from the published cv, within", inv.get("spread") == "0.025" and inv.get("within") == "yes")
    v = cells(out, "simd_call_verdict").get("all", {})
    check("one kernel outside: the bench is corrected",
          v == {"valid": "yes", "outside": "1", "outside_kernels": "log", "verdict": "outside-the-spread-the-bench-is-corrected"})
    s = cells(out, "simd_call_sorted").get("inverse-normal", {})
    check("sorted: S = 96 - 90, M = 0.25 - 0.0078125, S / M given", s.get("s") == "6" and s.get("m") == "0.2421875"
          and abs(float(s.get("cycles_per_miss", "0")) - 6 / 0.2421875) < 1e-12 and s.get("multiset") == "pass")
    lib = cells(out, "simd_call_libm").get("exp", {})
    check("libm beside the kernel's scalar-inline", lib == {"c_kernel": "99", "c_libm": "6e+01", "largest_ulps": "1",
                                                           "bound_ulps": "2", "check": "pass"})
    ref = cells(out, "simd_call_reference_loop").get("asian252", {})
    check("reference loop: cycles a path step and its price", ref.get("cycles") == "25" and ref.get("price") == "5.3")
    check("the summary's header counts every file", "inputs: 79 files of this folder" in out)
    if reader:
        path = scratch / "base-summary.txt"
        path.write_text(out, encoding="utf-8")
        read = subprocess.run([reader, str(path), "report_simd_call_kernels", "exp", "delta"],
                              capture_output=True, text=True, check=False)  # fmt: skip
        check("the results area's report reader reads exp's delta", read.returncode == 0 and read.stdout == "0.01\n")
        whole = subprocess.run([reader, str(path)], capture_output=True, text=True, check=False)
        check("the reader takes it as a report, not as a stamped run",
              whole.returncode == 0 and "report tables: 5; as a stamped run: refused" in whole.stdout)


def variants(scratch):
    within = dict(CASES, log=(0.005, 60.0, 98.0))
    iteration, pub = fixture(scratch / "within", within)
    code, out, _ = run(iteration, pub)
    check("every kernel within: the code stays",
          code == 0 and cells(out, "simd_call_verdict")["all"]["verdict"] == "within-the-spread-the-code-stays")
    iteration, pub = fixture(scratch / "bits", bits="FAILED")
    code, out, _ = run(iteration, pub)
    check("a failed bit check: exp's row says so", cells(out, "simd_call_kernels")["exp"]["bits"] == "FAILED")
    check("a failed bit check: no verdict", cells(out, "simd_call_verdict")["all"]["valid"] == "no")
    iteration, pub = fixture(scratch / "drift", drift=104.0)
    code, out, _ = run(iteration, pub)
    check("indirect 3.8% below the published row: no verdict",
          cells(out, "simd_call_verdict")["all"]["verdict"] == "none-a-validity-condition-failed")
    iteration, pub = fixture(scratch / "floor", sorted_misses=210)
    code, out, _ = run(iteration, pub)
    check("M at the floor or below: S / M not given",
          cells(out, "simd_call_sorted")["inverse-normal"]["cycles_per_miss"] == "below-floor")


def refusals(scratch):
    iteration, pub = fixture(scratch / "short")
    next(iteration.glob("simd-call-log-direct-*.txt")).unlink()
    code, _, err = run(iteration, pub)
    check("four runs of a form are refused", code == 2 and "log direct: 4 runs, not 5" in err)
    iteration, pub = fixture(scratch / "stray")
    (iteration / "notes.txt").write_text("x\n", encoding="utf-8")
    code, _, err = run(iteration, pub)
    check("a stray file in the folder is refused", code == 2 and "nothing else may be in the folder" in err)
    iteration, pub = fixture(scratch / "uncounted")
    next(iteration.glob("simd-call-count-inverse-normal-scalar-inline-sorted-r5-*.txt")).unlink()
    code, _, err = run(iteration, pub)
    check("a missing counted run is refused", code == 2 and "not exactly one file" in err)
    iteration, pub = fixture(scratch / "multiplexed")
    victim = next(iteration.glob("simd-call-count-inverse-normal-scalar-inline-r1-*.txt"))
    counted(iteration, "inverse-normal-scalar-inline", 1, 256, 9000, multiplexed=True)
    check("the multiplexed file replaced the counted one", victim.exists())
    code, _, err = run(iteration, pub)
    check("a multiplexed counted run is refused", code == 2 and "multiplexed" in err)


def check_mode(scratch):
    iteration, pub = fixture(scratch / "check")
    code, _, _ = run(iteration, pub, "--write")
    summary = iteration / "simd-call-summary.txt"
    check("--write writes the summary", code == 0 and summary.exists())
    code, out, _ = run(iteration, pub, "--check")
    check("--check passes on the written summary", code == 0 and "matches" in out)
    summary.write_text(summary.read_text(encoding="utf-8").replace(" 0.04 ", " 0.03 "), encoding="utf-8")
    code, _, _ = run(iteration, pub, "--check")
    check("--check fails on a changed summary", code == 1)
    run(iteration, pub, "--write")
    extra = next(iteration.glob("simd-call-exp-libm-*.txt"))
    extra.write_text(extra.read_text(encoding="utf-8").replace("perf_cycles: ", "perf_cycles: 1"), encoding="utf-8")
    code, _, _ = run(iteration, pub, "--check")
    check("--check fails when a file's contents change", code == 1)
    summary.unlink()
    code, _, _ = run(iteration, pub, "--check")
    check("--check fails with files but no summary", code == 1)
    for path in iteration.glob("*.txt"):
        path.unlink()
    code, out, _ = run(iteration, pub, "--check")
    check("--check passes, in capitals, with nothing run yet", code == 0 and "NO FILES YET" in out)


def main():
    scratch = pathlib.Path(sys.argv[1]).resolve()
    reader = sys.argv[2] if len(sys.argv) > 2 else None
    complete_set(scratch, reader)
    variants(scratch)
    refusals(scratch)
    check_mode(scratch)
    if failures:
        print(f"simd_call_verdict_test: {len(failures)} FAILED")
        return 1
    print("simd_call_verdict_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
