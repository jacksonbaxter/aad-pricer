#!/usr/bin/env python3
"""Registration 2's figures (docs/REGISTERED-RUNS.md), from the wrapped runs of the reported
run's bench binaries and their plain twins in results/linux-zen1/counters/.

    python3 -I scripts/branch_counts.py [--write | --check] [--counters <dir>]
        [--published <dir>] [--iteration <dir>] [--summary <file>]

Files: br-<variant>-r<R>-<UTC stamp>.txt, each variant at 1 and at its registered repetitions,
and br-plain-<variant>-r<R>-<stamp>.txt for the registered twins; the summary is
branch-counts-summary.txt beside them, report sections in the results-file syntax. With neither
option the summary is printed; --write writes it; --check recomputes it and exits 1 if the
committed one differs in any byte, and, with no run and no summary in the folder, passes with a
line that says so in capitals.
The published per-kernel files of 8bb2116 are read from results/linux-zen1/replaced/.

Pairing: by file name, each variant's run at 1 repetition against its run at the higher. Every
figure: per call = (count at the higher - count at 1) / (difference in calls), calls being
repetitions x batches per repetition; per value (simd-math, values per call from the file) or per
path step (paths a call x steps, from the file); the miss rate, misses over branches; IPC, the
harness's instructions over its cycles of the higher run; the cross-check, the wrapper's
instructions per call over the harness's of the higher run, less 1; the wrapper's cost, the
higher run's mean manual time and cycles over its plain twin's, less 1, with both files' cv.
Addition A's remainder (a path step of aad4-asian12's price in the release-avx2 build, less the
generator block, the inverse normal and exp, each kernel less the call registration 1 measures)
is computed only if registration 1's summary is present and valid, and the summary says so
otherwise. Each prediction is judged held or missed, with its figure.

Refused, exit 2, nothing written: a multiplexed file; a pair whose files differ in anything but
repetitions and what a run measures (header times, counts, timer readings; sections of timings);
a twin that differs from its wrapped run so; a wrapped binary whose sha256 is not the registered
one; a missing run or twin; a file not reportable; a file in the folder that is no registered run,
or two of one run.
"""

import argparse
import hashlib
import importlib.util
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
SUMMARY = "branch-counts-summary.txt"
COMMIT = "8bb2116be2fb3a66129edff1e0b1d7b2e5efcb6c"
SHA = {
    ("simd", "avx2"): "c9ef476e943efcbbbb3efcd543e2ea6df280a739d097b5cd9f25a7b48c60f023",
    ("aad", "baseline"): "6a22e74d067677a0e85ec538437ad4a6bf802b84616a181d0098524d192ff9e2",
    ("aad", "avx2"): "1f1142acea10f59e31a2777b7567f35150c81b5f68cf68eeece830192e35c5d7",
}
WRAPPED = {"simd": "aadp_bench_simd", "aad": "aadp_bench_aad"}


def variant(name, workload, bench, build, batches, reps):
    return {"name": name, "workload": workload, "bench": bench, "build": build,
            "batches": batches, "reps": reps}  # fmt: skip


# id: the file-name stem's variant part.
VARIANTS = {
    "inverse-normal-scalar": variant("inverse-normal-scalar", "simd-math", "simd", "avx2", 50, 5),
    "inverse-normal-lanes-4": variant("inverse-normal-lanes-4", "simd-math", "simd", "avx2", 50, 5),
    "simd-european-scalar": variant("scalar", "simd-european", "simd", "avx2", 20, 5),
    "simd-european-lanes-4": variant("lanes-4", "simd-european", "simd", "avx2", 20, 5),
    "simd-barrier-onestep-scalar": variant("scalar", "simd-barrier-onestep", "simd", "avx2", 10, 5),
    "simd-barrier-onestep-lanes-4": variant("lanes-4", "simd-barrier-onestep", "simd", "avx2", 10, 5),
    "aad1-barrier-price": variant("price", "aad1-barrier", "aad", "baseline", 5, 3),
    "aad1-barrier-tape-record": variant("tape-record", "aad1-barrier", "aad", "baseline", 5, 3),
    "aad1-barrier-tape": variant("tape", "aad1-barrier", "aad", "baseline", 5, 3),
    "aad8-barrier-price": variant("price", "aad8-barrier", "aad", "baseline", 5, 3),
    "aad4-asian12-price": variant("price", "aad4-asian12", "aad", "baseline", 20, 3),
    "aad4-asian12-tape-record": variant("tape-record", "aad4-asian12", "aad", "baseline", 20, 3),
    "aad4-asian12-tape": variant("tape", "aad4-asian12", "aad", "baseline", 20, 3),
    "aad4-asian12-hand": variant("hand", "aad4-asian12", "aad", "baseline", 20, 3),
    # Addition A: the same four in the release-avx2 build.
    "aad4-asian12-avx2-price": variant("price", "aad4-asian12", "aad", "avx2", 20, 3),
    "aad4-asian12-avx2-tape-record": variant("tape-record", "aad4-asian12", "aad", "avx2", 20, 3),
    "aad4-asian12-avx2-tape": variant("tape", "aad4-asian12", "aad", "avx2", 20, 3),
    "aad4-asian12-avx2-hand": variant("hand", "aad4-asian12", "aad", "avx2", 20, 3),
}
TWINS = ("inverse-normal-scalar", "simd-barrier-onestep-scalar", "aad4-asian12-tape",
         "aad1-barrier-tape", "aad4-asian12-avx2-price")  # fmt: skip
FILE = re.compile(r"^br-(?P<plain>plain-)?(?P<id>[a-z0-9-]+?)-r(?P<reps>\d+)-\d{8}T\d{6}Z\.txt$")
# Header lines that record what a run measured or when, not what it ran.
VARYING = {
    "run_started_at", "measure_start", "measure_end", "frequency_khz", "perf_cycles",
    "perf_instructions", "perf_counters_note", "peak_rss_bytes", "timer_calibrated_hz",
    "timer_calibration_spread", "timer_granularity_ticks", "timer_min_delta_ticks",
    "timer_resolution_ns", "timer_read_cost_ns", "clock_resolution_ns", "repetitions",
}  # fmt: skip


def load_shared():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("report_summary", ROOT / "scripts" / "report_summary.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rs = load_shared()
Refused = rs.Refused


def identity(header, bodies, plain):
    """What must be the same between two runs of one variant but their repetitions."""
    kept = {k: v for k, v in header.items() if k not in VARYING}
    body = {}
    for name, text in bodies.items():
        if name == "benchmark_json" or name.startswith("histogram_"):
            continue
        if name == "branch_counters":
            if plain:
                continue
            text = "\n".join(line for line in text.split("\n") if not line.startswith("event "))
        # The wrapper may end the bench's last section with a blank line before its own.
        kept_lines = [line for line in text.split("\n") if not line.startswith("peak_rss")]
        body[name] = "\n".join(kept_lines).rstrip("\n")
    # Google Benchmark writes no aggregates for one repetition, so only the runs themselves count.
    names = {
        re.sub(r"/repeats:\d+", "", run.get("name", ""))
        for run in rs.benchmark_runs(bodies, "")
        if run.get("run_type") == "iteration"
    }
    return kept, body, names


def units_per_call(v, bodies, where):
    section = bodies.get(("simd_" if v["bench"] == "simd" else "aad_") + v["workload"], "")
    if v["workload"] == "simd-math":
        found = re.search(r"^values per call: (\d+)", section, re.MULTILINE)
        if found is None:
            raise Refused(f"{where}: no values per call")
        return int(found[1]), "value"
    if v["bench"] == "simd":
        paths = re.search(r"^paths: (\d+) in", section, re.MULTILINE)
        first = section.split("\n", 1)[0]
        dates = re.search(r"(\d+) dates", first)
        steps = 1 if "one exact GBM step" in first else int(dates[1]) if dates else None
    else:
        paths = re.search(r"^paths (\d+)$", section, re.MULTILINE)
        found = re.search(r"^steps (\d+)$", section, re.MULTILINE)
        steps = int(found[1]) if found else None
    if paths is None or steps is None:
        raise Refused(f"{where}: no paths or steps in the workload's section")
    return int(paths[1]) * steps, "path-step"


def read_run(path, vid, plain):
    where = path.name
    v = VARIANTS[vid]
    header, bodies = rs.sections(path.read_text(encoding="utf-8"), where)
    if header.get("reportable") != "yes":
        raise Refused(f"{where}: not a reportable file")
    if header.get("commit") != COMMIT or header.get("tree_state") != "exported":
        raise Refused(f"{where}: not the 8bb2116 export's run")
    if header.get("simd_cmake_target") != v["build"]:
        raise Refused(f"{where}: build {header.get('simd_cmake_target')}, not {v['build']}")
    if rs.whole(header, "batches_per_repetition", where) != v["batches"]:
        raise Refused(f"{where}: batches per repetition is not the registered {v['batches']}")
    runs = rs.benchmark_runs(bodies, where)
    full = f"{v['workload']}.{v['name']}"
    if rs.run_names(runs) != {full}:
        raise Refused(f"{where}: times {sorted(rs.run_names(runs))}, not {full} alone")
    run = {"path": path, "header": header, "id": vid, "plain": plain,
           "calls": rs.whole(header, "repetitions", where) * v["batches"],
           "cycles": rs.whole(header, "perf_cycles", where),
           "instructions": rs.whole(header, "perf_instructions", where),
           "identity": identity(header, bodies, plain)}  # fmt: skip
    # The mean and the cv exist only above one repetition; only the higher run and the twin need them.
    if run["calls"] > v["batches"]:
        run["mean"], run["cv"] = rs.aggregate(runs, full, "mean", where), rs.aggregate(runs, full, "cv", where)
    run["units"], run["unit"] = units_per_call(v, bodies, where)
    if plain:
        if "branch_counters" in bodies:
            raise Refused(f"{where}: a plain twin with a branch_counters section")
        return run
    fixed, run["events"] = rs.counters(bodies, where)
    if fixed.get("wrapped") != WRAPPED[v["bench"]]:
        raise Refused(f"{where}: wraps {fixed.get('wrapped')}, not {WRAPPED[v['bench']]}")
    if fixed.get("wrapped_sha256") != SHA[(v["bench"], v["build"])]:
        raise Refused(f"{where}: wrapped sha256 {fixed.get('wrapped_sha256')} is not the registered one")
    run["tool_commit"] = fixed.get("tool_commit", "")
    return run


def collect(directory):
    """Every file of the folder, by (plain, id, repetitions); refuses strays and doubles."""
    found, names = {}, []
    if not directory.is_dir():
        return found, names
    for path in sorted(directory.iterdir()):
        if path.name == SUMMARY:
            continue
        match = FILE.match(path.name)
        plain = bool(match and match["plain"])
        if match is None or match["id"] not in VARIANTS or (plain and match["id"] not in TWINS):
            raise Refused(f"{path.name}: not a registered run's file; nothing else may be in the folder")
        key = (plain, match["id"], int(match["reps"]))
        if key in found:
            raise Refused(f"{path.name}: a second file of one run; a withdrawn run is not filed")
        found[key] = read_run(path, match["id"], plain)
        names.append(path)
    return found, names


def complete(found):
    pairs, twins = {}, {}
    wanted = {(False, vid, r) for vid, v in VARIANTS.items() for r in (1, v["reps"])}
    wanted |= {(True, vid, VARIANTS[vid]["reps"]) for vid in TWINS}
    for key in sorted(wanted - set(found)):
        kind = "plain twin" if key[0] else "run"
        raise Refused(f"missing the {kind} {key[1]} at {key[2]} repetitions")
    extra = set(found) - wanted
    if extra:
        raise Refused(f"repetitions not registered: {sorted(extra)}")
    for vid, v in VARIANTS.items():
        low, high = found[(False, vid, 1)], found[(False, vid, v["reps"])]
        lk, lb, ln = low["identity"]
        hk, hb, hn = high["identity"]
        if lk != hk or lb != hb or ln != hn:
            raise Refused(f"{vid}: the runs at 1 and {v['reps']} repetitions differ in more than repetitions")
        pairs[vid] = (low, high)
    for vid in TWINS:
        twin, high = found[(True, vid, VARIANTS[vid]["reps"])], pairs[vid][1]
        tk, tb, tn = twin["identity"]
        hk, hb, hn = high["identity"]
        hb = {name: text for name, text in hb.items() if name != "branch_counters"}
        if tk != hk or tb != hb or tn != hn:
            raise Refused(f"{vid}: the plain twin differs from the wrapped run in more than the wrapper")
        twins[vid] = twin
    tools = {run["tool_commit"] for run in found.values() if not run["plain"]}
    if len(tools) != 1:
        raise Refused(f"the wrapped runs name {len(tools)} wrapper commits, not 1")
    return pairs, twins


def figures(pairs):
    out = {}
    for vid, (low, high) in pairs.items():
        per, calls = rs.per_call(low, high, vid)
        units = high["units"]
        harness = high["instructions"] / high["calls"]
        out[vid] = {"unit": high["unit"], "units": units, "calls": calls, "per_call": per,
                    "per_unit": {e: per[e] / units for e in rs.EVENTS},
                    "miss_rate": per["branch-misses"] / per["branches"],
                    "ipc": high["instructions"] / high["cycles"],
                    "harness_per_call": harness, "crosscheck": per["instructions"] / harness - 1.0,
                    "cycles_per_unit": high["cycles"] / high["calls"] / units}  # fmt: skip
    return out


def costs(pairs, twins):
    out = {}
    for vid, twin in twins.items():
        high = pairs[vid][1]
        out[vid] = {"wrapped_mean": high["mean"], "twin_mean": twin["mean"],
                    "time_cost": high["mean"] / twin["mean"] - 1.0,
                    "wrapped_cycles": high["cycles"], "twin_cycles": twin["cycles"],
                    "cycles_cost": high["cycles"] / twin["cycles"] - 1.0,
                    "wrapped_cv": high["cv"], "twin_cv": twin["cv"],
                    "twin_cycles_per_unit": twin["cycles"] / twin["calls"] / twin["units"]}  # fmt: skip
    return out


def published_per_value(directory, stem, values_pattern):
    """Cycles a unit of the published per-kernel file of the reported run at 8bb2116: the one
    the counted runs are of, whatever later runs of the same step sit beside it."""
    found = []
    for path in sorted(directory.glob(f"simd-math-{stem}-scalar-*.txt")):
        header, bodies = rs.sections(path.read_text(encoding="utf-8"), path.name)
        if header.get("commit") == COMMIT:
            found.append((path, header, bodies))
    if len(found) != 1:
        raise Refused(f"{len(found)} published simd-math-{stem}-scalar files of 8bb2116, not 1")
    path, header, bodies = found[0]
    where = path.name
    match = re.search(values_pattern, bodies.get("simd_simd-math", ""), re.MULTILINE)
    if header.get("reportable") != "yes" or match is None:
        raise Refused(f"{where}: not reportable, or no count a call")
    calls = rs.whole(header, "repetitions", where) * rs.whole(header, "batches_per_repetition", where)
    return rs.whole(header, "perf_cycles", where) / (calls * int(match[1])), where


def remainder(cost, iteration, published):
    """Addition A's remainder, or the reason it is not computed."""
    path = iteration / "simd-call-summary.txt"
    if not path.exists():
        return None, "registration-1-summary-absent"
    text = path.read_text(encoding="utf-8")
    try:
        verdict = rs.read_table(text, "simd_call_verdict")["all"]
        kernels = rs.read_table(text, "simd_call_kernels")
    except (Refused, KeyError, ValueError):
        return None, "registration-1-summary-unreadable"
    if verdict.get("valid") != "yes":
        return None, "registration-1-summary-not-valid"
    call = {k: float(kernels[k]["c_indirect"]) - float(kernels[k]["c_scalar_inline"])
            for k in ("exp", "inverse-normal")}  # fmt: skip
    generator, _ = published_per_value(published, "philox", r"^philox: (\d+) Philox4x32-10 blocks a call")
    inv, _ = published_per_value(published, "inverse-normal", r"^values per call: (\d+)")
    exp, _ = published_per_value(published, "exp", r"^values per call: (\d+)")
    price = cost["aad4-asian12-avx2-price"]["twin_cycles_per_unit"]
    parts = {"price": price, "generator": generator, "inverse_normal": inv,
             "inverse_normal_call": call["inverse-normal"], "exp": exp, "exp_call": call["exp"]}  # fmt: skip
    parts["remainder"] = price - generator - (inv - call["inverse-normal"]) - (exp - call["exp"])
    return parts, "computed"


def prediction(key, figure, low, high, strict_high=False):
    held = (low is None or figure >= low) and (high is None or (figure < high if strict_high else figure <= high))
    return key, figure, low, high, held


def predictions(fig, cost, rest):
    m = {vid: f["per_unit"]["branch-misses"] for vid, f in fig.items()}
    sweep = {w: (fig[f"{w}-tape"]["per_unit"]["branch-misses"] - fig[f"{w}-tape-record"]["per_unit"]["branch-misses"])
             for w in ("aad1-barrier", "aad4-asian12")}  # fmt: skip
    low_price = min(m["aad1-barrier-price"], m["aad8-barrier-price"])
    if low_price <= 0.0:
        raise Refused("a barrier price variant with no mispredicted branch: no ratio")
    ratio = max(m["aad1-barrier-price"], m["aad8-barrier-price"]) / low_price
    out = [
        prediction("inverse-normal-scalar.misses", m["inverse-normal-scalar"], 0.25, 0.40),
        prediction("inverse-normal-lanes-4.misses", m["inverse-normal-lanes-4"], None, 0.01, True),
        prediction("simd-european-scalar.misses", m["simd-european-scalar"], 0.25, 0.45),
        prediction("simd-european-lanes-4.misses", m["simd-european-lanes-4"], None, 0.02, True),
        prediction("simd-barrier-onestep-scalar.misses", m["simd-barrier-onestep-scalar"], 0.3, 0.8),
        prediction("simd-barrier-onestep-lanes-4.misses", m["simd-barrier-onestep-lanes-4"], None, 0.02, True),
        prediction("aad1-barrier-price.misses", m["aad1-barrier-price"], 0.3, 0.9),
        prediction("aad8-barrier-price.misses", m["aad8-barrier-price"], 0.3, 0.9),
        prediction("barrier-price.misses-ratio", ratio, None, 1.5),
        prediction("aad1-barrier.sweep-misses", sweep["aad1-barrier"], 0.01, 0.06),
        prediction("aad4-asian12.sweep-misses", sweep["aad4-asian12"], 0.04, 0.15),
    ]
    bounds = {"price": (0.8, 1.3), "hand": (0.8, 1.3), "tape-record": (1.0, 2.0), "tape": (1.0, 2.0)}
    out += [prediction(f"aad4-asian12-{v}.ipc", fig[f"aad4-asian12-{v}"]["ipc"], *b) for v, b in bounds.items()]
    avx2 = {"price": (0.7, 1.2), "hand": (0.7, 1.2), "tape-record": (0.9, 1.8), "tape": (0.9, 1.8)}
    out += [prediction(f"aad4-asian12-avx2-{v}.ipc", fig[f"aad4-asian12-avx2-{v}"]["ipc"], *b) for v, b in avx2.items()]
    out += [prediction(f"{vid}.crosscheck", abs(f["crosscheck"]), None, 0.005) for vid, f in fig.items()]
    out += [prediction(f"{vid}.wrapper-cost", c["time_cost"], None, 0.01, True) for vid, c in cost.items()]
    if rest is not None:
        out.append(prediction("aad4-asian12-avx2-price.remainder", rest["remainder"], 30.0, 90.0))
    return out


def bound_cell(value):
    return "none" if value is None else rs.real_cell(value)


def render(found_paths, fig, cost, rest, status, judged, tool_commit):
    r = rs.real_cell
    digest = hashlib.sha256()
    for path in found_paths:
        digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).hexdigest().encode() + b"\n")
    header = [("summary", "branch_counts 1"), ("summary_tool", "scripts/branch_counts.py"),
              ("registration", "docs/REGISTERED-RUNS.md, 2, with its additions"),
              ("inputs", f"{len(found_paths)} files of this folder"),
              ("inputs_sha256", digest.hexdigest()), ("wrapper_commit", tool_commit),
              ("remainder", status)]  # fmt: skip
    rows = []
    for vid, f in fig.items():
        p, u = f["per_call"], f["per_unit"]
        rows.append((vid, [f["unit"], str(f["units"]), str(f["calls"]), r(p["instructions"]), r(p["branches"]),
                           r(p["branch-misses"]), r(u["instructions"]), r(u["branches"]), r(u["branch-misses"]),
                           r(f["miss_rate"]), r(f["ipc"]), r(f["cycles_per_unit"]), r(f["harness_per_call"]),
                           r(f["crosscheck"])]))  # fmt: skip
    columns = [("unit", "text", "none"), ("units_per_call", "integer", "count"), ("calls", "integer", "count"),
               ("instructions_per_call", "real", "count"), ("branches_per_call", "real", "count"),
               ("misses_per_call", "real", "count"), ("instructions", "real", "count/unit"),
               ("branches", "real", "count/unit"), ("misses", "real", "count/unit"), ("miss_rate", "real", "none"),
               ("ipc", "real", "none"), ("cycles", "real", "cycles/unit"),
               ("harness_instructions_per_call", "real", "count"), ("crosscheck", "real", "none")]  # fmt: skip
    tables = [rs.table("branch_counts", "Per variant: counts a call by difference, per value or path step, miss rate, IPC and the cross-check",
                       columns, rows)]  # fmt: skip
    cost_rows = [(vid, [r(c["wrapped_mean"]), r(c["twin_mean"]), r(c["time_cost"]), str(c["wrapped_cycles"]),
                        str(c["twin_cycles"]), r(c["cycles_cost"]), r(c["wrapped_cv"]), r(c["twin_cv"])])
                 for vid, c in cost.items()]  # fmt: skip
    tables.append(rs.table("branch_counts_wrapper_cost", "The wrapper's cost: the wrapped run against its plain twin",
                           [("wrapped_mean", "real", "ns"), ("twin_mean", "real", "ns"), ("time_cost", "real", "none"),
                            ("wrapped_cycles", "integer", "cycles"), ("twin_cycles", "integer", "cycles"),
                            ("cycles_cost", "real", "none"), ("wrapped_cv", "real", "none"),
                            ("twin_cv", "real", "none")], cost_rows, timing=True))  # fmt: skip
    tables.append(rs.table("branch_counts_remainder_status", "Whether the remainder of addition A was computed",
                           [("computed", "text", "none"), ("reason", "text", "none")],
                           [("remainder", ["yes" if rest else "no", status])]))  # fmt: skip
    if rest is not None:
        keys = ("price", "generator", "inverse_normal", "inverse_normal_call", "exp", "exp_call", "remainder")
        tables.append(rs.table("branch_counts_remainder", "A path step of the price in the release-avx2 build, less its kernels as timed alone",
                               [(k, "real", "cycles") for k in keys],
                               [("aad4-asian12-avx2.price", [r(rest[k]) for k in keys])], timing=True))  # fmt: skip
    tables.append(rs.table("branch_counts_predictions", "Each registered prediction, held or missed, with its figure",
                           [("figure", "real", "none"), ("low", "text", "none"), ("high", "text", "none"),
                            ("held", "text", "none")],
                           [(k, [r(fv), bound_cell(lo), bound_cell(hi), "held" if h else "missed"])
                            for k, fv, lo, hi, h in judged]))  # fmt: skip
    return rs.summary_file(header, tables)


def summary(counters, published, iteration):
    found, paths = collect(counters)
    if not found:
        return None
    pairs, twins = complete(found)
    fig, cost = figures(pairs), costs(pairs, twins)
    rest, status = remainder(cost, iteration, published)
    tool = next(run["tool_commit"] for run in found.values() if not run["plain"])
    return render(paths, fig, cost, rest, status, predictions(fig, cost, rest), tool)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    parser.add_argument("--counters", type=pathlib.Path, default=ROOT / "results/linux-zen1/counters")
    parser.add_argument("--published", type=pathlib.Path, default=ROOT / "results/linux-zen1/replaced")
    parser.add_argument("--iteration", type=pathlib.Path, default=ROOT / "results/linux-zen1/iteration")
    parser.add_argument("--summary", type=pathlib.Path)
    args = parser.parse_args(argv)
    target = args.summary or args.counters / SUMMARY
    try:
        text = summary(args.counters, args.published, args.iteration)
    except Refused as error:
        print(f"branch_counts: refused: {error}", file=sys.stderr)
        return 2
    if args.check:
        if text is None and not target.exists():
            print(f"branch_counts: NO FILES YET: {args.counters.name}/ holds no run and no summary; "
                  "nothing was computed and nothing here is a result")  # fmt: skip
            return 0
        committed = target.read_text(encoding="utf-8") if target.exists() else None
        if committed != text:
            print(f"branch_counts: {target.name} is not what the files give", file=sys.stderr)
            return 1
        print(f"branch_counts: {target.name} matches the files")
        return 0
    if text is None:
        print("branch_counts: no runs in the folder", file=sys.stderr)
        return 2
    if args.write:
        target.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
