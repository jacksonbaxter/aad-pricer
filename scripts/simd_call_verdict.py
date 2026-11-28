#!/usr/bin/env python3
"""The registered verdict on the indirect call in aadp_bench_simd's scalar math variants, from the
diagnosis's results files (tests/simd/scalar_call_diagnosis.cpp) and the published scalar rows.

    python3 -I scripts/simd_call_verdict.py [--write | --check] [--iteration <dir>]
        [--published <dir>] [--summary <file>]

Defaults: the diagnosis files in results/linux-zen1/iteration/ (simd-call-<kernel>-<form>-<UTC
stamp>.txt, five runs of each of the four kernels in each of three forms), the published rows in
results/linux-zen1/ (simd-math-<kernel>-scalar-<stamp>.txt, one per kernel), and the summary
results/linux-zen1/iteration/simd-call-summary.txt. With neither option it prints the summary;
--write writes it; --check recomputes it and exits 1 if the committed one differs in any byte,
and passes with a line saying so when there are no diagnosis files and no summary yet.

Per kernel k and form f, C(k, f) is the median over the five runs of perf_cycles / (repetitions x
batches per repetition x values per call), cycles a value. Delta_k = (C(k, indirect) -
C(k, scalar-inline)) / C(k, indirect). The spread s_k = max(cv_k, r_k): cv_k is the Google
Benchmark cv of the published row's manual time over its repetitions, r_k = (max - min) / median of
the five runs' cycles a value of the indirect form. Kernel k's call is within the spread when
|Delta_k| <= 2 s_k. Validity, judged first: every form's output matched the indirect form's bit
for bit in every run, and C(k, indirect) is within 3% of the published row's cycles a value. If
either fails there is no verdict. Exit codes: 0 done, 1 --check found a difference, 2 the inputs
are not a complete, consistent set.
"""

import argparse
import json
import pathlib
import re
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
KERNELS = ("exp", "log", "inverse-normal", "normal-cdf")
FORMS = ("indirect", "direct", "scalar-inline")
RUNS = 5
PUBLISHED_VALUES = 1 << 20
VALIDITY = 0.03
NAME = re.compile(r"^simd-call-(?P<kernel>[a-z-]+?)-(?P<form>indirect|direct|scalar-inline)-\d{8}T\d{6}Z\.txt$")


class Refused(Exception):
    pass


def sections(text):
    """The header lines as a dict, and each section's body by name."""
    header, bodies, current = {}, {}, None
    for line in text.splitlines():
        if line.startswith("@section "):
            current = line[len("@section "):]
            if current in bodies:
                raise Refused(f"section {current} twice")
            bodies[current] = []
        elif current is None:
            key, sep, value = line.partition(": ")
            if sep:
                header[key] = value
        else:
            bodies[current].append(line)
    return header, {name: "\n".join(lines) for name, lines in bodies.items()}


def number(header, key, path):
    try:
        value = int(header[key])
    except (KeyError, ValueError):
        raise Refused(f"{path.name}: no whole {key}") from None
    if value <= 0:
        raise Refused(f"{path.name}: {key} is not positive")
    return value


def benchmark_names(bodies, path):
    try:
        runs = json.loads(bodies["benchmark_json"])["benchmarks"]
    except (KeyError, ValueError, TypeError):
        raise Refused(f"{path.name}: no readable benchmark_json") from None
    return runs, {run.get("run_name", "").split("/")[0] for run in runs}


def diagnosis_run(path, kernel, form):
    header, bodies = sections(path.read_text(encoding="utf-8"))
    if header.get("reportable") != "no":
        raise Refused(f"{path.name}: a diagnosis file must be reportable: no")
    _, names = benchmark_names(bodies, path)
    if names != {f"simd-call.{kernel}-{form}"}:
        raise Refused(f"{path.name}: times {sorted(names)}, not simd-call.{kernel}-{form} alone")
    body = bodies.get("simd_call_diagnosis", "")
    values = re.search(r"^values per call: (\d+)$", body, re.MULTILINE)
    if values is None:
        raise Refused(f"{path.name}: no values per call")
    checks = re.findall(r"^check \S+-bits: (\S+?),", body, re.MULTILINE)
    if len(checks) != 2 * len(KERNELS):
        raise Refused(f"{path.name}: {len(checks)} bit checks, not {2 * len(KERNELS)}")
    calls = number(header, "repetitions", path) * number(header, "batches_per_repetition", path)
    cycles = number(header, "perf_cycles", path)
    return {
        "per_value": cycles / (calls * int(values.group(1))),
        "bits": all(c == "pass" for c in checks) and header.get("call_diagnosis_check") == "pass",
    }


def published_row(directory, kernel):
    found = sorted(directory.glob(f"simd-math-{kernel}-scalar-*.txt"))
    if len(found) != 1:
        raise Refused(f"{len(found)} published simd-math-{kernel}-scalar files, not 1")
    path = found[0]
    header, bodies = sections(path.read_text(encoding="utf-8"))
    if header.get("reportable") != "yes":
        raise Refused(f"{path.name}: not a reportable file")
    runs, _ = benchmark_names(bodies, path)
    cv = [
        run["real_time"]
        for run in runs
        if run.get("aggregate_name") == "cv"
        and run.get("run_name", "").startswith(f"simd-math.{kernel}-scalar/")
    ]
    if len(cv) != 1:
        raise Refused(f"{path.name}: {len(cv)} cv aggregates, not 1")
    calls = number(header, "repetitions", path) * number(header, "batches_per_repetition", path)
    per_value = number(header, "perf_cycles", path) / (calls * PUBLISHED_VALUES)
    return {"file": path.name, "cv": float(cv[0]), "per_value": per_value}


def collect(directory):
    runs = {(k, f): [] for k in KERNELS for f in FORMS}
    for path in sorted(directory.glob("simd-call-*.txt")):
        if path.name == "simd-call-summary.txt":
            continue
        match = NAME.match(path.name)
        if match is None or (match["kernel"], match["form"]) not in runs:
            raise Refused(f"{path.name}: not a diagnosis file name")
        runs[(match["kernel"], match["form"])].append(
            diagnosis_run(path, match["kernel"], match["form"])
        )
    return runs


def summary(iteration, published):
    runs = collect(iteration)
    if not any(runs.values()):
        return None
    for (kernel, form), found in runs.items():
        if len(found) != RUNS:
            raise Refused(f"{kernel} {form}: {len(found)} runs, not {RUNS}")
    lines = [
        "simd_call_verdict 1",
        "rule: |delta| <= 2 s, s = max(published cv, (max - min) / median of the indirect runs)",
        "columns: kernel | C indirect | C direct | C scalar-inline | C published | indirect over"
        " published - 1 | delta | published cv | indirect range | s | bound by | within | bits",
    ]
    valid, outside = True, []
    for kernel in KERNELS:
        row = published_row(published, kernel)
        c = {f: statistics.median(r["per_value"] for r in runs[(kernel, f)]) for f in FORMS}
        indirect = [r["per_value"] for r in runs[(kernel, "indirect")]]
        spread = (max(indirect) - min(indirect)) / c["indirect"]
        s = max(row["cv"], spread)
        bound = "published cv" if row["cv"] >= spread else "indirect range"
        delta = (c["indirect"] - c["scalar-inline"]) / c["indirect"]
        drift = c["indirect"] / row["per_value"] - 1.0
        bits = all(r["bits"] for f in FORMS for r in runs[(kernel, f)])
        within = abs(delta) <= 2.0 * s
        valid = valid and bits and abs(drift) <= VALIDITY
        if not within:
            outside.append(kernel)
        lines.append(
            f"{kernel} | {c['indirect']:.4f} | {c['direct']:.4f} | {c['scalar-inline']:.4f} | "
            f"{row['per_value']:.4f} | {100 * drift:+.3f}% | {100 * delta:+.3f}% | "
            f"{100 * row['cv']:.3f}% | {100 * spread:.3f}% | {100 * s:.3f}% | {bound} | "
            f"{'yes' if within else 'no'} | {'pass' if bits else 'FAILED'}"
        )
    for kernel in KERNELS:
        lines.append(f"published {kernel}: {published_row(published, kernel)['file']}")
    if not valid:
        verdict = "none: a validity condition failed (bits, or indirect not within 3% of published)"
    elif outside:
        verdict = "outside the spread on " + ", ".join(outside) + ": the bench is corrected"
    else:
        verdict = "within the spread on every kernel: the code stays"
    lines.append(f"verdict: {verdict}")
    return "\n".join(lines) + "\n"


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    parser.add_argument("--iteration", type=pathlib.Path, default=ROOT / "results/linux-zen1/iteration")
    parser.add_argument("--published", type=pathlib.Path, default=ROOT / "results/linux-zen1")
    parser.add_argument("--summary", type=pathlib.Path)
    args = parser.parse_args(argv)
    target = args.summary or args.iteration / "simd-call-summary.txt"
    try:
        text = summary(args.iteration, args.published)
    except Refused as error:
        print(f"simd_call_verdict: {error}", file=sys.stderr)
        return 2
    if args.check:
        if text is None and not target.exists():
            print("simd_call_verdict: no diagnosis files and no summary yet: nothing to check")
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
