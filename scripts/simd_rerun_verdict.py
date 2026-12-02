#!/usr/bin/env python3
"""Registration 5's bands, figures seen, predictions and verdicts (docs/REGISTERED-RUNS.md, 5),
from one host's files of the corrected aadp_bench_simd run, its step record, its vectorisation
record and the published files of 8bb2116. Written before the run; no figure of it shaped this.

    python3 -I scripts/simd_rerun_verdict.py --host <linux-zen1|mac-m4max> [--write | --check]
        [--run <dir>] [--published <dir>] [--records <dir>] [--steps <file>] [--summary <file>]
        [--seen <file>]

Defaults (DEFAULTS below): the run's files are the simd- files directly in results/<host>/ whose
commit is not 8bb2116's; they must hold one commit, the run's. The published files are 8bb2116's
simd- files in results/<host>/replaced/ and, where a stem is absent there, at the top level; a stem
in both is refused. The step record is the one results/<host>/records/simd-rerun-steps-<stamp>.txt
of the run's commit, the vectorisation record the one results/<host>/records/simd-vectorisation-
<stamp>.txt whose binary sha256 is the step record's, the summary
results/<host>/records/simd-rerun-summary.txt, and the figures seen on linux-zen1 the diagnosis's
results/linux-zen1/iteration/simd-call-summary.txt, table report_simd_call_kernels. With neither
option the summary is printed; --write writes it; --check recomputes it and exits 1 if the committed
one differs in any byte, and passes with a line saying so in capitals when there is no file of the
run and no summary.

The run: the 32 steps of the entry, each once, unless the step record says the step was
withdrawn: then its file is absent and its rows are reported withdrawn with the step's reason, not
judged. 29 are of the first build; the last 3 (<workload>-scalar-vectorisers-off) are of the second
build, the same commit and preset with both vectorisers off, each timing its workload's scalar row
alone. The header has no build-name key: the files' cxx_flags tell the builds apart. Every first-build
file has the same cxx_flags F, without -fno-vectorize or -fno-slp-vectorize; every second-build file
F followed by " -fno-vectorize -fno-slp-vectorize"; every file the first build's compiler_id,
compiler_version, build_type, simd_cmake_target, simd_target, commit and host_label. Each file: the
host's, reportable, the entry's batches and 5 repetitions, every check line passed, the novec and
plain bit checks present. The step record: 32 steps; the binary's sha256 the same before the first
step and after the last, and the second build's binary (second_binary, second_binary_sha256_before,
second_binary_sha256_after) the same and not the first's; every step in order, a step that ran with
exit 0 and its file stamped within it, on linux-zen1 no step that ran with the measured core's
sibling more than 2% busy. Anything else is refused: exit 2, one line, nothing written.

The second build's record: the one records/unit-vectorisation-pricer-<stamp>.txt of the run's commit
whose binary sha256 is the step record's second; two refused. Its three rows are published only if it
is there, of the host, and shows no vectorised loop (unit_vectorised_loops: the one row none) and no
straight-line site (unit_slp: the one row site.0); otherwise they are not published and every figure
that reads one is not judged, with the reason. They are judged against the first build's scalar rows
with the pair band, on the gap over the larger: equal, or slower (gap beyond the band), with the
expected size of the slowdown (vectorisers-off over as-built less 1) reported inside or outside, not
judged. SIMD-1's pricing ratios: the first build's scalar mean over its widest lanes' mean, from one
file (as built), and the second build's scalar mean over the same lanes' mean (two binaries). The
records' straight-line tables (simd_slp, pricer_slp, unit_slp) are read and printed; nothing is
judged from them but the second build's publication.

Figures, unrounded until printed (4 significant digits): cycles a value (or byte) of a per-kernel
file, perf_cycles / (repetitions x batches x values or bytes a call); a row's manual time, the
mean over the repetitions, and its cv. A row is unsteady at cv >= 0.05. Unchanged rows (pricing,
lanes, philox-plain under its predecessor's name philox-scalar, xoshiro256++): difference =
new / published - 1, band 0.03 if the published cv < 0.01, max(0.03, 2 x cv) up to 0.05, none
from 0.05; inside when |difference| <= band. Seen (linux-zen1): novec against the diagnosis's
scalar-inline, plain against direct, indirect against indirect, 5%. Predictions: indirect against
the published scalar per-kernel file within 3% (mac-m4max only); two rows equal when
|a - b| < band x max(a, b), and a direction met when the difference beyond that band has the
predicted sign, band = max(0.03, 2 x the larger cv). RNG-4 (47 cycles a value) and RNG-1 (3.6 cycles
a byte) on novec's cycles, met when at or below; plain beside; when they fall on both sides the
verdict is novec's. SIMD-1 as the results pages compute the published ratios: in the unfiltered
simd-math file, the mean manual time of novec, of plain (where its loop is vectorised) and of one
lane, each over the widest lanes'. A vectorisation record that is absent, of another binary, or
says a novec loop is vectorised (refused) leaves novec and plain rows unpublished and the verdicts
that read them not judged, each saying why; it is not an exit 2. Exit codes: 0 done, 1 --check
found a difference, 2 refused.
"""

import argparse
import hashlib
import importlib.util
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
HOSTS = {"linux-zen1": 4, "mac-m4max": 2}  # host: the widest lanes timed
# Every path the script reads or writes, by default; {host} is the --host.
DEFAULTS = {
    "run": "results/{host}",
    "published": "results/{host}/replaced",
    "records": "results/{host}/records",
    "summary": "results/{host}/records/simd-rerun-summary.txt",
    "seen": "results/linux-zen1/iteration/simd-call-summary.txt",
}
PUBLISHED_COMMIT = "8bb2116be2fb3a66129edff1e0b1d7b2e5efcb6c"
KERNELS = ("exp", "log", "inverse-normal", "normal-cdf")
FORMS = ("novec", "plain", "indirect")
WORKLOADS = {"simd-european": 20, "simd-asian252": 5, "simd-barrier-onestep": 10, "simd-math": 50}
REPETITIONS = 5
# Rows renamed under registration 5, same code: the new variant and the name it was published as.
SUCCESSORS = {"philox-plain": "philox-scalar"}
RENAMED = {old: new for new, old in SUCCESSORS.items()}
# Variants whose code changed: never compared with a row of 8bb2116 (but see the Mac prediction),
# and the published names retired with them.
CHANGED = {f"{k}-{f}" for k in KERNELS for f in FORMS} | {"philox-novec"}
RETIRED = {f"{k}-scalar" for k in KERNELS}
UNSTEADY = 0.05
BAND_FLOOR = 0.03
BAND_QUIET = 0.01
NO_BAND = 0.05
SEEN_BAND = 0.05
PREDICTED_BAND = 0.03
SIBLING_BUSY = 0.02
TARGETS = {"RNG-4": ("inverse-normal", 47.0), "RNG-1": ("philox", 3.6)}
# The diagnosis's column for each form (results/linux-zen1/iteration/simd-call-summary.txt).
SEEN_COLUMNS = {"novec": "c_scalar_inline", "plain": "c_direct", "indirect": "c_indirect"}
# What the entry says the second compile's record showed ("Seen before this entry"), per host:
# loop: {column: value}. The measured build's record is compared with it, loop by loop.
INVERSE_NORMAL_HELPER = "aadp::math::inverse_normal_detail::SelectForm"
# The second build: the same commit and preset with both vectorisers off; its three steps time each
# pricing workload's scalar row alone. Its files carry the first build's cxx_flags followed by these.
SECOND_SUFFIX = "-scalar-vectorisers-off"
OFF_FLAGS = ("-fno-vectorize", "-fno-slp-vectorize")
SAME_KEYS = ("compiler_id", "compiler_version", "build_type", "simd_cmake_target", "simd_target", "commit", "host_label")
PRICING = ("simd-european", "simd-asian252", "simd-barrier-onestep")
SECOND_STEMS = [f"{w}{SECOND_SUFFIX}" for w in PRICING]
UNIT = "src/pricer/pricer.cpp"
# The entry's predictions for the second build's scalar row against the first build's, per host:
# workload: (equal | slower | none, the expected size of slower as (low, high) or None).
SECOND_PREDICTIONS = {
    "mac-m4max": {"simd-european": ("equal", None), "simd-asian252": ("equal", None), "simd-barrier-onestep": ("none", None)},
    "linux-zen1": {"simd-european": ("equal", None), "simd-asian252": ("slower", (0.05, 0.20)),
                   "simd-barrier-onestep": ("slower", (0.03, 0.20))},
}  # fmt: skip


# Each prediction of the entry, by host: blind, or not blind (it follows from committed rows seen
# before the entry). Outcomes are reported in these two groups, never as one total. (id, host,
# group, table, row keys or "*" for every row); "-" for an id the script computes nothing for.
LIN, MAC = ("linux-zen1",), ("mac-m4max",)
BOTH = LIN + MAC
PREDICTION_GROUPS = [
    ("lin-indirect-seen", LIN, "not-blind", "rerun_forms_seen", tuple(f"{k}-indirect" for k in KERNELS)),
    ("lin-plain-seen", LIN, "not-blind", "rerun_forms_seen", tuple(f"{k}-plain" for k in KERNELS)),
    ("lin-novec-seen", LIN, "not-blind", "rerun_forms_seen", tuple(f"{k}-novec" for k in KERNELS)),
    ("lin-diagnosis-loops", LIN, "not-blind", "-", ()),
    ("mac-indirect-published", MAC, "not-blind", "rerun_forms_predicted",
     tuple(f"{k}-indirect-vs-published" for k in ("exp", "inverse-normal", "normal-cdf"))),
    ("mac-novec-below-indirect", MAC, "blind", "rerun_forms_predicted",
     tuple(f"{k}-novec-below-indirect" for k in ("exp", "log", "inverse-normal"))),
    # The record decides which of the two a kernel's plain row is predicted to be; both are blind.
    # With no record the row is <k>-plain-and-novec, not judged: counted with the first.
    ("mac-plain-below-novec", MAC, "blind", "rerun_forms_predicted",
     tuple(f"{k}-plain-{p}" for k in KERNELS for p in ("below-novec", "and-novec"))),
    ("mac-plain-equals-novec", MAC, "blind", "rerun_forms_predicted", tuple(f"{k}-plain-equals-novec" for k in KERNELS)),
    ("lin-philox-novec-above-plain", LIN, "blind", "rerun_forms_predicted", ("philox-novec-above-plain",)),
    ("mac-philox-plain-equals-novec", MAC, "blind", "rerun_forms_predicted",
     ("philox-plain-equals-novec", "philox-plain-and-novec")),
    ("mac-voff-european", MAC, "blind", "rerun_vectorisers_off", ("simd-european",)),
    ("mac-voff-asian252", MAC, "blind", "rerun_vectorisers_off", ("simd-asian252",)),
    ("lin-voff-european", LIN, "blind", "rerun_vectorisers_off", ("simd-european",)),
    ("lin-voff-asian252", LIN, "blind", "rerun_vectorisers_off", ("simd-asian252",)),
    ("lin-voff-barrier", LIN, "blind", "rerun_vectorisers_off", ("simd-barrier-onestep",)),
    ("unchanged-rows", BOTH, "not-blind", "rerun_unchanged", "*"),
    ("record-as-registered", BOTH, "not-blind", "rerun_record", "*"),
    ("lin-rng4", LIN, "not-blind", "rerun_verdicts", ("RNG-4",)),
    ("mac-rng4", MAC, "not-blind", "rerun_verdicts", ("RNG-4",)),
    ("mac-rng1", MAC, "not-blind", "rerun_verdicts", ("RNG-1",)),
    ("lin-rng1", LIN, "blind", "rerun_verdicts", ("RNG-1",)),
    ("lin-simd1-kernels", LIN, "not-blind", "rerun_simd1", KERNELS),
]  # fmt: skip
GROUPS = ("blind", "not-blind")
# Each table that holds predictions: the column of its outcome (None: ratios, reported, no outcome).
OUTCOME_COLUMN = {"rerun_forms_seen": "result", "rerun_forms_predicted": "result", "rerun_vectorisers_off": "result",
                  "rerun_unchanged": "result", "rerun_record": "as_registered", "rerun_verdicts": "verdict",
                  "rerun_simd1": None}  # fmt: skip
MET, MISSED = {"met", "inside", "same"}, {"missed", "outside", "differs"}
# Rows of prediction tables that are not predictions: the entry predicts nothing for them.
NOT_PREDICTED = {"not-predicted", "no-prediction"}


def as_registered(lanes, host):
    expected = {f"{k}-novec": {"vectorised": "no"} for k in KERNELS}
    for k in KERNELS:
        wide = k in ("exp", "log")
        expected[f"{k}-plain"] = {"vectorised": "yes", "width": str(lanes)} if wide else {"vectorised": "no"}
    for f in ("novec", "plain"):
        expected[f"normal-cdf-{f}"]["inlined"] = "no"
        expected[f"inverse-normal-{f}"].update(inlined="no", out_of_line=INVERSE_NORMAL_HELPER)
    expected["philox-novec"] = {"vectorised": "no", "inlined": "yes"}
    expected["philox-plain"] = {"vectorised": "yes", "width": "4"} if host == "linux-zen1" else {"vectorised": "no"}
    expected["philox-plain"]["inlined"] = "yes"
    return expected


LOOPS = [f"{k}-{f}" for k in KERNELS for f in FORMS] + ["philox-novec", "philox-plain", "xoshiro256pp-scalar"]
RECORD_COLUMNS = ("vectorised", "width", "inlined", "out_of_line")
STAMP = r"(?P<stamp>\d{8}T\d{6}Z)"
RUN_FILE = re.compile(r"^(?P<stem>simd-[a-z0-9-]+?)-" + STAMP + r"\.txt$")
STEPS_FILE = re.compile(r"^simd-rerun-steps-" + STAMP + r"\.txt$")
RECORD_FILE = re.compile(r"^simd-vectorisation-" + STAMP + r"\.txt$")
UNIT_RECORD_FILE = re.compile(r"^unit-vectorisation-pricer-" + STAMP + r"\.txt$")


def load_shared():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("report_summary", ROOT / "scripts" / "report_summary.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rs = load_shared()
Refused = rs.Refused


def first_stems(lanes):
    """The entry's 29 steps of the first build, in order."""
    wide = f"lanes-{lanes}"
    kernels = [f"simd-math-{k}-{v}" for k in KERNELS for v in (*FORMS, "lanes-1", wide)]
    rng = [f"simd-math-philox-{v}" for v in ("novec", "plain", "lanes-1", wide)] + ["simd-math-xoshiro256pp-scalar"]
    return list(WORKLOADS) + kernels + rng


def stems(lanes):
    """The entry's 32 steps, in order: the first build's 29, then the second build's 3."""
    return first_stems(lanes) + SECOND_STEMS


def workload_of(stem):
    if stem in SECOND_STEMS:
        return stem[: -len(SECOND_SUFFIX)]
    return stem if stem in WORKLOADS else "simd-math"


def variant_of(stem):
    """A per-kernel file's one variant, or None for a workload's file (whole, or the second build's)."""
    return None if stem in WORKLOADS or stem in SECOND_STEMS else stem[len("simd-math-"):]


def cell(value):
    """A figure as printed: 4 significant digits, in report.hpp's one spelling."""
    return rs.real_cell(float(f"{value:.4g}"))


def maybe(value):
    return "none" if value is None else cell(value)


def real(text):
    """A real cell's value, if `text` is one in report.hpp's spelling; else None."""
    try:
        value = float(text)
        return value if rs.real_cell(value) == text else None
    except (ValueError, Refused):
        return None


def header_of(path):
    return rs.sections(path.read_text(encoding="utf-8"), path.name)


def stamped(path, host, commit, published):
    """One stamped file: its rows' mean and cv, and a per-kernel file's cycles a value or byte."""
    header, bodies = header_of(path)
    stem = RUN_FILE.match(path.name)["stem"]
    workload = workload_of(stem)
    where = path.name
    if header.get("host_label") != host:
        raise Refused(f"{where}: host_label {header.get('host_label')}, not {host}")
    if header.get("commit") != commit:
        raise Refused(f"{where}: commit {header.get('commit')}, not {commit}")
    if header.get("reportable") != "yes":
        raise Refused(f"{where}: not reportable")
    for key, wanted in (("repetitions", REPETITIONS), ("batches_per_repetition", WORKLOADS[workload])):
        if rs.whole(header, key, where) != wanted:
            raise Refused(f"{where}: {key} {header[key]}, not {wanted}")
    body = bodies.get(f"simd_{workload}")
    if body is None:
        raise Refused(f"{where}: no simd_{workload} section")
    if not published:
        if header.get("simd_check") != "pass":
            raise Refused(f"{where}: simd_check {header.get('simd_check')}")
        found = dict(re.findall(r"^check (\S+): (\S+?),", body, re.MULTILINE))
        for name, result in found.items():
            if result != "pass":
                raise Refused(f"{where}: check {name}: {result}")
        if workload == "simd-math":
            for name in [f"{k}-{f}-bits" for k in (*KERNELS, "philox") for f in ("novec", "plain")]:
                if name == "philox-plain-bits":
                    continue  # philox-plain is PhiloxScalar itself, the reference of every Philox check
                if name not in found:
                    raise Refused(f"{where}: no check {name}")
        elif not found:
            raise Refused(f"{where}: no check line")
    runs = rs.benchmark_runs(bodies, where)
    rows = {}
    for name in sorted(rs.run_names(runs)):
        prefix = f"{workload}."
        if not name.startswith(prefix):
            raise Refused(f"{where}: a row {name} of another workload")
        variant = name[len(prefix):]
        rows[variant] = {"mean": rs.aggregate(runs, name, "mean", where), "cv": rs.aggregate(runs, name, "cv", where)}
    variant = variant_of(stem)
    figures = {"file": path.name, "path": path, "stem": stem, "rows": rows, "cycles": None, "unit": None,
               "header": header}  # fmt: skip
    if stem in SECOND_STEMS and set(rows) != {"scalar"}:
        raise Refused(f"{where}: times {sorted(rows)}, not {workload}.scalar alone")
    if variant is not None:
        if set(rows) != {variant}:
            raise Refused(f"{where}: times {sorted(rows)}, not {variant} alone")
        if variant.startswith(("philox", "xoshiro")):
            unit = re.search(rf"^{variant.split('-')[0]}: .*?(\d+) bytes a call", body, re.MULTILINE)
            figures["unit"] = "cycles/byte"
        else:
            unit = re.search(r"^values per call: (\d+)", body, re.MULTILINE)
            figures["unit"] = "cycles/value"
        if unit is None:
            raise Refused(f"{where}: no values or bytes a call")
        calls = rs.whole(header, "repetitions", where) * rs.whole(header, "batches_per_repetition", where)
        figures["cycles"] = rs.whole(header, "perf_cycles", where) / (calls * int(unit[1]))
    return figures


def run_files(directory, lanes):
    """The run's files by stem, and its commit; None if there is no file of the run."""
    found, commits = {}, set()
    if not directory.is_dir():
        return found, None
    for path in sorted(p for p in directory.iterdir() if p.is_file() and p.name.startswith("simd-")):
        match = RUN_FILE.match(path.name)
        commit = header_of(path)[0].get("commit") if match else None
        if commit == PUBLISHED_COMMIT:
            continue
        if match is None or match["stem"] not in stems(lanes):
            raise Refused(f"{path.name}: not a step of the run; nothing else of its commit may be here")
        if match["stem"] in found:
            raise Refused(f"{match['stem']}: two files")
        found[match["stem"]] = path
        commits.add(commit)
    if len(commits) > 1:
        raise Refused(f"the run's files hold two commits or more: {sorted(c or 'none' for c in commits)}")
    return found, (commits.pop() if commits else None)


def published_files(replaced, top, host):
    """8bb2116's simd- files by stem: replaced/ first, else the top level; a stem in both refused."""
    found = {}
    for directory in (replaced, top):
        if not directory.is_dir():
            continue
        here = {}
        for path in sorted(p for p in directory.iterdir() if p.is_file() and p.name.startswith("simd-")):
            match = RUN_FILE.match(path.name)
            if match is None or header_of(path)[0].get("commit") != PUBLISHED_COMMIT:
                continue
            if match["stem"] in here:
                raise Refused(f"{match['stem']}: two published files in {directory.name}")
            here[match["stem"]] = path
        for stem, path in here.items():
            if stem in found:
                raise Refused(f"{stem}: published in both {replaced.name}/ and the top level")
            found[stem] = path
    return {stem: stamped(path, host, PUBLISHED_COMMIT, True) for stem, path in found.items()}


def step_record(path, host, commit, lanes):
    header, _ = header_of(path)
    where = path.name
    if header.get("record") != "simd-rerun-steps 1":
        raise Refused(f"{where}: not a step record")
    if header.get("host_label") != host or header.get("commit") != commit:
        raise Refused(f"{where}: of {header.get('host_label')} at {header.get('commit')}, not the run's")
    before, after = header.get("binary_sha256_before"), header.get("binary_sha256_after")
    if not before or not re.fullmatch(r"[0-9a-f]{64}", before):
        raise Refused(f"{where}: no binary_sha256_before")
    if before != after:
        raise Refused(f"{where}: the binary's sha256 changed during the run")
    second_before, second_after = header.get("second_binary_sha256_before"), header.get("second_binary_sha256_after")
    if not second_before or not re.fullmatch(r"[0-9a-f]{64}", second_before) or not header.get("second_binary"):
        raise Refused(f"{where}: no second_binary or second_binary_sha256_before")
    if second_before != second_after:
        raise Refused(f"{where}: the second build's binary's sha256 changed during its steps")
    if second_before == before:
        raise Refused(f"{where}: the second build's binary is the first build's")
    if header.get("steps") != str(len(stems(lanes))):
        raise Refused(f"{where}: steps {header.get('steps')}, not {len(stems(lanes))}")
    rows = rs.read_table(path.read_text(encoding="utf-8"), "simd_rerun_steps")
    if list(rows) != stems(lanes):
        raise Refused(f"{where}: its steps are not the entry's {len(stems(lanes))}, in order")
    sibling = header.get("sibling_cpu") if host == "linux-zen1" else None
    if host == "linux-zen1" and sibling != "5":
        raise Refused(f"{where}: sibling_cpu {sibling}, not 5")
    steps = {}
    for stem, row in rows.items():
        status, reason, file = row.get("status"), row.get("reason"), row.get("file")
        if status == "ran":
            if row.get("exit") != "0" or reason != "none" or not file or RUN_FILE.match(file) is None:
                raise Refused(f"{where}: {stem}: ran, but exit {row.get('exit')}, reason {reason}, file {file}")
            stamp = RUN_FILE.match(file)["stamp"]
            if RUN_FILE.match(file)["stem"] != stem or not row["started"] <= stamp <= row["ended"]:
                raise Refused(f"{where}: {stem}: its file {file} is not within its step")
            if sibling is not None:
                busy = real(row.get(f"cpu{sibling}_busy", ""))
                if busy is None or busy > SIBLING_BUSY:
                    raise Refused(f"{where}: {stem}: cpu{sibling} busy {row.get(f'cpu{sibling}_busy')}, yet it ran")
        elif status != "withdrawn" or not reason or reason == "none":
            raise Refused(f"{where}: {stem}: status {status}, reason {reason}")
        steps[stem] = {"status": status, "reason": reason, "file": file}
    return {"sha256": before, "second_sha256": second_before, "steps": steps}


def two_builds(files):
    """The first build's cxx_flags F, from its files; refused unless every first-build file has F
    without the vectorisers-off flags, every second-build file F followed by them, and every file
    the first build's other keys. The header has no build-name key: cxx_flags tells them apart."""
    first = [f for stem, f in sorted(files.items()) if stem not in SECOND_STEMS]
    if not first:
        raise Refused("no file of the first build")
    for f in first:
        flags = f["header"].get("cxx_flags") or ""
        for flag in OFF_FLAGS:
            if flag in flags.split():
                raise Refused(f"{f['file']}: a step of the first build, but its cxx_flags has {flag}")
    reference = first[0]["header"]
    flags = reference.get("cxx_flags")
    if not flags:
        raise Refused(f"{first[0]['file']}: no cxx_flags")
    for f in first:
        if f["header"].get("cxx_flags") != flags:
            raise Refused(f"{f['file']}: cxx_flags {f['header'].get('cxx_flags')}, not the first build's {flags}")
    off = " ".join((flags, *OFF_FLAGS))
    for stem in SECOND_STEMS:
        if stem in files and files[stem]["header"].get("cxx_flags") != off:
            raise Refused(f"{files[stem]['file']}: cxx_flags is not the first build's followed by {' '.join(OFF_FLAGS)}")
    for f in files.values():
        for key in SAME_KEYS:
            if f["header"].get(key) != reference.get(key):
                raise Refused(f"{f['file']}: {key} {f['header'].get(key)}, not the first build's {reference.get(key)}")
    return flags


def one_step_record(records, commit):
    found = []
    if records.is_dir():
        for path in sorted(records.iterdir()):
            if STEPS_FILE.match(path.name) and header_of(path)[0].get("commit") == commit:
                found.append(path)
    if len(found) != 1:
        raise Refused(f"{len(found)} step records of the run's commit {commit} in {records.name}/, not 1")
    return found[0]


def slp_sites(table, where):
    """A straight-line table's rows by key prefix: {prefix: [(function, source_line)]}, [] for the
    one row `<prefix>.0 none none`."""
    sites = {}
    for key, row in table.items():
        prefix, _, n = key.rpartition(".")
        if not prefix or not n.isdigit() or set(row) != {"function", "source_line"}:
            raise Refused(f"{where}: a straight-line row {key} not <name>.<n> with function and source_line")
        sites.setdefault(prefix, [])
        if n != "0":
            sites[prefix].append((row["function"], row["source_line"]))
    return sites


def vectorisation_record(records, sha256, host, commit):
    """(status, reason, path, loops, pricer, slp, pricer_slp): status used, none or refused. The
    record is the one whose binary sha256 is the step record's: of a binary not measured, it is not
    this run's."""
    found = []
    if records.is_dir():
        for path in sorted(records.iterdir()):
            if RECORD_FILE.match(path.name) and header_of(path)[0].get("binary_sha256") == sha256:
                found.append(path)
    if len(found) > 1:
        raise Refused(f"2 vectorisation records or more of the binary {sha256}")
    if not found:
        return "none", "no-record-of-the-binary", None, None, None, None, None
    path = found[0]
    header, _ = header_of(path)
    text = path.read_text(encoding="utf-8")
    loops = rs.read_table(text, "simd_vectorisation")
    pricer = rs.read_table(text, "pricer_vectorised_loops")
    slp = slp_sites(rs.read_table(text, "simd_slp"), path.name)
    pricer_slp = slp_sites(rs.read_table(text, "pricer_slp"), path.name).get("site", [])
    if any(loop not in loops for loop in LOOPS) or any(set(row) != set(RECORD_COLUMNS) for row in loops.values()):
        raise Refused(f"{path.name}: not the 15 loops of the run with columns {', '.join(RECORD_COLUMNS)}")
    if set(slp) != set(LOOPS):
        raise Refused(f"{path.name}: its straight-line table is not of the 15 loops of the run")
    record = path, loops, pricer, slp, pricer_slp
    if header.get("host_label") != host or header.get("commit") != commit:
        return "refused", "record-of-another-host-or-commit", *record
    for loop in LOOPS:
        if loop.endswith("-novec") and loops[loop]["vectorised"] != "no":
            return "refused", f"novec-vectorised:{loop[: -len('-novec')]}", *record
    return "used", "none", *record


def unit_record(records, sha256, host, commit):
    """The second build's record of the pricer's unit: (status, reason, path, loops, sites), status
    used, none or refused, chosen by the second binary's sha256 and the run's commit. The three
    rows are published only when it is used and shows no vectorised loop and no straight-line site."""
    found = []
    if records.is_dir():
        for path in sorted(records.iterdir()):
            header = header_of(path)[0] if UNIT_RECORD_FILE.match(path.name) else {}
            if header.get("binary_sha256") == sha256 and header.get("commit") == commit:
                found.append(path)
    if len(found) > 1:
        raise Refused(f"2 unit records or more of the second binary {sha256}")
    if not found:
        return "none", "no-record", None, None, None
    path = found[0]
    header, _ = header_of(path)
    text = path.read_text(encoding="utf-8")
    if header.get("summary") != "unit_vectorisation 1" or header.get("unit") != UNIT:
        raise Refused(f"{path.name}: not a record of {UNIT}")
    loops = rs.read_table(text, "unit_vectorised_loops")
    sites = slp_sites(rs.read_table(text, "unit_slp"), path.name)
    if set(sites) != {"site"}:
        raise Refused(f"{path.name}: its straight-line rows are not site.<n>")
    sites = sites["site"]
    if header.get("host_label") != host:
        return "refused", "record-of-another-host", path, loops, sites
    if list(loops) != ["none"]:
        return "refused", "record-shows-a-vectorised-loop", path, loops, sites
    if sites:
        return "refused", "record-shows-straight-line-packing", path, loops, sites
    return "used", "none", path, loops, sites


def band_of(cv):
    if cv >= NO_BAND:
        return None
    return BAND_FLOOR if cv < BAND_QUIET else max(BAND_FLOOR, 2.0 * cv)


def row_key(stem, variant):
    return f"{stem}.{variant}" if stem in WORKLOADS else stem


class Run:
    def __init__(self, host, lanes, files, published, steps, record, unit, seen):
        self.host, self.lanes, self.files, self.published = host, lanes, files, published
        self.steps, self.seen = steps, seen
        (self.record_status, self.record_reason, self.record_path, self.loops, self.pricer, self.slp,
         self.pricer_slp) = record  # fmt: skip
        self.unit_status, self.unit_reason, self.unit_path, self.unit_loops, self.unit_sites = unit

    @property
    def has_record(self):
        return self.record_status == "used"

    @property
    def second_published(self):
        """Whether the second build's rows are published: its record used, no loop, no site."""
        return self.unit_status == "used"

    def withdrawn(self, stem):
        step = self.steps["steps"][stem]
        return step["reason"] if step["status"] == "withdrawn" else None

    def per_kernel(self, variant):
        """(cycles, cv) of a per-kernel file, or None if its step was withdrawn."""
        stem = f"simd-math-{variant}"
        if self.withdrawn(stem):
            return None
        figures = self.files[stem]
        return figures["cycles"], figures["rows"][variant]["cv"]

    def plain_vectorised(self, base):
        return self.has_record and self.loops[f"{base}-plain"]["vectorised"] == "yes"


def unchanged_table(r):
    rows = []
    for stem in first_stems(r.lanes):
        variant = variant_of(stem)
        if variant in CHANGED:
            continue
        old_stem = f"simd-math-{SUCCESSORS.get(variant, variant)}" if variant else stem
        old = r.published.get(old_stem)
        if variant is None:
            if r.withdrawn(stem):  # the rows the step would have timed, by the published file's names
                names = sorted(RENAMED.get(v, v) for v in (old["rows"] if old else {}) if v not in RETIRED)
            else:
                names = sorted(v for v in r.files[stem]["rows"] if v not in CHANGED)
            figures = [("time", v, "ns/call") for v in names]
        else:
            figures = [("time", variant, "ns/call"), ("cycles", variant, None)]
        for kind, v, unit in figures:
            key = f"{row_key(stem, v)}.{kind}"
            old_v = SUCCESSORS.get(v, v)
            old_row = old["rows"].get(old_v) if old else None
            reason = r.withdrawn(stem)
            if reason:
                rows.append((key, [kind, unit or "none", "none", "none", "none", "none", "withdrawn", "none", "none",
                                   "none", old["file"] if old else "none"]))  # fmt: skip
                continue
            new = r.files[stem]
            unit = unit or new["unit"]
            figure = new["rows"][v]["mean"] if kind == "time" else new["cycles"]
            cv_new = new["rows"][v]["cv"]
            steady = "yes" if cv_new >= UNSTEADY else "no"
            if old_row is None:
                rows.append((key, [kind, unit, "none", cell(figure), "none", "none", "no_published", "none",
                                   cell(cv_new), steady, "none"]))  # fmt: skip
                continue
            before = old_row["mean"] if kind == "time" else old["cycles"]
            difference = figure / before - 1.0
            band = band_of(old_row["cv"])
            result = "no_band" if band is None else "inside" if abs(difference) <= band else "outside"
            rows.append((key, [kind, unit, cell(before), cell(figure), cell(difference), maybe(band), result,
                               cell(old_row["cv"]), cell(cv_new), steady, old["file"]]))  # fmt: skip
    return rs.table(
        "rerun_unchanged",
        "Rows whose code did not change: the published figure, the new, their difference and the band",
        [("figure", "text", "none"), ("unit", "text", "none"), ("published", "text", "none"), ("new", "text", "none"),
         ("difference", "text", "none"), ("band", "text", "none"), ("result", "text", "none"),
         ("cv_published", "text", "none"), ("cv_new", "text", "none"), ("unsteady", "text", "none"),
         ("published_file", "text", "none")],
        rows)  # fmt: skip


def loop_of(stem_or_variant, workload):
    if workload != "simd-math":
        return "pricer" if stem_or_variant == "scalar" else "none"
    return stem_or_variant if stem_or_variant in LOOPS else "none"


def rows_table(r):
    rows = []
    for stem in stems(r.lanes):
        reason = r.withdrawn(stem)
        if reason:
            rows.append((stem, ["none"] * 7 + ["withdrawn", reason]))
            continue
        figures = r.files[stem]
        workload = workload_of(stem)
        for variant, row in figures["rows"].items():
            per_kernel = variant_of(stem) is not None
            loop = loop_of(variant, workload)
            needs_record = variant.endswith(("-novec", "-plain"))
            published = "not-published-no-record" if needs_record and not r.has_record else "yes"
            reason_cell = r.record_reason if published != "yes" else "none"
            if stem in SECOND_STEMS:
                loop = "pricer-vectorisers-off"
                published = "yes" if r.second_published else "not-published"
                reason_cell = "none" if r.second_published else r.unit_reason
            rows.append((row_key(stem, variant), [
                figures["file"], cell(row["mean"]), cell(row["cv"]), "yes" if row["cv"] >= UNSTEADY else "no",
                cell(figures["cycles"]) if per_kernel else "none", figures["unit"] if per_kernel else "none",
                loop, published, reason_cell]))  # fmt: skip
    return rs.table(
        "rerun_rows", "Every row of the run: mean manual time a call, its cv, cycles where per-kernel, and its record line",
        [("file", "text", "none"), ("mean", "text", "ns/call"), ("cv", "text", "none"), ("unsteady", "text", "none"),
         ("cycles", "text", "none"), ("cycles_unit", "text", "none"), ("record_line", "text", "none"),
         ("published", "text", "none"), ("reason", "text", "none")],
        rows)  # fmt: skip


def seen_table(r):
    medians = rs.read_table(r.seen.read_text(encoding="utf-8"), "simd_call_kernels")
    rows = []
    for kernel in KERNELS:
        for form in FORMS:
            seen = real(medians.get(kernel, {}).get(SEEN_COLUMNS[form], ""))
            if seen is None:
                raise Refused(f"{r.seen.name}: no {SEEN_COLUMNS[form]} of {kernel}")
            new = r.per_kernel(f"{kernel}-{form}")
            if new is None:
                rows.append((f"{kernel}-{form}", [cell(seen), "none", "none", cell(SEEN_BAND), "withdrawn", "none", "none"]))
                continue
            difference = new[0] / seen - 1.0
            result = "inside" if abs(difference) <= SEEN_BAND else "outside"
            if form != "indirect" and not r.has_record:
                result = "not-judged-no-record"
            rows.append((f"{kernel}-{form}", [cell(seen), cell(new[0]), cell(difference), cell(SEEN_BAND), result,
                                              cell(new[1]), "yes" if new[1] >= UNSTEADY else "no"]))  # fmt: skip
    return rs.table(
        "rerun_forms_seen", "Each kernel's three forms against the diagnosis's medians, seen before the entry: 5%",
        [("seen", "text", "cycles/value"), ("new", "text", "cycles/value"), ("difference", "text", "none"),
         ("band", "text", "none"), ("result", "text", "none"), ("cv_new", "text", "none"), ("unsteady", "text", "none")],
        rows)  # fmt: skip


def pair(r, key, a_variant, b_variant, predicted):
    """One prediction between two rows of the run, a novec row one of them: a predicted below,
    above or equal to b, `none` (both figures only), or `per-record` (the record decides which,
    and there is none)."""
    a, b = r.per_kernel(a_variant), r.per_kernel(b_variant)
    head = [a_variant, maybe(a and a[0]), b_variant, maybe(b and b[0]), predicted]
    if a is None or b is None:
        return key, [*head, "none", "none", maybe(a and a[1]), maybe(b and b[1]), "not-judged-withdrawn"]
    larger = max(a[0], b[0])
    band = max(PREDICTED_BAND, 2.0 * max(a[1], b[1]))
    gap = (a[0] - b[0]) / larger
    if predicted == "none":
        return key, [*head, "none", "none", cell(a[1]), cell(b[1]), "not-predicted"]
    if not r.has_record:
        result = "not-judged-no-record"
    elif predicted == "equal":
        result = "met" if abs(gap) < band else "missed"
    elif predicted == "below":
        result = "met" if gap < -band else "missed"
    else:
        result = "met" if gap > band else "missed"
    return key, [*head, cell(gap), cell(band), cell(a[1]), cell(b[1]), result]


def predicted_table(r):
    rows = []
    if r.host == "mac-m4max":
        for kernel in KERNELS:
            old = r.published.get(f"simd-math-{kernel}-scalar")
            if old is None:
                continue  # log: no published per-kernel scalar file on this host, no figure predicted
            new = r.per_kernel(f"{kernel}-indirect")
            head = [f"{kernel}-indirect", maybe(new and new[0]), f"published:{kernel}-scalar", cell(old["cycles"]),
                    "within"]  # fmt: skip
            old_cv = old["rows"][f"{kernel}-scalar"]["cv"]
            if new is None:
                rows.append((f"{kernel}-indirect-vs-published", [*head, "none", cell(PREDICTED_BAND), "none",
                                                                 cell(old_cv), "not-judged-withdrawn"]))  # fmt: skip
                continue
            difference = new[0] / old["cycles"] - 1.0
            result = "met" if abs(difference) <= PREDICTED_BAND else "missed"
            rows.append((f"{kernel}-indirect-vs-published", [*head, cell(difference), cell(PREDICTED_BAND),
                                                             cell(new[1]), cell(old_cv), result]))  # fmt: skip
        for kernel in ("exp", "log", "inverse-normal"):
            rows.append(pair(r, f"{kernel}-novec-below-indirect", f"{kernel}-novec", f"{kernel}-indirect", "below"))
        rows.append(pair(r, "normal-cdf-novec-and-indirect", "normal-cdf-novec", "normal-cdf-indirect", "none"))
        for kernel in KERNELS:
            if not r.has_record or r.loops[f"{kernel}-plain"]["vectorised"] == "in_part":
                # No record: the record decides the prediction. In part: the entry predicts nothing.
                rows.append(pair(r, f"{kernel}-plain-and-novec", f"{kernel}-plain", f"{kernel}-novec",
                                 "none" if r.has_record else "per-record"))  # fmt: skip
            elif r.plain_vectorised(kernel):
                rows.append(pair(r, f"{kernel}-plain-below-novec", f"{kernel}-plain", f"{kernel}-novec", "below"))
            else:
                rows.append(pair(r, f"{kernel}-plain-equals-novec", f"{kernel}-plain", f"{kernel}-novec", "equal"))
    if r.host == "linux-zen1":
        rows.append(pair(r, "philox-novec-above-plain", "philox-novec", "philox-plain", "above"))
    elif (r.has_record and r.loops["philox-plain"]["vectorised"] == "no"
          and all(r.loops[loop]["inlined"] == "yes" for loop in ("philox-novec", "philox-plain"))):  # fmt: skip
        # Equal only when both loops do the same work one block at a time, the generator inlined in both.
        rows.append(pair(r, "philox-plain-equals-novec", "philox-plain", "philox-novec", "equal"))
    else:
        rows.append(pair(r, "philox-plain-and-novec", "philox-plain", "philox-novec",
                         "none" if r.has_record else "per-record"))  # fmt: skip
    return rs.table(
        "rerun_forms_predicted",
        "The entry's predictions: a against b, the difference over the larger (a over b less 1 for within), band, result",
        [("a_row", "text", "none"), ("a", "text", "none"), ("b_row", "text", "none"), ("b", "text", "none"),
         ("predicted", "text", "none"), ("difference", "text", "none"), ("band", "text", "none"),
         ("cv_a", "text", "none"), ("cv_b", "text", "none"), ("result", "text", "none")],
        rows)  # fmt: skip


def verdicts_table(r):
    rows = []
    for target, (base, bound) in TARGETS.items():
        novec, plain = r.per_kernel(f"{base}-novec"), r.per_kernel(f"{base}-plain")
        unit = r.files.get(f"simd-math-{base}-novec", {}).get("unit") or "none"
        sides = [None if x is None else ("met" if x[0] <= bound else "missed") for x in (novec, plain)]
        straddle = "none" if None in sides else ("yes" if sides[0] != sides[1] else "no")
        unsteady = "+".join(f for f, x in (("novec", novec), ("plain", plain)) if x and x[1] >= UNSTEADY) or "none"
        if novec is None:
            verdict = "not-judged-withdrawn"
        elif not r.has_record:
            verdict = "not-judged-no-record"
        else:
            verdict = sides[0]
        vectorised = r.loops[f"{base}-plain"]["vectorised"] if r.loops else "no-record"
        line = r.loops[f"{base}-novec"] if r.loops else {}
        sites = [str(len(r.slp[f"{base}-{f}"])) if r.slp else "no-record" for f in ("novec", "plain")]
        rows.append((target, [cell(bound), unit, maybe(novec and novec[0]), maybe(plain and plain[0]), vectorised,
                              maybe(novec and novec[1]), maybe(plain and plain[1]), unsteady, sides[0] or "none",
                              sides[1] or "none", straddle, verdict, line.get("inlined", "no-record"),
                              line.get("out_of_line", "no-record"), *sites]))  # fmt: skip
    return rs.table(
        "rerun_verdicts", "RNG-4 and RNG-1 on novec's cycles, plain beside; on both sides of the target, novec's",
        [("target", "text", "none"), ("unit", "text", "none"), ("novec", "text", "none"), ("plain", "text", "none"),
         ("plain_vectorised", "text", "none"), ("cv_novec", "text", "none"), ("cv_plain", "text", "none"),
         ("unsteady", "text", "none"), ("novec_side", "text", "none"), ("plain_side", "text", "none"),
         ("straddle", "text", "none"), ("verdict", "text", "none"), ("novec_inlined", "text", "none"),
         ("novec_out_of_line", "text", "none"), ("novec_straight_line_sites", "text", "none"),
         ("plain_straight_line_sites", "text", "none")],
        rows)  # fmt: skip


def simd1_table(r):
    wide = f"lanes-{r.lanes}"
    rows = []
    reason = r.withdrawn("simd-math")
    for base in (*KERNELS, "philox"):
        if reason:
            rows.append((base, ["not-judged-withdrawn"] * 3 + ["none"] * 5 + [reason]))
            continue
        means = r.files["simd-math"]["rows"]
        read = {f: means[f"{base}-{f}"] for f in ("novec", "plain", "lanes-1", wide)}
        top = read[wide]["mean"]
        if r.has_record:
            over_novec = cell(read["novec"]["mean"] / top)
            over_plain = cell(read["plain"]["mean"] / top) if r.plain_vectorised(base) else "not-vectorised"
        else:
            over_novec = over_plain = "not-judged-no-record"
        unsteady = "+".join(f for f in read if read[f]["cv"] >= UNSTEADY) or "none"
        rows.append((base, [over_novec, over_plain, cell(read["lanes-1"]["mean"] / top),
                            *(cell(read[f]["cv"]) for f in read), unsteady, r.files["simd-math"]["file"]]))  # fmt: skip
    return rs.table(
        "rerun_simd1", "SIMD-1: mean manual time of novec, plain and one lane over the widest lanes, unfiltered file",
        [("over_novec", "text", "none"), ("over_plain", "text", "none"), ("over_lanes_1", "text", "none"),
         ("cv_novec", "text", "none"), ("cv_plain", "text", "none"), ("cv_lanes_1", "text", "none"),
         ("cv_widest", "text", "none"), ("unsteady", "text", "none"), ("file", "text", "none")],
        rows)  # fmt: skip


def record_tables(r):
    expected = as_registered(r.lanes, r.host)
    status = rs.table(
        "rerun_record_status", "The vectorisation record used: the one whose binary sha256 is the step record's",
        [("file", "text", "none"), ("status", "text", "none"), ("reason", "text", "none"),
         ("binary_sha256", "text", "none")],
        [("record", [r.record_path.name if r.record_path else "none", r.record_status, r.record_reason,
                     r.steps["sha256"]]),
         ("unit-record", [r.unit_path.name if r.unit_path else "none", r.unit_status, r.unit_reason,
                          r.steps["second_sha256"]])])  # fmt: skip
    rows = []
    for loop in LOOPS if r.loops else []:
        line = r.loops[loop]
        stated = expected.get(loop)
        same = "not-stated" if not stated else "same" if all(line[k] == v for k, v in stated.items()) else "differs"
        rows.append((loop, [line[c] for c in RECORD_COLUMNS] + [same, str(len(r.slp[loop]))]))
    loops = rs.table(
        "rerun_record", "Each timed loop as the record reads, whether that is what the entry says was seen, its straight-line sites",
        [(c, "text", "none") for c in RECORD_COLUMNS] + [("as_registered", "text", "none"),
                                                          ("straight_line_sites", "text", "none")],
        rows or [("none", ["none"] * 6)])  # fmt: skip
    pricer = [(f"as-built.{key}", [row.get("function", "none"), row.get("source_line", "none"), row.get("width", "none")])
              for key, row in (r.pricer or {"no-record": {}}).items()]  # fmt: skip
    pricer += [(f"vectorisers-off.{key}", [row.get("function", "none"), row.get("source_line", "none"),
                                            row.get("width", "none")])
               for key, row in (r.unit_loops or {"no-record": {}}).items()]  # fmt: skip
    pricer_table = rs.table(
        "rerun_record_pricer", "The scalar pricer's unit in each build: every loop its record reports vectorised, or none",
        [("function", "text", "none"), ("source_line", "text", "none"), ("width", "text", "none")],
        pricer)  # fmt: skip
    sites = []
    for name, found in [*((loop, r.slp[loop]) for loop in LOOPS if r.slp),
                        ("pricer.as-built", r.pricer_slp), ("pricer.vectorisers-off", r.unit_sites)]:  # fmt: skip
        if found is None:
            sites.append((f"{name}.no-record", ["none", "none"]))
        else:
            sites += [(f"{name}.{n}", [f, w]) for n, (f, w) in enumerate(found, 1)] or [(f"{name}.0", ["none", "none"])]
    slp_table = rs.table(
        "rerun_record_slp",
        "Where each record's straight-line vectoriser combined operations: each timed loop, the pricer in each build (.0: nowhere)",
        [("function", "text", "none"), ("source_line", "text", "none")],
        sites)  # fmt: skip
    return [status, loops, pricer_table, slp_table]


def second_table(r):
    """The second build's scalar row of each pricing workload against the first build's."""
    rows = []
    for workload in PRICING:
        stem = f"{workload}{SECOND_SUFFIX}"
        predicted, size = SECOND_PREDICTIONS[r.host][workload]
        size_cell = f"{cell(size[0])}-{cell(size[1])}" if size else "none"
        withdrawn = r.withdrawn(workload) or r.withdrawn(stem)
        if withdrawn:
            rows.append((workload, ["none"] * 8 + [predicted, size_cell, "none", "not-judged-withdrawn", "none",
                                                   "withdrawn", withdrawn]))  # fmt: skip
            continue
        built, off = r.files[workload]["rows"]["scalar"], r.files[stem]["rows"]["scalar"]
        difference = off["mean"] / built["mean"] - 1.0
        larger = max(off["mean"], built["mean"])
        gap = (off["mean"] - built["mean"]) / larger
        band = max(PREDICTED_BAND, 2.0 * max(off["cv"], built["cv"]))
        inside = "none"
        if size:
            inside = "inside" if size[0] <= difference <= size[1] else "outside-below" if difference < size[0] else "outside-above"
        if not r.second_published:
            result = "not-judged"
        elif predicted == "equal":
            result = "met" if abs(gap) < band else "missed"
        elif predicted == "slower":
            result = "met" if gap > band else "missed"
        else:
            result = "no-prediction"
        unsteady = "+".join(n for n, x in (("as-built", built), ("vectorisers-off", off)) if x["cv"] >= UNSTEADY) or "none"
        rows.append((workload, [cell(built["mean"]), cell(built["cv"]), cell(off["mean"]), cell(off["cv"]), cell(difference),
                                cell(gap), cell(band), r.files[stem]["file"], predicted, size_cell, inside, result,
                                unsteady, "yes" if r.second_published else "not-published",
                                "none" if r.second_published else r.unit_reason]))  # fmt: skip
    return rs.table(
        "rerun_vectorisers_off",
        "The scalar row with the vectorisers off against the scalar row as built: difference off over built less 1, gap over the larger",
        [("as_built", "text", "ns/call"), ("cv_as_built", "text", "none"), ("vectorisers_off", "text", "ns/call"),
         ("cv_vectorisers_off", "text", "none"), ("difference", "text", "none"), ("gap", "text", "none"),
         ("band", "text", "none"), ("file", "text", "none"), ("predicted", "text", "none"),
         ("expected_size", "text", "none"), ("size", "text", "none"), ("result", "text", "none"),
         ("unsteady", "text", "none"), ("published", "text", "none"), ("reason", "text", "none")],
        rows)  # fmt: skip


def simd1_pricing_table(r):
    """SIMD-1's pricing ratios: over the scalar as built (one file), over the scalar with the
    vectorisers off (that row over the first build's widest lanes: two binaries of one commit)."""
    wide = f"lanes-{r.lanes}"
    rows = []
    for workload in PRICING:
        stem = f"{workload}{SECOND_SUFFIX}"
        reason = r.withdrawn(workload)
        if reason:
            rows.append((workload, ["not-judged-withdrawn"] * 3 + ["none"] * 7 + [reason]))
            continue
        means = r.files[workload]["rows"]
        top = means[wide]["mean"]
        off_reason = r.withdrawn(stem) and "withdrawn"
        off_reason = off_reason or (None if r.second_published else r.unit_reason)
        off = None if off_reason else r.files[stem]["rows"]["scalar"]
        over_off = cell(off["mean"] / top) if off else "not-judged"
        read = [("scalar", means["scalar"]), ("lanes-1", means["lanes-1"]), (wide, means[wide])]
        unsteady = [n for n, x in read if x["cv"] >= UNSTEADY] + (["vectorisers-off"] if off and off["cv"] >= UNSTEADY else [])
        rows.append((workload, [cell(means["scalar"]["mean"] / top), over_off, cell(means["lanes-1"]["mean"] / top),
                                cell(means["scalar"]["cv"]), maybe(off and off["cv"]), cell(means["lanes-1"]["cv"]),
                                cell(means[wide]["cv"]), "+".join(unsteady) or "none", r.files[workload]["file"],
                                r.files[stem]["file"] if off else "none", off_reason or "none"]))  # fmt: skip
    return rs.table(
        "rerun_simd1_pricing",
        "SIMD-1 pricing: scalar as built over the widest lanes (one file); scalar with the vectorisers off over the same lanes (two binaries)",
        [("over_scalar_as_built", "text", "none"), ("over_scalar_vectorisers_off", "text", "none"),
         ("over_lanes_1", "text", "none"), ("cv_scalar_as_built", "text", "none"),
         ("cv_scalar_vectorisers_off", "text", "none"), ("cv_lanes_1", "text", "none"), ("cv_widest", "text", "none"),
         ("unsteady", "text", "none"), ("file", "text", "none"), ("second_file", "text", "none"),
         ("reason", "text", "none")],
        rows)  # fmt: skip


def group_tables(host, text):
    """The predictions' outcomes in two groups, blind and not blind, from the summary's own tables:
    one row a prediction of this host, then one row a group. No row adds the two groups."""
    mine = [g for g in PREDICTION_GROUPS if host in g[1]]
    tables = {name: rs.read_table(text, name) for name in OUTCOME_COLUMN if f"@section report_{name}\n" in text}
    covered = {(table, key) for _, _, _, table, keys in mine if keys != "*" for key in keys}
    for name in ("rerun_forms_seen", "rerun_forms_predicted", "rerun_vectorisers_off", "rerun_verdicts"):
        for key, row in tables.get(name, {}).items():
            if row.get("predicted") == "none" or row.get(OUTCOME_COLUMN[name]) in NOT_PREDICTED:
                continue  # the entry predicts nothing for this row
            if (name, key) not in covered:
                raise Refused(f"the prediction {name}:{key} on {host} has no group, blind or not blind")
    rows, totals = [], {g: [0, 0, 0, 0] for g in GROUPS}
    for ident, _, group, table, keys in mine:
        if group not in GROUPS:
            raise Refused(f"the prediction {ident}: group {group}, not blind or not-blind")
        found = tables.get(table, {})
        read = list(found.values()) if keys == "*" else [found[k] for k in keys if k in found]
        column = OUTCOME_COLUMN.get(table)
        outcomes = [row.get(column, "none") for row in read] if column else ["reported"] * len(read)
        counts = [sum(o in MET for o in outcomes), sum(o in MISSED for o in outcomes)]
        counts.append(len(outcomes) - sum(counts))
        for i, n in enumerate([1, *counts]):
            totals[group][i] += n
        rows.append((ident, [group, table if table != "-" else "none", str(len(outcomes)), *map(str, counts)]))
    by_prediction = rs.table(
        "rerun_prediction_groups", "Each prediction of the entry on this host, its group and its rows' outcomes",
        [("group", "text", "none"), ("table", "text", "none"), ("rows", "integer", "none"), ("met", "integer", "none"),
         ("missed", "integer", "none"), ("other", "integer", "none")],
        rows)  # fmt: skip
    by_group = rs.table(
        "rerun_group_outcomes", "The outcomes of each group apart, blind and not blind: never one total",
        [("predictions", "integer", "none"), ("met", "integer", "none"), ("missed", "integer", "none"),
         ("other", "integer", "none")],
        [(g, [str(n) for n in totals[g]]) for g in GROUPS])  # fmt: skip
    return [by_prediction, by_group]


def inputs_digest(paths):
    digest = hashlib.sha256()
    for path in paths:
        digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).hexdigest().encode() + b"\n")
    return digest.hexdigest()


def summary(args):
    host, lanes = args.host, HOSTS[args.host]
    found, commit = run_files(args.run, lanes)
    if commit is None:
        return None
    steps_path = args.steps or one_step_record(args.records, commit)
    steps = step_record(steps_path, host, commit, lanes)
    for stem, step in steps["steps"].items():
        if step["status"] == "ran" and (stem not in found or found[stem].name != step["file"]):
            raise Refused(f"{stem}: the step ran but its file {step['file']} is not in {args.run.name}/")
        if step["status"] == "withdrawn" and stem in found:
            raise Refused(f"{stem}: the step was withdrawn but its file {found[stem].name} is here")
    files = {stem: stamped(path, host, commit, False) for stem, path in found.items()}
    if "simd-math" in files:
        wanted = {variant_of(stem) for stem in first_stems(lanes) if variant_of(stem)}
        if set(files["simd-math"]["rows"]) != wanted:
            raise Refused(f"{found['simd-math'].name}: its rows are not the 25 of the corrected bench")
    flags = two_builds(files)
    published = published_files(args.published, args.run, host)
    for stem in PRICING:
        if stem in files and stem in published and set(files[stem]["rows"]) != set(published[stem]["rows"]):
            raise Refused(f"{found[stem].name}: its rows are not the published file's, every pricing row is compared")
    record = vectorisation_record(args.records, steps["sha256"], host, commit)
    unit = unit_record(args.records, steps["second_sha256"], host, commit)
    seen = args.seen if host == "linux-zen1" else None
    r = Run(host, lanes, files, published, steps, record, unit, seen)
    tables = [unchanged_table(r), rows_table(r)]
    if seen is not None:
        if not seen.is_file():
            raise Refused(f"{seen}: no summary of the figures seen")
        tables.append(seen_table(r))
    tables += [predicted_table(r), verdicts_table(r), simd1_table(r), second_table(r), simd1_pricing_table(r),
               *record_tables(r)]  # fmt: skip
    inputs = [*sorted(found.values(), key=lambda p: p.name),
              *sorted((f["path"] for f in published.values()), key=lambda p: p.name),
              steps_path, *([r.record_path] if r.record_path else []), *([r.unit_path] if r.unit_path else []),
              *([seen] if seen else [])]  # fmt: skip
    header = [("summary", "simd_rerun_verdict 1"), ("summary_tool", "scripts/simd_rerun_verdict.py"),
              ("registration", "docs/REGISTERED-RUNS.md, 5"), ("host_label", host), ("run_commit", commit),
              ("binary_sha256", steps["sha256"]), ("second_binary_sha256", steps["second_sha256"]),
              ("cxx_flags_as_built", flags), ("cxx_flags_vectorisers_off", " ".join((flags, *OFF_FLAGS))),
              ("inputs", f"{len(inputs)} files"), ("inputs_sha256", inputs_digest(inputs))]  # fmt: skip
    return rs.summary_file(header, tables + group_tables(host, rs.summary_file(header, tables)))


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", required=True, choices=sorted(HOSTS))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    for name in DEFAULTS:
        parser.add_argument(f"--{name}", type=pathlib.Path)
    parser.add_argument("--steps", type=pathlib.Path, help="one step record, in place of the one in --records")
    args = parser.parse_args(argv)
    for name, default in DEFAULTS.items():
        if getattr(args, name) is None:
            setattr(args, name, ROOT / default.format(host=args.host))
    try:
        text = summary(args)
    except Refused as error:
        print(f"simd_rerun_verdict: {error}", file=sys.stderr)
        return 2
    target = args.summary
    if args.check:
        if text is None and not target.exists():
            print(f"simd_rerun_verdict: NO FILES OF THE RUN YET on {args.host}: no file of registration 5's run and "
                  "no summary; nothing was computed and nothing here is a result")  # fmt: skip
            return 0
        committed = target.read_text(encoding="utf-8") if target.exists() else None
        if committed != text:
            print(f"simd_rerun_verdict: {target.name} is not what the files give", file=sys.stderr)
            return 1
        print(f"simd_rerun_verdict: {target.name} matches the files")
        return 0
    if text is None:
        print(f"simd_rerun_verdict: no file of the run in {args.run}", file=sys.stderr)
        return 2
    if args.write:
        target.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
