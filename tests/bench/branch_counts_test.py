#!/usr/bin/env python3
"""scripts/branch_counts.py on synthetic files.

    python3 -I tests/bench/branch_counts_test.py <scratch-dir> [<aadp_report_cell>]

Every registered run and twin is written with counts chosen so that the figures can be worked by
hand: a variant of u units a call (1,024 values; or paths x steps) retires 100 u instructions, 10 u
branches and m u mispredicted branches a call, plus seven calls of warm-up that both runs of a
pair share, at an IPC of 1.6 (1.0 for aad4-asian12's price); the harness counts exactly the
measured calls. Twins run 0.5% faster than their wrapped runs, one (aad1-barrier-tape) 2%.
Registration 1's summary, when written, gives calls of 3 (inverse normal) and 2 (exp) cycles a
value, and the published rows 18 (a Philox block), 56 and 45; the release-avx2 price twin takes 170
cycles a path step, so the remainder is 170 - 18 - 53 - 43 = 56. With the reader given, cells
are also read back through aadp_report_cell. Exit 0 if all hold.
"""

import importlib.util
import json
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "branch_counts.py"
COMMIT = "8bb2116be2fb3a66129edff1e0b1d7b2e5efcb6c"
WARMUP = 7
# Mispredicted branches a unit, per variant.
MISSES = {
    "inverse-normal-scalar": 0.3125, "inverse-normal-lanes-4": 0.0078125, "simd-european-scalar": 0.3,
    "simd-european-lanes-4": 0.01, "simd-barrier-onestep-scalar": 0.5, "simd-barrier-onestep-lanes-4": 0.01,
    "aad1-barrier-price": 0.5, "aad1-barrier-tape-record": 0.5, "aad1-barrier-tape": 0.53,
    "aad8-barrier-price": 0.6, "aad4-asian12-price": 0.25, "aad4-asian12-tape-record": 0.25,
    "aad4-asian12-tape": 0.45, "aad4-asian12-hand": 0.25, "aad4-asian12-avx2-price": 0.25,
    "aad4-asian12-avx2-tape-record": 0.25, "aad4-asian12-avx2-tape": 0.3, "aad4-asian12-avx2-hand": 0.25,
}  # fmt: skip
failures = []


def load(name, relative):
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


bc = load("branch_counts", "scripts/branch_counts.py")
rs = bc.rs


def check(what, ok):
    print(("ok: " if ok else "FAILED: ") + what)
    if not ok:
        failures.append(what)


def workload_section(v):
    w = v["workload"]
    if w == "simd-math":
        return "@section simd_simd-math\nvalues per call: 1024; time per call\n", 1024
    if w == "simd-european":
        return "@section simd_simd-european\nEuropean call, one exact GBM step, 1,000 paths\npaths: 1000 in 50 batches\n", 1000
    if w == "simd-barrier-onestep":
        return "@section simd_simd-barrier-onestep\nup-and-out (K 120, H 150, 156 dates, vol 20%)\npaths: 100 in 50 batches\n", 15600
    steps = 12 if w == "aad4-asian12" else 156
    return f"@section aad_{w}\nworkload {w}\npaths 1000\nsteps {steps}\npeak_rss price 123\n", 1000 * steps


def results_file(vid, reps, plain, **change):
    v = bc.VARIANTS[vid]
    section, units = workload_section(v)
    calls = reps * v["batches"]
    ipc = 1.0 if vid.endswith("asian12-price") else 1.6
    instructions = 100 * units
    header = {"claim": "result", "reportable": "yes", "host_label": "linux-zen1", "cxx_flags": "-O3",
              "simd_cmake_target": v["build"], "repetitions": reps, "batches_per_repetition": v["batches"],
              "commit": COMMIT, "tree_state": "exported", "run_started_at": f"2026-12-01T00:00:0{reps}Z",
              "perf_cycles": round(calls * instructions / ipc), "perf_instructions": calls * instructions}  # fmt: skip
    if vid == "aad4-asian12-avx2-price":
        header["perf_cycles"] = 170 * units * calls
    header.update(change.pop("header", {}))
    full = f"{v['workload']}.{v['name']}"
    base = f"{full}/iterations:{v['batches']}/repeats:{reps}/manual_time"
    runs = [{"name": base, "run_name": base, "run_type": "iteration"} for _ in range(reps)]
    if reps > 1:
        mean = 1000.0 if not plain else (980.392156862745 if vid == "aad1-barrier-tape" else 995.0)
        runs += [{"name": base + "_mean", "run_name": base, "run_type": "aggregate", "aggregate_name": "mean",
                  "real_time": mean, "time_unit": "ns"},
                 {"name": base + "_cv", "run_name": base, "run_type": "aggregate", "aggregate_name": "cv",
                  "real_time": 0.002, "time_unit": "ns"}]  # fmt: skip
    lines = ["aadp-results 1"] + [f"{k}: {x}" for k, x in header.items()]
    text = "\n".join(lines) + "\n\n@section benchmark_json\n" + json.dumps({"benchmarks": runs}) + "\n" + section
    if not plain:
        n = calls + WARMUP
        sha = change.pop("sha", bc.SHA[(v["bench"], v["build"])])
        mux = change.pop("multiplexed", "no")
        text += (f"@section branch_counters\ntool aadp_count_branches\ntool_commit 0123abc\n"
                 f"wrapped {bc.WRAPPED[v['bench']]}\nwrapped_sha256 {sha}\n"
                 "columns event count enabled_ns running_ns\n"
                 f"event instructions {n * instructions} 100 100\nevent branches {n * 10 * units} 100 100\n"
                 f"event branch-misses {round(n * MISSES[vid] * units)} 100 100\nmultiplexed {mux}\n")  # fmt: skip
    return text


def name(vid, reps, plain):
    return f"br-{'plain-' if plain else ''}{vid}-r{reps}-2026120{reps}T00000{reps}Z.txt"


def fixture(root, changes=None, registration_1="valid"):
    """Every file; `changes` maps (vid, reps, plain) to keyword changes of results_file."""
    if root.exists():
        shutil.rmtree(root)
    counters, published, iteration = root / "counters", root / "published", root / "iteration"
    for d in (counters, published, iteration):
        d.mkdir(parents=True)
    keys = [(vid, r, False) for vid, v in bc.VARIANTS.items() for r in (1, v["reps"])]
    keys += [(vid, bc.VARIANTS[vid]["reps"], True) for vid in bc.TWINS]
    for key in keys:
        change = dict((changes or {}).get(key, {}))
        (counters / name(*key)).write_text(results_file(*key, **change), encoding="utf-8")
    for stem, per, line in (("philox", 18, "philox: 1024 Philox4x32-10 blocks a call"),
                            ("inverse-normal", 56, "values per call: 1024"), ("exp", 45, "values per call: 1024")):
        text = (f"aadp-results 1\nreportable: yes\ncommit: {bc.COMMIT}\nrepetitions: 5\nbatches_per_repetition: 50\n"
                f"perf_cycles: {per * 250 * 1024}\n\n@section simd_simd-math\n{line}\n")  # fmt: skip
        (published / f"simd-math-{stem}-scalar-20261117T100000Z.txt").write_text(text, encoding="utf-8")
    if registration_1:
        kernels = rs.table("simd_call_kernels", "Per kernel", [("c_indirect", "real", "none"), ("c_scalar_inline", "real", "none")],
                           [("exp", ["45", "43"]), ("inverse-normal", ["56", "53"])])  # fmt: skip
        verdict = rs.table("simd_call_verdict", "The verdict", [("valid", "text", "none")],
                           [("all", ["yes" if registration_1 == "valid" else "no"])])  # fmt: skip
        (iteration / "simd-call-summary.txt").write_text(rs.summary_file([("summary", "test")], [kernels, verdict]),
                                                         encoding="utf-8")  # fmt: skip
    return counters, published, iteration


def run(dirs, *extra):
    counters, published, iteration = dirs
    done = subprocess.run(
        [sys.executable, "-I", str(SCRIPT), "--counters", str(counters), "--published", str(published),
         "--iteration", str(iteration), *extra],
        capture_output=True, text=True, check=False,
    )  # fmt: skip
    return done.returncode, done.stdout, done.stderr


def table(text, which):
    try:
        return rs.read_table(text, which)
    except (rs.Refused, ValueError):
        return {}


def complete_set(scratch, reader):
    dirs = fixture(scratch / "base")
    code, out, err = run(dirs)
    check("a complete set gives a summary", code == 0)
    if code != 0:
        print(err)
    rows = table(out, "branch_counts")
    inv = rows.get("inverse-normal-scalar", {})
    check("pairing: per call by difference, calls (5 - 1) x 50",
          inv.get("calls") == "200" and inv.get("misses_per_call") == "3.2e+02" and inv.get("units_per_call") == "1024")
    check("per value, miss rate, IPC, cycles and the cross-check",
          [inv.get(c) for c in ("misses", "miss_rate", "ipc", "cycles", "crosscheck")]
          == ["0.3125", "0.03125", "1.6", "62.5", "0"])  # fmt: skip
    check("per path step: 100 paths x 156 dates", rows.get("simd-barrier-onestep-scalar", {}).get("units_per_call") == "15600")
    check("per path step: one exact GBM step", rows.get("simd-european-scalar", {}).get("units_per_call") == "1000")
    check("aad pairing: (3 - 1) x 20 calls", rows.get("aad4-asian12-hand", {}).get("calls") == "40")
    cost = table(out, "branch_counts_wrapper_cost")
    check("the wrapper's cost from each twin", set(cost) == set(bc.TWINS)
          and abs(float(cost["inverse-normal-scalar"]["time_cost"]) - (1000 / 995 - 1)) < 1e-15)
    rest = table(out, "branch_counts_remainder").get("aad4-asian12-avx2.price", {})
    check("the remainder: 170 - 18 - (56 - 3) - (45 - 2) = 56", rest.get("remainder") == "56")
    p = table(out, "branch_counts_predictions")
    check("predictions held", all(p.get(k, {}).get("held") == "held" for k in (
        "inverse-normal-scalar.misses", "inverse-normal-lanes-4.misses", "simd-european-scalar.misses",
        "aad1-barrier-price.misses", "barrier-price.misses-ratio", "aad4-asian12-price.ipc",
        "aad4-asian12-avx2-price.remainder", "inverse-normal-scalar.wrapper-cost")))  # fmt: skip
    check("a missed prediction is reported with its figure",
          p.get("aad1-barrier-tape.wrapper-cost", {}).get("held") == "missed"
          and abs(float(p["aad1-barrier-tape.wrapper-cost"]["figure"]) - 0.02) < 1e-9
          and p.get("aad4-asian12.sweep-misses", {}).get("held") == "missed")  # fmt: skip
    check("the sweep's figure: tape less tape-record, 0.53 - 0.5",
          abs(float(p.get("aad1-barrier.sweep-misses", {}).get("figure", "0")) - 0.03) < 1e-12)
    check("the header counts every file", "inputs: 41 files of this folder" in out)
    if reader:
        path = scratch / "base-summary.txt"
        path.write_text(out, encoding="utf-8")
        read = subprocess.run([reader, str(path), "report_branch_counts", "inverse-normal-scalar", "misses"],
                              capture_output=True, text=True, check=False)  # fmt: skip
        check("the results area's report reader reads a cell", read.returncode == 0 and read.stdout == "0.3125\n")
        whole = subprocess.run([reader, str(path)], capture_output=True, text=True, check=False)
        check("the reader takes it as a report, not as a stamped run",
              whole.returncode == 0 and "as a stamped run: refused" in whole.stdout)


def remainder_status(scratch):
    code, out, _ = run(fixture(scratch / "no-r1", registration_1=None))
    check("no registration 1 summary: the remainder is not computed, and the summary says so",
          code == 0 and table(out, "branch_counts_remainder_status")["remainder"]["reason"] == "registration-1-summary-absent"
          and "report_branch_counts_remainder\n" not in out)  # fmt: skip
    code, out, _ = run(fixture(scratch / "invalid-r1", registration_1="invalid"))
    check("an invalid registration 1 summary: not computed",
          table(out, "branch_counts_remainder_status")["remainder"]["reason"] == "registration-1-summary-not-valid")
    dirs = fixture(scratch / "later-run")
    first = dirs[1] / "simd-math-philox-scalar-20261117T100000Z.txt"
    later = first.read_text(encoding="utf-8").replace(bc.COMMIT, "c" * 40).replace("perf_cycles: ", "perf_cycles: 9")
    (dirs[1] / "simd-math-philox-scalar-20261202T000000Z.txt").write_text(later, encoding="utf-8")
    code, out, _ = run(dirs)
    check("a later run of a published step beside it: the remainder still reads the 8bb2116 file",
          code == 0 and table(out, "branch_counts_remainder").get("aad4-asian12-avx2.price", {}).get("remainder") == "56")
    (dirs[1] / "simd-math-philox-scalar-20261203T000000Z.txt").write_text(first.read_text(encoding="utf-8"),
                                                                          encoding="utf-8")  # fmt: skip
    code, _, err = run(dirs)
    check("refused: two published files of 8bb2116 for one step",
          code == 2 and "2 published simd-math-philox-scalar files of 8bb2116, not 1" in err)


def refusals(scratch):
    cases = [
        ("multiplexed", {("aad1-barrier-tape", 3, False): {"multiplexed": "yes"}}, "a multiplexed file is not used"),
        ("pair", {("aad4-asian12-hand", 1, False): {"header": {"cxx_flags": "-O2"}}}, "differ in more than repetitions"),
        ("twin", {("aad1-barrier-tape", 3, True): {"header": {"cxx_flags": "-O2"}}}, "differs from the wrapped run"),
        ("sha", {("inverse-normal-lanes-4", 5, False): {"sha": "00"}}, "is not the registered one"),
        ("reportable", {("simd-european-scalar", 1, False): {"header": {"reportable": "no"}}}, "not a reportable file"),
    ]  # fmt: skip
    for label, changes, reason in cases:
        code, _, err = run(fixture(scratch / label, changes))
        check(f"refused: {reason}", code == 2 and reason in err)
    dirs = fixture(scratch / "twin-missing")
    (dirs[0] / name("aad1-barrier-tape", 3, True)).unlink()
    code, _, err = run(dirs)
    check("refused: a missing twin", code == 2 and "missing the plain twin aad1-barrier-tape" in err)
    dirs = fixture(scratch / "stray")
    (dirs[0] / "br-aad1-barrier-bump-central-r3-20261203T000003Z.txt").write_text("x\n", encoding="utf-8")
    code, _, err = run(dirs)
    check("refused: a file that is no registered run", code == 2 and "not a registered run's file" in err)


def check_mode(scratch):
    dirs = fixture(scratch / "check")
    summary = dirs[0] / "branch-counts-summary.txt"
    code, _, _ = run(dirs, "--write")
    check("--write writes the summary into the folder", code == 0 and summary.exists())
    code, out, _ = run(dirs, "--check")
    check("--check passes on it", code == 0 and "matches" in out)
    summary.write_text(summary.read_text(encoding="utf-8").replace(" 0.3125 ", " 0.3126 "), encoding="utf-8")
    code, _, _ = run(dirs, "--check")
    check("--check fails on a changed summary", code == 1)
    summary.unlink()
    code, _, _ = run(dirs, "--check")
    check("--check fails with runs but no summary", code == 1)
    shutil.rmtree(dirs[0])
    code, out, _ = run(dirs, "--check")
    check("--check passes, in capitals, with no folder yet", code == 0 and "NO FILES YET" in out)


def main():
    scratch = pathlib.Path(sys.argv[1]).resolve()
    reader = sys.argv[2] if len(sys.argv) > 2 else None
    complete_set(scratch, reader)
    remainder_status(scratch)
    refusals(scratch)
    check_mode(scratch)
    if failures:
        print(f"branch_counts_test: {len(failures)} FAILED")
        return 1
    print("branch_counts_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
