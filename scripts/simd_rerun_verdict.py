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

Later windows (the entry's addition of 2026-12-09, "The judging script and the pages"): beside the
one record of the 32 steps, the run's first, records/ may hold step records of later windows, whose
`record` line reads `simd-rerun-steps-named 1`, each with its own count of steps, the first's columns
and one more, role: `named`, or `control` for at most one step, the last. A named step is one the first
record gives as withdrawn and no record between them as ran; a control is one the first gives as ran.
Every record gives the same sha256 for each binary. A step takes its state, reason and file from the
record with the latest start that names it other than as a control. Every step of a record lies between
its started_at and its ended_at, the runner's start and end (on mac-m4max not the end of the night's
hold, which may come before), and a window starts after the one before it ended. The entry withdraws a
step that is cut off and nothing else for it, so a record that a cut-off runner left with no ended_at is
read: its steps lie within a day of its start, since no window spans the hour the entry keeps clear, and
it ended with the last time they give. On linux-zen1 the control is simd-math-philox-novec, and the
record's header gives the kernel, the libc6 version and the microcode revision, each at the window's
start and at its end, on two lines or on one. A step record in records/ of another
commit, or in a file not named simd-rerun-steps-<stamp>.txt, is refused. A control that ran has its file
in records/, beside the step records and never among the run's files; it is read for table
rerun_windows and nothing else, and any other step's file in records/ is refused. That table is there
once a later record is: one line for each step taken from a later record and one for each later
record's control, with both windows' dates, the control's figures of both windows, each from its own
file, and no figure computed from the two. A line of a comparison, a ratio or a verdict that reads
steps of different windows says so in its column windows, with the dates, and names that table.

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
that read them not judged, each saying why; it is not an exit 2.

Two tables were added after the run (the entry's "Added after the run"), and judge nothing the entry
judges. rerun_margins puts each figure beside its bar in one unit: for MC-4 the paths a call over the
mean time, for RNG-2 the mean time over the outputs a call, for the others the cycles above; gap is the
difference and times the larger over the smaller. rerun_clocks gives each unchanged per-kernel row's
perf_cycles over (repetitions x batches x mean time) in the published file and in the run's. Exit codes: 0 done, 1 --check
found a difference, 2 refused.
"""

import argparse
import datetime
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
# The other bars of BENCHMARKS.md this binary's rows are read against, each in its heading's unit.
STRETCH_VECTOR = 9.0  # RNG-4, cycles a value
XOSHIRO_CYCLES = 0.33  # RNG-2, cycles a byte
XOSHIRO_NS = 0.58  # RNG-2, ns per 64 bits
EUROPEAN_RATE = 18.2  # MC-4, million paths a second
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
# The two kinds of step record: the run's first, of the 32 steps, and a later window's, whose rows
# carry their role: a step the first gives as withdrawn, or the one control.
FIRST_RECORD = "simd-rerun-steps 1"
LATER_RECORD = "simd-rerun-steps-named 1"
ROLES = ("named", "control")
STEP_COLUMNS = {"file", "started", "ended", "exit", "status", "reason"}
# The control the entry registers for a host's later windows, and what the header of such a record gives
# at the window's start and at its end. The entry names the three and not their lines: they are two
# (kernel_start and kernel_end, as the runner writes them, or _before and _after) or one that holds both.
LATER_CONTROL = {"linux-zen1": "simd-math-philox-novec"}
HOST_LINES = {"linux-zen1": ("kernel", "libc6", "microcode")}
HOST_ENDS = (("start", "end"), ("before", "after"))
HOST_VALUE = re.compile(r"[A-Za-z0-9._+~:-]*[0-9][A-Za-z0-9._+~:-]*")
NO_VALUE = ("", "none")
UTC = re.compile(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z")
STEP_TIME = re.compile(r"\d{8}T\d{6}Z")
HEADER_FORM, STEP_FORM = "%Y-%m-%dT%H:%M:%SZ", "%Y%m%dT%H%M%SZ"
WINDOWS_TABLE = "rerun_windows"
WINDOWS_COLUMNS = [("windows", "text", "none"), ("windows_table", "text", "none")]
ONE_WINDOW = ["none", "none"]
NOT_MEASURED = "difference-between-the-two-windows-not-measured"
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
               "clock": None, "header": header}  # fmt: skip
    for work, form in (("paths", r"^paths: (\d+) in "), ("outputs", r"^xoshiro256pp: (\d+) outputs of 64 bits a call")):
        found = re.search(form, body, re.MULTILINE)
        figures[work] = int(found[1]) if found else None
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
        figures["clock"] = rs.whole(header, "perf_cycles", where) / (calls * rows[variant]["mean"])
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


def record_header(path, host, commit):
    """A step record's header, its host, commit and binaries checked, whichever its kind."""
    header, _ = header_of(path)
    where = path.name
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
    return header


def step_rows(path):
    """A step record's rows, of a file that is whole: one cut in its last cell has no last newline."""
    text = path.read_text(encoding="utf-8")
    if not text.endswith("\n"):
        raise Refused(f"{path.name}: cut short: its last line does not end")
    try:
        rows = rs.read_table(text, "simd_rerun_steps")
    except Refused as error:
        raise Refused(f"{path.name}: {error}") from None
    for stem, row in rows.items():
        if not set(row) >= STEP_COLUMNS:
            raise Refused(f"{path.name}: {stem}: no {'+'.join(sorted(STEP_COLUMNS - set(row)))}")
    return rows


def host_at_both(header, word):
    """Whether a header gives a value of `word` at the window's start and one at its end: on two lines,
    or on the one line `word` as "<value> <value>" or "start <value>, end <value>"."""
    for first, last in HOST_ENDS:
        if all(HOST_VALUE.fullmatch(header.get(f"{word}_{end}", "")) for end in (first, last)):
            return True
        words = re.split(r"[ ,;=]+", header.get(word, ""))
        if len(words) == 4 and (words[0], words[2]) == (first, last):
            words = words[1::2]
        if len(words) == 2 and all(HOST_VALUE.fullmatch(value) for value in words):
            return True
    return False


def real_time(text, form):
    """The time `text` gives in `form`, or None where it is none: no month 13, no 61st second."""
    try:
        return datetime.datetime.strptime(text, form)
    except ValueError:
        return None


def window_times(where, header, rows):
    """A window's start and end, each of its steps between the two. A step withdrawn before it started or
    ended has none for that time. A record with no end (a cut-off runner's) ended with the last time its
    steps give, each within a day of its start."""
    start, end = header.get("started_at", ""), header.get("ended_at", "")
    given = end not in NO_VALUE
    for key, value in [("started_at", start), *([("ended_at", end)] if given else [])]:
        if not UTC.fullmatch(value) or real_time(value, HEADER_FORM) is None:
            raise Refused(f"{where}: {key} {value or 'none'}, not a UTC time")
    if not given:
        try:
            end = (real_time(start, HEADER_FORM) + datetime.timedelta(days=1)).strftime(HEADER_FORM)
        except OverflowError:
            raise Refused(f"{where}: started_at {start} with no ended_at: the calendar has no day after it") from None
    low, high = (re.sub("[-:]", "", value) for value in (start, end))
    for stem, row in rows.items():
        for column in ("started", "ended"):
            value = row[column]
            if value == "none" and row["status"] != "ran":
                continue
            if not STEP_TIME.fullmatch(value) or real_time(value, STEP_FORM) is None:
                raise Refused(f"{where}: {stem}: {column} {value}, not a UTC time")
            if not low <= value <= high:
                raise Refused(f"{where}: {stem}: {column} {value}, not within its window, {start} to {end}")
    if not given:
        last = max([low, *(row[c] for row in rows.values() for c in ("started", "ended") if row[c] != "none")])
        end = real_time(last, STEP_FORM).strftime(HEADER_FORM)
    return start, end


def step_states(where, header, rows, host):
    """Each row's state, reason and file: a step that ran did so with exit 0 and its file is stamped
    within it, on linux-zen1 with the measured core's sibling idle; a withdrawn one says why."""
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
    return steps


def first_record(path, host, commit, lanes):
    """The record of the run's 32 steps, in the entry's order."""
    where = path.name
    if header_of(path)[0].get("record") != FIRST_RECORD:
        raise Refused(f"{where}: not a step record")
    header = record_header(path, host, commit)
    if header.get("steps") != str(len(stems(lanes))):
        raise Refused(f"{where}: steps {header.get('steps')}, not {len(stems(lanes))}")
    rows = step_rows(path)
    if list(rows) != stems(lanes):
        raise Refused(f"{where}: its steps are not the entry's {len(stems(lanes))}, in order")
    start, end = window_times(where, header, rows)
    return {"path": path, "header": header, "start": start, "end": end,
            "columns": set(rows[stems(lanes)[0]]), "steps": step_states(where, header, rows, host),
            "control": None}  # fmt: skip


def later_record(path, host, commit, first):
    """A later window's record: its own count of steps, the first's columns and role, the first's
    binaries, the host's lines, and the one control last, the one the entry registers. Which steps it
    may name is step_records' to say."""
    where = path.name
    header = record_header(path, host, commit)
    for key in ("binary_sha256_before", "second_binary_sha256_before"):
        if header[key] != first["header"][key]:
            raise Refused(f"{where}: {key} {header[key]}, not the {first['header'][key]} of {first['path'].name}")
    for word in HOST_LINES.get(host, ()):
        if not host_at_both(header, word):
            raise Refused(f"{where}: its header does not give the {word} at its start and at its end")
    rows = step_rows(path)
    if header.get("steps") != str(len(rows)):
        raise Refused(f"{where}: steps {header.get('steps')}, and it names {len(rows)}")
    if any(set(row) != first["columns"] | {"role"} for row in rows.values()):
        raise Refused(f"{where}: its columns are not those of {first['path'].name} and role")
    roles = [row["role"] for row in rows.values()]
    if any(role not in ROLES for role in roles) or "control" in roles[:-1]:
        raise Refused(f"{where}: roles {'+'.join(roles)}: each step is named, or the last is the one control")
    start, end = window_times(where, header, rows)
    steps = step_states(where, header, rows, host)
    control = {"stem": list(rows)[-1], **steps.pop(list(rows)[-1])} if roles[-1:] == ["control"] else None
    if control and control["stem"] != LATER_CONTROL.get(host, control["stem"]):
        raise Refused(f"{where}: its control is {control['stem']}, not {LATER_CONTROL[host]}, the one registered")
    return {"path": path, "header": header, "start": start, "end": end, "steps": steps, "control": control}


def step_record_kind(path, commit):
    """The kind of the step record at `path`, or None for another file. A step record of another commit
    or in a file of another name is refused, not passed over: a window that was run is never left out."""
    named = path.name.startswith("simd-rerun-steps")
    try:
        header = header_of(path)[0]
    except (Refused, UnicodeDecodeError):
        if named:
            raise Refused(f"{path.name}: not a step record") from None
        return None
    kind = header.get("record", "")
    if not named and not kind.startswith("simd-rerun-steps"):
        return None
    if STEPS_FILE.match(path.name) is None:
        raise Refused(f"{path.name}: a step record, and its file is not named simd-rerun-steps-<stamp>.txt")
    if kind not in (FIRST_RECORD, LATER_RECORD):
        raise Refused(f"{path.name}: not a step record")
    if header.get("commit") != commit:
        raise Refused(f"{path.name}: a step record of commit {header.get('commit')}, not the run's {commit}")
    return kind


def step_records(records, given, host, commit, lanes):
    """The run's first step record, the later windows' by their start, and each step's state, reason,
    file and window: those of the record with the latest start that names it other than as a control.
    A later record names only steps the first gives as withdrawn and no other record as ran, and one
    control that the first gives as ran."""
    kinds = {FIRST_RECORD: [], LATER_RECORD: []}
    for path in sorted(p for p in records.iterdir() if p.is_file()) if records.is_dir() else []:
        kind = step_record_kind(path, commit)
        if kind:
            kinds[kind].append(path)
    if given is None and len(kinds[FIRST_RECORD]) != 1:
        raise Refused(f"{len(kinds[FIRST_RECORD])} step records of the run's commit {commit} in {records.name}/, not 1")
    first = first_record(given or kinds[FIRST_RECORD][0], host, commit, lanes)
    later = sorted((later_record(path, host, commit, first) for path in kinds[LATER_RECORD]), key=lambda w: w["start"])
    steps = {stem: {**step, "window": first} for stem, step in first["steps"].items()}
    for before, window in zip([first, *later], later, strict=False):
        where = window["path"].name
        if window["start"] <= before["end"]:
            raise Refused(f"{where}: started at {window['start']}, not after {before['path'].name}, which ended at "
                          f"{before['end']}")  # fmt: skip
        for stem, step in window["steps"].items():
            if stem not in steps:
                raise Refused(f"{where}: {stem} is not a step of the run")
            if steps[stem]["status"] == "ran":
                raise Refused(f"{where}: names {stem}, which {steps[stem]['window']['path'].name} gives as ran")
            steps[stem] = {**step, "window": window}
        control = window["control"]
        if control and first["steps"].get(control["stem"], {}).get("status") != "ran":
            raise Refused(f"{where}: its control {control['stem']} is no step {first['path'].name} gives as ran")
    return {"sha256": first["header"]["binary_sha256_before"], "path": first["path"], "first": first, "later": later,
            "second_sha256": first["header"]["second_binary_sha256_before"], "steps": steps}  # fmt: skip


def control_files(records, steps, files, host, commit, lanes):
    """The file of each later window's control that ran, by name, held to what the run's files are held
    to. It is in records/, and no other file of a step is."""
    ran = {w["control"]["file"] for w in steps["later"] if w["control"] and w["control"]["status"] == "ran"}
    here = {}
    for path in sorted(records.iterdir()) if records.is_dir() else []:
        match = RUN_FILE.match(path.name)
        if match and match["stem"] in stems(lanes):
            if path.name not in ran:
                raise Refused(f"{records.name}/{path.name}: a file of a step, and no later window's control that ran")
            here[path.name] = path
    for name in sorted(ran):
        if name not in here:
            raise Refused(f"{name}: the control ran but its file is not in {records.name}/")
    controls = {name: stamped(path, host, commit, False) for name, path in here.items()}
    for control in controls.values():
        two_builds({**files, control["stem"]: control})
    return controls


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
    def __init__(self, host, lanes, files, published, steps, controls, record, unit, seen):
        self.host, self.lanes, self.files, self.published = host, lanes, files, published
        self.steps, self.controls, self.seen = steps, controls, seen
        (self.record_status, self.record_reason, self.record_path, self.loops, self.pricer, self.slp,
         self.pricer_slp) = record  # fmt: skip
        self.unit_status, self.unit_reason, self.unit_path, self.unit_loops, self.unit_sites = unit
        self.mixed = {}  # (table, row): the starts of the windows of a line that reads steps of several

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

    def windows(self, line, read):
        """The cells windows and windows_table of `line`, which reads the steps `read`: the dates of
        their windows where those that ran are of different ones, and the table that tells them apart."""
        starts = {self.steps["steps"][stem]["window"]["start"] for stem in read if not self.withdrawn(stem)}
        self.mixed[line] = starts if len(starts) > 1 else set()
        return window_cells(self.mixed[line])

    def windowed(self, name, title, columns, rows):
        """A table of comparisons, ratios or verdicts: rows (key, cells, the steps the line reads).
        Its lines say which windows they read once the run has more than one."""
        if not self.steps["later"]:
            return rs.table(name, title, columns, [(key, cells) for key, cells, _ in rows])
        return rs.table(name, title, columns + WINDOWS_COLUMNS,
                        [(key, [*cells, *self.windows((name, key), read)]) for key, cells, read in rows])  # fmt: skip


def window_cells(starts):
    """The cells windows and windows_table of a line that reads windows of these starts: the date of
    each, two of one date both given."""
    if not starts:
        return ONE_WINDOW
    return ["different-windows:" + "+".join(start[:10] for start in sorted(starts)), WINDOWS_TABLE]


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
    read = (f"simd-math-{a_variant}", f"simd-math-{b_variant}")
    if a is None or b is None:
        return key, [*head, "none", "none", maybe(a and a[1]), maybe(b and b[1]), "not-judged-withdrawn"], read
    larger = max(a[0], b[0])
    band = max(PREDICTED_BAND, 2.0 * max(a[1], b[1]))
    gap = (a[0] - b[0]) / larger
    if predicted == "none":
        return key, [*head, "none", "none", cell(a[1]), cell(b[1]), "not-predicted"], read
    if not r.has_record:
        result = "not-judged-no-record"
    elif predicted == "equal":
        result = "met" if abs(gap) < band else "missed"
    elif predicted == "below":
        result = "met" if gap < -band else "missed"
    else:
        result = "met" if gap > band else "missed"
    return key, [*head, cell(gap), cell(band), cell(a[1]), cell(b[1]), result], read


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
                                                                 cell(old_cv), "not-judged-withdrawn"], ()))  # fmt: skip
                continue
            difference = new[0] / old["cycles"] - 1.0
            result = "met" if abs(difference) <= PREDICTED_BAND else "missed"
            rows.append((f"{kernel}-indirect-vs-published", [*head, cell(difference), cell(PREDICTED_BAND),
                                                             cell(new[1]), cell(old_cv), result], ()))  # fmt: skip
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
    return r.windowed(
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
                              line.get("out_of_line", "no-record"), *sites],
                     (f"simd-math-{base}-novec", f"simd-math-{base}-plain")))  # fmt: skip
    return r.windowed(
        "rerun_verdicts", "RNG-4 and RNG-1 on novec's cycles, plain beside; on both sides of the target, novec's",
        [("target", "text", "none"), ("unit", "text", "none"), ("novec", "text", "none"), ("plain", "text", "none"),
         ("plain_vectorised", "text", "none"), ("cv_novec", "text", "none"), ("cv_plain", "text", "none"),
         ("unsteady", "text", "none"), ("novec_side", "text", "none"), ("plain_side", "text", "none"),
         ("straddle", "text", "none"), ("verdict", "text", "none"), ("novec_inlined", "text", "none"),
         ("novec_out_of_line", "text", "none"), ("novec_straight_line_sites", "text", "none"),
         ("plain_straight_line_sites", "text", "none")],
        rows)  # fmt: skip


def margin(measured, bar, unit, more_is_better, row, file):
    """One line of rerun_margins: a figure and its bar in one unit, on which side, how far and how many times."""
    if measured is None:
        return [unit, "none", cell(bar), "none", "none", "none", row, file]
    met = measured >= bar if more_is_better else measured <= bar
    times = max(measured, bar) / min(measured, bar)
    return [unit, cell(measured), cell(bar), "met" if met else "missed", cell(abs(measured - bar)), cell(times), row, file]


def margins_table(r):
    """Every condition of a target that a row of this binary is read against, by the target and the condition
    of results/verdicts.csv, spaces as underscores. `row` is the figure read, by the name rerun_unchanged
    gives it, or rerun_rows' and `.cycles` where the code changed."""
    wide = f"lanes-{r.lanes}"
    rows = []

    def cycles(key, variant, bar):
        read = r.per_kernel(variant) if r.has_record or not variant.endswith("-novec") else None
        stem = f"simd-math-{variant}"
        file = r.files[stem]["file"] if stem in r.files else "none"
        unit = "cycles/byte" if variant.startswith(("philox", "xoshiro")) else "cycles/value"
        rows.append((key, margin(read and read[0], bar, unit, False, f"{stem}.cycles", file)))

    def timed(key, stem, variant, bar, unit, work, more_is_better, convert):
        figures = r.files.get(stem)
        if figures and figures[work] is None:
            raise Refused(f"{figures['file']}: no {work} a call")
        value = convert(figures["rows"][variant]["mean"], figures[work]) if figures else None
        file = figures["file"] if figures else "none"
        rows.append((key, margin(value, bar, unit, more_is_better, f"{stem}.{variant}.time", file)))

    for name, variant in ((wide.replace("lanes-", "") + "_lanes", wide), ("scalar", "scalar")):
        timed(f"MC-4.{name}", "simd-european", variant, EUROPEAN_RATE, "million_paths/s", "paths", True,
              lambda ns, paths: paths / ns * 1e3)  # fmt: skip
    cycles("RNG-1", "philox-novec", TARGETS["RNG-1"][1])
    cycles("RNG-2.cycles_per_byte", "xoshiro256pp-scalar", XOSHIRO_CYCLES)
    timed("RNG-2.ns_per_64_bits", "simd-math", "xoshiro256pp-scalar", XOSHIRO_NS, "ns/64_bits", "outputs", False,
          lambda ns, outputs: ns / outputs)  # fmt: skip
    cycles("RNG-4.47_scalar", "inverse-normal-novec", TARGETS["RNG-4"][1])
    cycles("RNG-4.stretch_9_vector", f"inverse-normal-{wide}", STRETCH_VECTOR)
    return rs.table(
        "rerun_margins", "Each figure and its bar in one unit: the side, the difference and the larger over the smaller",
        [("unit", "text", "none"), ("measured", "text", "none"), ("bar", "text", "none"), ("side", "text", "none"),
         ("gap", "text", "none"), ("times", "text", "none"), ("row", "text", "none"), ("file", "text", "none")],
        rows)  # fmt: skip


def clocks_table(r):
    """The clock each unchanged per-kernel row ran at, where both files are there."""
    rows = []
    for stem in first_stems(r.lanes):
        variant = variant_of(stem)
        old = r.published.get(f"simd-math-{SUCCESSORS.get(variant, variant)}") if variant else None
        if variant is None or variant in CHANGED or old is None or r.withdrawn(stem):
            continue
        new = r.files[stem]
        rows.append((stem, [cell(old["clock"]), cell(new["clock"]), old["file"], new["file"]]))
    return rs.table(
        "rerun_clocks", "The clock of each unchanged per-kernel row: its cycles over the time of its measured calls",
        [("published", "text", "GHz"), ("new", "text", "GHz"), ("published_file", "text", "none"),
         ("file", "text", "none")],
        rows or [("none", ["none"] * 4)])  # fmt: skip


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
                                                   "withdrawn", withdrawn], ()))  # fmt: skip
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
                                "none" if r.second_published else r.unit_reason], (workload, stem)))  # fmt: skip
    return r.windowed(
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
            rows.append((workload, ["not-judged-withdrawn"] * 3 + ["none"] * 7 + [reason], ()))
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
                                r.files[stem]["file"] if off else "none", off_reason or "none"],
                     (workload, stem) if off else ()))  # fmt: skip
    return r.windowed(
        "rerun_simd1_pricing",
        "SIMD-1 pricing: scalar as built over the widest lanes (one file); scalar with the vectorisers off over the same lanes (two binaries)",
        [("over_scalar_as_built", "text", "none"), ("over_scalar_vectorisers_off", "text", "none"),
         ("over_lanes_1", "text", "none"), ("cv_scalar_as_built", "text", "none"),
         ("cv_scalar_vectorisers_off", "text", "none"), ("cv_lanes_1", "text", "none"), ("cv_widest", "text", "none"),
         ("unsteady", "text", "none"), ("file", "text", "none"), ("second_file", "text", "none"),
         ("reason", "text", "none")],
        rows)  # fmt: skip


def windows_table(r):
    """The windows of a run that has more than one: each step taken from a later record, and each later
    record's control with its figures of both windows, nothing computed from the two."""
    first = r.steps["first"]
    rows = []

    def line(key, role, window, state, figures, note):
        dates = [first["start"][:10], window["start"][:10]]
        rows.append((key, [role, *dates, window["path"].name, state, *(figures or ["none"] * 9), note]))

    for stem, step in r.steps["steps"].items():
        if step["window"] is not first:
            line(stem, "step", step["window"], "ran" if step["status"] == "ran" else step["reason"], None, "none")
    for window in r.steps["later"]:
        control, stamp = window["control"], re.sub("[-:]", "", window["start"])
        if control is None:
            line(f"no-control.{stamp}", "control", window, "none", None, NOT_MEASURED)
        elif control["status"] != "ran":
            line(f"{control['stem']}.{stamp}", "control", window, control["reason"], None, NOT_MEASURED)
        else:
            pair_of = r.files[control["stem"]], r.controls[control["file"]]
            for variant in pair_of[0]["rows"]:
                figures = [x for f in pair_of for x in (f["file"], cell(f["rows"][variant]["mean"]),
                                                        cell(f["rows"][variant]["cv"]), maybe(f["cycles"]))]  # fmt: skip
                line(f"{row_key(control['stem'], variant)}.{stamp}", "control", window, "ran",
                     [*figures, pair_of[0]["unit"] or "none"], "nothing-computed-from-the-two")  # fmt: skip
    return rs.table(
        WINDOWS_TABLE,
        "Each step taken from a later window, and each later window's control with its figures of both windows, each from its own file",
        [("role", "text", "none"), ("first_window", "text", "none"), ("later_window", "text", "none"),
         ("later_record", "text", "none"), ("later_state", "text", "none"),
         *((f"{w}_{c}", "text", u) for w in ("first", "later")
           for c, u in (("file", "none"), ("mean", "ns/call"), ("cv", "none"), ("cycles", "none"))),
         ("cycles_unit", "text", "none"), ("note", "text", "none")],
        rows)  # fmt: skip


def group_tables(host, text, mixed):
    """The predictions' outcomes in two groups, blind and not blind, from the summary's own tables:
    one row a prediction of this host, then one row a group. No row adds the two groups. `mixed` has the
    starts of the windows of each line that reads several (Run.mixed)."""
    mine = [g for g in PREDICTION_GROUPS if host in g[1]]
    tables = {name: rs.read_table(text, name) for name in OUTCOME_COLUMN if f"@section report_{name}\n" in text}
    later = f"@section report_{WINDOWS_TABLE}\n" in text
    covered = {(table, key) for _, _, _, table, keys in mine if keys != "*" for key in keys}
    for name in ("rerun_forms_seen", "rerun_forms_predicted", "rerun_vectorisers_off", "rerun_verdicts"):
        for key, row in tables.get(name, {}).items():
            if row.get("predicted") == "none" or row.get(OUTCOME_COLUMN[name]) in NOT_PREDICTED:
                continue  # the entry predicts nothing for this row
            if (name, key) not in covered:
                raise Refused(f"the prediction {name}:{key} on {host} has no group, blind or not blind")
    rows, totals = [], {g: [0, 0, 0, 0] for g in GROUPS}
    group_starts = {g: set() for g in GROUPS}  # of the group's lines that read steps of different windows
    for ident, _, group, table, keys in mine:
        if group not in GROUPS:
            raise Refused(f"the prediction {ident}: group {group}, not blind or not-blind")
        found = tables.get(table, {})
        lines = [k for k in (found if keys == "*" else keys) if k in found]
        read = [found[k] for k in lines]
        column = OUTCOME_COLUMN.get(table)
        outcomes = [row.get(column, "none") for row in read] if column else ["reported"] * len(read)
        counts = [sum(o in MET for o in outcomes), sum(o in MISSED for o in outcomes)]
        counts.append(len(outcomes) - sum(counts))
        for i, n in enumerate([1, *counts]):
            totals[group][i] += n
        starts = set().union(*(mixed.get((table, k), ()) for k in lines))
        group_starts[group] |= starts
        rows.append((ident, [group, table if table != "-" else "none", str(len(outcomes)), *map(str, counts),
                             *(window_cells(starts) if later else [])]))  # fmt: skip
    by_prediction = rs.table(
        "rerun_prediction_groups", "Each prediction of the entry on this host, its group and its rows' outcomes",
        [("group", "text", "none"), ("table", "text", "none"), ("rows", "integer", "none"), ("met", "integer", "none"),
         ("missed", "integer", "none"), ("other", "integer", "none"), *(WINDOWS_COLUMNS if later else [])],
        rows)  # fmt: skip
    by_group = rs.table(
        "rerun_group_outcomes", "The outcomes of each group apart, blind and not blind: never one total",
        [("predictions", "integer", "none"), ("met", "integer", "none"), ("missed", "integer", "none"),
         ("other", "integer", "none"), *(WINDOWS_COLUMNS if later else [])],
        [(g, [str(n) for n in totals[g]] + (window_cells(group_starts[g]) if later else [])) for g in GROUPS])  # fmt: skip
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
    steps = step_records(args.records, args.steps, host, commit, lanes)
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
    controls = control_files(args.records, steps, files, host, commit, lanes)
    published = published_files(args.published, args.run, host)
    for stem in PRICING:
        if stem in files and stem in published and set(files[stem]["rows"]) != set(published[stem]["rows"]):
            raise Refused(f"{found[stem].name}: its rows are not the published file's, every pricing row is compared")
    record = vectorisation_record(args.records, steps["sha256"], host, commit)
    unit = unit_record(args.records, steps["second_sha256"], host, commit)
    seen = args.seen if host == "linux-zen1" else None
    r = Run(host, lanes, files, published, steps, controls, record, unit, seen)
    tables = [unchanged_table(r), rows_table(r)]
    if seen is not None:
        if not seen.is_file():
            raise Refused(f"{seen}: no summary of the figures seen")
        tables.append(seen_table(r))
    tables += [predicted_table(r), verdicts_table(r), simd1_table(r), second_table(r), simd1_pricing_table(r),
               *record_tables(r), *([windows_table(r)] if steps["later"] else []),
               margins_table(r), clocks_table(r)]  # fmt: skip
    inputs = [*sorted(found.values(), key=lambda p: p.name),
              *sorted((f["path"] for f in published.values()), key=lambda p: p.name),
              steps["path"], *(w["path"] for w in steps["later"]), *(controls[name]["path"] for name in sorted(controls)),
              *([r.record_path] if r.record_path else []), *([r.unit_path] if r.unit_path else []),
              *([seen] if seen else [])]  # fmt: skip
    header = [("summary", "simd_rerun_verdict 1"), ("summary_tool", "scripts/simd_rerun_verdict.py"),
              ("registration", "docs/REGISTERED-RUNS.md, 5"), ("host_label", host), ("run_commit", commit),
              ("binary_sha256", steps["sha256"]), ("second_binary_sha256", steps["second_sha256"]),
              ("cxx_flags_as_built", flags), ("cxx_flags_vectorisers_off", " ".join((flags, *OFF_FLAGS))),
              ("inputs", f"{len(inputs)} files"), ("inputs_sha256", inputs_digest(inputs))]  # fmt: skip
    return rs.summary_file(header, tables + group_tables(host, rs.summary_file(header, tables), r.mixed))


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", required=True, choices=sorted(HOSTS))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    for name in DEFAULTS:
        parser.add_argument(f"--{name}", type=pathlib.Path)
    parser.add_argument("--steps", type=pathlib.Path, help="the first step record, in place of the one in --records")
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
