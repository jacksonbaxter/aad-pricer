#!/usr/bin/env python3
"""scripts/simd_call_verdict.py on hand-worked inputs.

    python3 -I tests/simd/simd_call_verdict_test.py <scratch-dir>

Diagnosis and published files are written under the scratch directory with made-up numbers
chosen so that every figure can be worked by hand: 1,024 values a call and 5 x 50 calls a run, so
a run's cycles a value is perf_cycles / 256,000; the published rows have 2^20 values a call. Each
kernel's five indirect runs are 100, 100, 100, 101 and 99.5 cycles a value: median 100, range
1.5%. The summary's rows, its verdict, each validity failure and each refusal must come out as
below. Exit 0 if all hold.
"""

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
# kernel: (published cv, C direct, C scalar-inline)
CASES = {
    "exp": (0.005, 50.0, 99.0),  # delta 1%, s 1.5% (range): within
    "log": (0.005, 60.0, 96.0),  # delta 4% > 2 x 1.5%: outside
    "inverse-normal": (0.025, 70.0, 96.0),  # s 2.5% (published cv), delta 4%: within
    "normal-cdf": (0.005, 80.0, 100.0),  # delta 0: within
}
failures = []


def check(what, ok):
    print(("ok: " if ok else "FAILED: ") + what)
    if not ok:
        failures.append(what)


def results_file(header, runs, extra=""):
    lines = ["aadp-results 1"] + [f"{k}: {v}" for k, v in header.items()]
    lines += ["@section benchmark_json", json.dumps({"benchmarks": runs})]
    return "\n".join(lines) + "\n" + extra


def diagnosis(directory, kernel, form, run, per_value, bits="pass"):
    # A distinct, well-formed UTC stamp per file: hour 00, then run, kernel and form as digits.
    stamp = f"20261201T00{run:02d}{KERNELS.index(kernel)}{('i', 'd', 's').index(form[0])}Z"
    checks = "".join(
        f"check {k}-{f}-bits: {bits if (k, f) == (kernel, 'direct') else 'pass'}, {VALUES} values "
        "against the indirect form\n"
        for k in KERNELS
        for f in ("direct", "scalar-inline")
    )
    header = {
        "reportable": "no",
        "repetitions": 5,
        "batches_per_repetition": 50,
        "perf_cycles": round(per_value * CALLS * VALUES),
        "call_diagnosis_check": "pass" if bits == "pass" else "FAILED: 1",
    }
    run_name = f"simd-call.{kernel}-{form}/iterations:50/repeats:5/manual_time"
    body = f"@section simd_call_diagnosis\nvalues per call: {VALUES}\n{checks}"
    path = directory / f"simd-call-{kernel}-{form}-{stamp}.txt"
    path.write_text(results_file(header, [{"run_name": run_name}], body), encoding="utf-8")


def published(directory, kernel, cv, per_value=100.0):
    header = {
        "reportable": "yes",
        "repetitions": 5,
        "batches_per_repetition": 50,
        "perf_cycles": round(per_value * CALLS * (1 << 20)),
    }
    name = f"simd-math.{kernel}-scalar/iterations:50/repeats:5/manual_time"
    runs = [{"run_name": name}, {"run_name": name, "aggregate_name": "cv", "real_time": cv}]
    path = directory / f"simd-math-{kernel}-scalar-20261117T100000Z.txt"
    path.write_text(results_file(header, runs), encoding="utf-8")


def fixture(root, cases=CASES, bits=None, drift=None):
    if root.exists():
        shutil.rmtree(root)
    iteration, pub = root / "iteration", root / "published"
    iteration.mkdir(parents=True)
    pub.mkdir()
    for kernel, (cv, direct, inline) in cases.items():
        published(pub, kernel, cv, drift if drift and kernel == "log" else 100.0)
        for run in range(5):
            mark = bits if bits and kernel == "exp" and run == 2 else "pass"
            diagnosis(iteration, kernel, "indirect", run, INDIRECT[run])
            diagnosis(iteration, kernel, "direct", run, direct, mark)
            diagnosis(iteration, kernel, "scalar-inline", run, inline)
    return iteration, pub


def run(iteration, pub, *extra):
    done = subprocess.run(
        [sys.executable, "-I", str(SCRIPT), "--iteration", str(iteration), "--published", str(pub),
         *extra],
        capture_output=True, text=True, check=False,
    )  # fmt: skip
    return done.returncode, done.stdout, done.stderr


def main():
    scratch = pathlib.Path(sys.argv[1]).resolve()
    iteration, pub = fixture(scratch / "base")
    code, out, err = run(iteration, pub)
    check("a complete set gives a summary", code == 0)
    lines = out.splitlines()
    rows = {line.split(" | ")[0]: line for line in lines if " | " in line and ":" not in line[:12]}
    check(
        "exp: medians, no drift, delta 1%, s from the indirect range, within",
        rows.get("exp")
        == "exp | 100.0000 | 50.0000 | 99.0000 | 100.0000 | +0.000% | +1.000% | 0.500% | 1.500% | "
        "1.500% | indirect range | yes | pass",
    )
    check(
        "log: delta 4% is outside 2 x 1.5%",
        rows.get("log")
        == "log | 100.0000 | 60.0000 | 96.0000 | 100.0000 | +0.000% | +4.000% | 0.500% | 1.500% | "
        "1.500% | indirect range | no | pass",
    )
    check(
        "inverse normal: s from the published cv, delta 4% within 2 x 2.5%",
        rows.get("inverse-normal")
        == "inverse-normal | 100.0000 | 70.0000 | 96.0000 | 100.0000 | +0.000% | +4.000% | "
        "2.500% | 1.500% | 2.500% | published cv | yes | pass",
    )
    check("the published files are named", "published exp: simd-math-exp-scalar-20261117T100000Z.txt" in lines)
    check(
        "one kernel outside: the bench is corrected",
        lines[-1:] == ["verdict: outside the spread on log: the bench is corrected"],
    )

    within = dict(CASES, log=(0.005, 60.0, 98.0))
    iteration, pub = fixture(scratch / "within", within)
    code, out, _ = run(iteration, pub)
    check(
        "every kernel within: the code stays",
        code == 0 and out.splitlines()[-1] == "verdict: within the spread on every kernel: the code stays",
    )

    iteration, pub = fixture(scratch / "bits", bits="FAILED")
    code, out, _ = run(iteration, pub)
    check("a failed bit check: exp's row says so", " | FAILED" in out.splitlines()[3])
    check("a failed bit check: no verdict", code == 0 and out.splitlines()[-1].startswith("verdict: none"))

    iteration, pub = fixture(scratch / "drift", drift=104.0)
    code, out, _ = run(iteration, pub)
    check("indirect 3.8% below the published row: no verdict", out.splitlines()[-1].startswith("verdict: none"))

    iteration, pub = fixture(scratch / "short")
    next(iteration.glob("simd-call-log-direct-*.txt")).unlink()
    code, _, err = run(iteration, pub)
    check("four runs of a form are refused", code == 2 and "log direct: 4 runs, not 5" in err)

    iteration, pub = fixture(scratch / "check")
    code, _, _ = run(iteration, pub, "--write")
    summary = iteration / "simd-call-summary.txt"
    check("--write writes the summary", code == 0 and summary.exists())
    code, out, _ = run(iteration, pub, "--check")
    check("--check passes on the written summary", code == 0 and "matches" in out)
    summary.write_text(summary.read_text(encoding="utf-8").replace("+4.000%", "+3.000%"), encoding="utf-8")
    code, _, _ = run(iteration, pub, "--check")
    check("--check fails on a changed summary", code == 1)
    summary.unlink()
    code, _, _ = run(iteration, pub, "--check")
    check("--check fails with files but no summary", code == 1)
    for path in iteration.glob("*.txt"):
        path.unlink()
    code, out, _ = run(iteration, pub, "--check")
    check("--check passes with nothing run yet", code == 0 and "nothing to check" in out)

    if failures:
        print(f"simd_call_verdict_test: {len(failures)} FAILED")
        return 1
    print("simd_call_verdict_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
