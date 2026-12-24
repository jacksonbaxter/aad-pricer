#!/usr/bin/env python3
"""The registered verdict on the indirect call in aadp_bench_simd's scalar math variants, from the
diagnosis's results files (tests/simd/scalar_call_diagnosis.cpp) and the published scalar rows,
with the diagnosis's added forms beside it (docs/REGISTERED-RUNS.md, 1, with its additions).

    python3 -I scripts/simd_call_verdict.py [--write | --check] [--iteration <dir>]
        [--published <dir>] [--summary <file>]

Defaults: the folder results/linux-zen1/iteration/, the published rows of 8bb2116 in
results/linux-zen1/replaced/ (simd-math-<kernel>-scalar-<stamp>.txt, one per kernel; registered
run 5's rows took their place on the pages), and the summary simd-call-summary.txt in the folder,
report sections in the results-file syntax. With neither option it prints the summary; --write
writes it; --check recomputes it and exits 1 if the committed one differs in any byte, and passes
with a line saying so when the folder holds no run and no summary yet. The folder holds exactly
these, five timing runs of each, and nothing else:
simd-call-<kernel>-<form>-<UTC stamp>.txt for each of the four kernels in indirect, direct and
scalar-inline, simd-call-inverse-normal-scalar-inline-sorted-<stamp>.txt,
simd-call-exp-libm-<stamp>.txt and simd-call-reference-loop-<stamp>.txt; and the four counted
runs simd-call-count-<form>-r<1|5>-<stamp>.txt of inverse-normal-scalar-inline and
inverse-normal-scalar-inline-sorted under aadp_count_branches. The summary's header holds the
sha256 of every file's name and contents, so it accounts for each.

Per kernel k and form f, C(k, f) is the median over the five runs of perf_cycles / (repetitions x
batches per repetition x values per call), cycles a value. Delta_k = (C(k, indirect) -
C(k, scalar-inline)) / C(k, indirect). The spread s_k = max(cv_k, r_k): cv_k is the Google
Benchmark cv of the published row's manual time over its repetitions, r_k = (max - min) / median of
the five runs' cycles a value of the indirect form. Kernel k's call is within the spread when
|Delta_k| <= 2 s_k. Validity, judged first: every form's output matched the indirect form's bit
for bit in every run, the sorted form's as a multiset, and C(k, indirect) is within 3% of the
published row's cycles a value. If either fails there is no verdict.

Beside the verdict, entering none of it: S = C(scalar-inline) - C(scalar-inline-sorted) of the
inverse normal; M, its mispredicted branches a value scrambled less sorted, from the counted runs
((count at 5 - count at 1) / the difference in calls / values a call); S / M, cycles a
mispredicted branch, given only when M is above the registered floor of 0.05; exp-libm's cycles a
value beside the kernel's own and its largest difference in ULP; the reference loop's cycles a
path step and its price check. Exit codes: 0 done, 1 --check found a difference, 2 the inputs are
not a complete, consistent set.
"""

import argparse
import hashlib
import importlib.util
import pathlib
import re
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
SUMMARY = "simd-call-summary.txt"
KERNELS = ("exp", "log", "inverse-normal", "normal-cdf")
FORMS = ("indirect", "direct", "scalar-inline")
EXTRA = (("inverse-normal", "scalar-inline-sorted"), ("exp", "libm"), ("reference-loop", ""))
COUNTED = ("inverse-normal-scalar-inline", "inverse-normal-scalar-inline-sorted")
RUNS = 5
PUBLISHED_VALUES = 1 << 20
VALIDITY = 0.03
MISS_FLOOR = 0.05
STAMP = r"-\d{8}T\d{6}Z\.txt$"
NAME = re.compile(
    r"^simd-call-(?P<kernel>exp|log|inverse-normal|normal-cdf)-"
    r"(?P<form>indirect|direct|scalar-inline-sorted|scalar-inline|libm)" + STAMP
)
REFERENCE = re.compile(r"^simd-call-reference-loop" + STAMP)
COUNT = re.compile(r"^simd-call-count-(?P<form>" + "|".join(sorted(COUNTED, reverse=True)) + r")-r(?P<reps>\d+)" + STAMP)
# The bit checks every run records: each kernel's two array forms, and the sorted form's multiset.
BIT_CHECKS = {f"{k}-{f}-bits" for k in KERNELS for f in ("direct", "scalar-inline")}
BIT_CHECKS.add("inverse-normal-scalar-inline-sorted-multiset")


def load_shared():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("report_summary", ROOT / "scripts" / "report_summary.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rs = load_shared()
Refused = rs.Refused


def checks(body):
    return dict(re.findall(r"^check (\S+): (\S+?),", body, re.MULTILINE))


def diagnosis_run(path, workload, wrapped=False):
    header, bodies = rs.sections(path.read_text(encoding="utf-8"), path.name)
    if header.get("reportable") != "no":
        raise Refused(f"{path.name}: a diagnosis file must be reportable: no")
    runs = rs.benchmark_runs(bodies, path.name)
    if rs.run_names(runs) != {workload}:
        raise Refused(f"{path.name}: times {sorted(rs.run_names(runs))}, not {workload} alone")
    body = bodies.get("simd_call_diagnosis", "")
    values = re.search(r"^values per call: (\d+)$", body, re.MULTILINE)
    paths = re.search(r"^reference-loop paths per call: (\d+), steps (\d+)$", body, re.MULTILINE)
    found = checks(body)
    if values is None or paths is None or not BIT_CHECKS <= set(found):
        raise Refused(f"{path.name}: no values per call, no reference paths, or a bit check missing")
    calls = rs.whole(header, "repetitions", path.name) * rs.whole(header, "batches_per_repetition", path.name)
    cycles = rs.whole(header, "perf_cycles", path.name)
    unit = int(paths[1]) * int(paths[2]) if workload.endswith("reference-loop") else int(values[1])
    ulps = re.search(r"exp-libm-ulps: \S+ largest difference (\d+) ULP", body)
    price = re.search(r"reference-loop-price: \S+ price (\S+) \(SE (\S+)\)", body)
    if ulps is None or price is None:
        raise Refused(f"{path.name}: no libm or reference-loop check line")
    run = {
        "per_value": cycles / (calls * unit),
        "values": int(values[1]),
        "calls": calls,
        "bits": all(found[c] == "pass" for c in BIT_CHECKS) and header.get("call_diagnosis_check") == "pass",
        "libm": found.get("exp-libm-ulps") == "pass",
        "reference": found.get("reference-loop-price") == "pass",
        "largest_ulps": int(ulps[1]),
        "price": price.groups(),
        "paths": int(paths[1]),
        "batches": rs.whole(header, "batches_per_repetition", path.name),
    }
    if wrapped:
        fixed, run["events"] = rs.counters(bodies, path.name)
        if fixed.get("wrapped") != "aadp_simd_call_diagnosis":
            raise Refused(f"{path.name}: wraps {fixed.get('wrapped')}, not aadp_simd_call_diagnosis")
        run["wrapped_sha256"] = fixed.get("wrapped_sha256")
    return run


def published_row(directory, kernel):
    found = sorted(directory.glob(f"simd-math-{kernel}-scalar-*.txt"))
    if len(found) != 1:
        raise Refused(f"{len(found)} published simd-math-{kernel}-scalar files, not 1")
    path = found[0]
    header, bodies = rs.sections(path.read_text(encoding="utf-8"), path.name)
    if header.get("reportable") != "yes":
        raise Refused(f"{path.name}: not a reportable file")
    runs = rs.benchmark_runs(bodies, path.name)
    cv = rs.aggregate(runs, f"simd-math.{kernel}-scalar", "cv", path.name)
    calls = rs.whole(header, "repetitions", path.name) * rs.whole(header, "batches_per_repetition", path.name)
    per_value = rs.whole(header, "perf_cycles", path.name) / (calls * PUBLISHED_VALUES)
    return {"file": path.name, "cv": cv, "per_value": per_value}


def classify(path):
    """(key, workload, wrapped) for a file the folder may hold; refuses any other."""
    match = COUNT.match(path.name)
    if match:
        return ("count", match["form"], int(match["reps"])), f"simd-call.{match['form']}", True
    if REFERENCE.match(path.name):
        return ("reference-loop", ""), "simd-call.reference-loop", False
    match = NAME.match(path.name)
    if match:
        key = (match["kernel"], match["form"])
        if match["form"] in FORMS or key in EXTRA:
            return key, f"simd-call.{key[0]}-{key[1]}", False
    raise Refused(f"{path.name}: not a file of the diagnosis; nothing else may be in the folder")


def collect(directory):
    runs, names = {}, []
    if not directory.is_dir():
        return runs, names
    for path in sorted(directory.iterdir()):
        if path.name == SUMMARY:
            continue
        key, workload, wrapped = classify(path)
        runs.setdefault(key, []).append(diagnosis_run(path, workload, wrapped))
        names.append(path)
    return runs, names


def complete(runs):
    wanted = [(k, f) for k in KERNELS for f in FORMS] + list(EXTRA)
    for key in wanted:
        if len(runs.get(key, [])) != RUNS:
            raise Refused(f"{' '.join(key).strip()}: {len(runs.get(key, []))} runs, not {RUNS}")
    for form in COUNTED:
        for reps in (1, 5):
            if len(runs.get(("count", form, reps), [])) != 1:
                raise Refused(f"counted {form} at {reps} repetitions: not exactly one file")
    if len(runs) != len(wanted) + 2 * len(COUNTED):
        raise Refused("runs of a form or repetition not registered")
    counted = [runs[("count", form, reps)][0] for form in COUNTED for reps in (1, 5)]
    if len({(x["wrapped_sha256"], x["batches"], x["values"]) for x in counted}) != 1:
        raise Refused("the counted runs differ in binary, batches or values a call")


def median(runs, key):
    return statistics.median(r["per_value"] for r in runs[key])


def kernel_rows(runs, published):
    rows, valid, outside, cell = [], True, [], rs.real_cell
    for kernel in KERNELS:
        row = published_row(published, kernel)
        c = {f: statistics.median(r["per_value"] for r in runs[(kernel, f)]) for f in FORMS}
        indirect = [x["per_value"] for x in runs[(kernel, "indirect")]]
        spread = (max(indirect) - min(indirect)) / c["indirect"]
        s = max(row["cv"], spread)
        bound = "published-cv" if row["cv"] >= spread else "indirect-range"
        delta = (c["indirect"] - c["scalar-inline"]) / c["indirect"]
        drift = c["indirect"] / row["per_value"] - 1.0
        forms = list(FORMS) + (["scalar-inline-sorted"] if kernel == "inverse-normal" else [])
        bits = all(x["bits"] for f in forms for x in runs[(kernel, f)])
        within = abs(delta) <= 2.0 * s
        valid = valid and bits and abs(drift) <= VALIDITY
        if not within:
            outside.append(kernel)
        figures = (c["indirect"], c["direct"], c["scalar-inline"], row["per_value"], drift, delta, row["cv"], spread, s)
        rows.append((kernel, [*(cell(x) for x in figures), bound,
                              "yes" if within else "no", "pass" if bits else "FAILED", row["file"]]))  # fmt: skip
    return rows, valid, outside


def misses_per_value(runs, form):
    low, high = runs[("count", form, 1)][0], runs[("count", form, 5)][0]
    per, _ = rs.per_call(low, high, form)
    return per["branch-misses"] / high["values"]


def added_tables(runs):
    r = rs.real_cell
    scrambled = median(runs, ("inverse-normal", "scalar-inline"))
    ordered = median(runs, ("inverse-normal", "scalar-inline-sorted"))
    m_scrambled, m_sorted = (misses_per_value(runs, f) for f in COUNTED)
    s, m = scrambled - ordered, m_scrambled - m_sorted
    ratio = r(s / m) if m > MISS_FLOOR else "below-floor"
    sorted_bits = all(x["bits"] for x in runs[("inverse-normal", "scalar-inline-sorted")])
    sorted_table = rs.table(
        "simd_call_sorted", "The inverse normal's scalar-inline loop scrambled against sorted: S cycles and M misses a value",
        [("c_scrambled", "real", "cycles/value"), ("c_sorted", "real", "cycles/value"), ("s", "real", "cycles/value"),
         ("misses_scrambled", "real", "count/value"), ("misses_sorted", "real", "count/value"),
         ("m", "real", "count/value"), ("floor", "real", "count/value"), ("cycles_per_miss", "text", "cycles"),
         ("multiset", "text", "none")],
        [("inverse-normal", [r(scrambled), r(ordered), r(s), r(m_scrambled), r(m_sorted), r(m), r(MISS_FLOOR),
                             ratio, "pass" if sorted_bits else "FAILED"])])  # fmt: skip
    libm = runs[("exp", "libm")]
    libm_table = rs.table(
        "simd_call_libm", "exp: the C library's std::exp in the scalar-inline loop beside the kernel's own",
        [("c_kernel", "real", "cycles/value"), ("c_libm", "real", "cycles/value"),
         ("largest_ulps", "integer", "ULP"), ("bound_ulps", "integer", "ULP"), ("check", "text", "none")],
        [("exp", [r(median(runs, ("exp", "scalar-inline"))), r(median(runs, ("exp", "libm"))),
                  str(max(x["largest_ulps"] for x in libm)), "2",
                  "pass" if all(x["libm"] for x in libm) else "FAILED"])])  # fmt: skip
    ref = runs[("reference-loop", "")]
    price, se = ref[0]["price"]
    reference_table = rs.table(
        "simd_call_reference_loop", "Another author's Asian loop rebuilt from its description: cycles a path step and its price check",
        [("cycles", "real", "cycles/path-step"), ("paths", "integer", "count"), ("price", "real", "none"),
         ("se", "real", "none"), ("check", "text", "none")],
        [("asian252", [r(median(runs, ("reference-loop", ""))), str(ref[0]["paths"]), r(float(price)),
                       r(float(se)), "pass" if all(x["reference"] for x in ref) else "FAILED"])])  # fmt: skip
    return [sorted_table, libm_table, reference_table]


def summary(iteration, published):
    runs, paths = collect(iteration)
    if not runs:
        return None
    complete(runs)
    rows, valid, outside = kernel_rows(runs, published)
    if not valid:
        verdict = "none-a-validity-condition-failed"
    elif outside:
        verdict = "outside-the-spread-the-bench-is-corrected"
    else:
        verdict = "within-the-spread-the-code-stays"
    digest = hashlib.sha256()
    for path in paths:
        digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).hexdigest().encode() + b"\n")
    header = [("summary", "simd_call_verdict 2"), ("summary_tool", "scripts/simd_call_verdict.py"),
              ("registration", "docs/REGISTERED-RUNS.md, 1, with its additions"),
              ("rule", "|delta| <= 2 s, s = max(published cv, (max - min) / median of the indirect runs)"),
              ("inputs", f"{len(paths)} files of this folder"), ("inputs_sha256", digest.hexdigest())]  # fmt: skip
    kernels = rs.table(
        "simd_call_kernels", "Per kernel, cycles a value of each form, the published row, delta and the spread",
        [("c_indirect", "real", "cycles/value"), ("c_direct", "real", "cycles/value"),
         ("c_scalar_inline", "real", "cycles/value"), ("c_published", "real", "cycles/value"),
         ("drift", "real", "none"), ("delta", "real", "none"), ("published_cv", "real", "none"),
         ("indirect_range", "real", "none"), ("spread", "real", "none"), ("bound_by", "text", "none"),
         ("within", "text", "none"), ("bits", "text", "none"), ("published_file", "text", "none")],
        rows)  # fmt: skip
    verdict_table = rs.table(
        "simd_call_verdict", "The verdict on the indirect call",
        [("valid", "text", "none"), ("outside", "integer", "count"), ("outside_kernels", "text", "none"),
         ("verdict", "text", "none")],
        [("all", ["yes" if valid else "no", str(len(outside)), "+".join(outside) or "none", verdict])])  # fmt: skip
    return rs.summary_file(header, [kernels, verdict_table, *added_tables(runs)])


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    parser.add_argument("--iteration", type=pathlib.Path, default=ROOT / "results/linux-zen1/iteration")
    parser.add_argument("--published", type=pathlib.Path, default=ROOT / "results/linux-zen1/replaced")
    parser.add_argument("--summary", type=pathlib.Path)
    args = parser.parse_args(argv)
    target = args.summary or args.iteration / SUMMARY
    try:
        text = summary(args.iteration, args.published)
    except Refused as error:
        print(f"simd_call_verdict: {error}", file=sys.stderr)
        return 2
    if args.check:
        if text is None and not target.exists():
            print("simd_call_verdict: NO FILES YET: the folder holds no diagnosis run and no summary; "
                  "nothing was computed and nothing here is a result")  # fmt: skip
            return 0
        committed = target.read_text(encoding="utf-8") if target.exists() else None
        if committed != text:
            print(f"simd_call_verdict: {target.name} is not what the files give", file=sys.stderr)
            return 1
        print(f"simd_call_verdict: {target.name} matches the files")
        return 0
    if text is None:
        print("simd_call_verdict: no diagnosis files", file=sys.stderr)
        return 2
    if args.write:
        target.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
