#!/usr/bin/env python3
"""The vectorisation record of aadp_bench_simd's scalar loops, read from the compiler's own
optimisation record of a measured build (docs/REGISTERED-RUNS.md, 5).

    python3 -I scripts/simd_vectorisation_record.py --build <build dir> --binary-sha256 <hex>
        --commit <hash> --host <host label> [--out <file>]

It compiles bench/simd_bench.cpp once more with the build's own command from
<build>/compile_commands.json and these arguments added, which ask the compiler's front end for its
optimisation record:

    -Xclang -opt-record-file -Xclang <file> -Xclang -opt-record-format -Xclang yaml

It refuses (exit 2) unless the object it makes is the build's object of that file byte for byte,
and unless <build>/bin/aadp_bench_simd has the given sha256 (the binary the run's step record
names). The driver's flag -fsave-optimization-record is not used: on mac-m4max it adds debug
sections to the object, and the object differs. It also refuses a record, of either unit, that
holds no remark at all of the loop vectoriser's pass, or of the straight-line vectoriser's pass
unless the build's own command switches that one off: a pass that always speaks and is silent
means a record narrowed to one vectoriser, whose every `no` and `none` would be an absence of
remarks.

It reads the record for every timed loop of a scalar row, found by its source text:
- the file as measured at 8bb2116: each math kernel's `<k>-scalar` (the closure that calls the
  kernel through a pointer), `philox-scalar` (PhiloxScalar's block loop in its timed closure) and
  `xoshiro256pp-scalar`;
- the file with Novec<F> and Plain<F> (registration 5): `<k>-novec`, `<k>-plain`, `<k>-indirect`,
  `philox-novec` (PhiloxNovec's loop), `philox-plain` (PhiloxScalar's, as above) and
  `xoshiro256pp-scalar`.
For each: vectorised or not (`in_part` if its copies differ), the widest vectorisation factor (1
when not vectorised), whether the calls of the project's code in the loop's function were all
inlined (`yes`, `no`, or `none` for a loop through a function pointer, of which the record says
nothing) and which were not. A row with no remark, or a `novec` row whose loop is vectorised, is
refused. Beside it, the table simd_slp gives for each row every place where the compiler's other
vectoriser, the straight-line (SLP) one, combined operations in the loop's functions or in a call
of the project's code the loop leaves out of line, by function and source line, or `none`.

It also compiles src/pricer/pricer.cpp, the unit of the scalar pricer that the pricing rows named
scalar run, in the same way, refuses unless its object is the build's byte for byte, and lists
every loop that unit's record reports vectorised, by function, source line and width, or the one
row `none`, and (table pricer_slp) every place in that unit where the straight-line vectoriser
combined operations, or `none`; nothing else of that unit is read.

The file is report sections in the results-file syntax (scripts/report_summary.py), by default
results/<host>/records/simd-vectorisation-<UTC stamp>.txt; its header names the commit, the host,
and the sha256 of the binary and of both objects.

    python3 -I scripts/simd_vectorisation_record.py --unit <source> --unit-object <object>
        --build <build dir> --commit <hash> --host <host label> [--binary <path>
        --binary-sha256 <hex>] [--out <file>]

does the same for one unit of any measured build, for any bench binary: <source> relative to the
root, <object> relative to the build (as in compile_commands.json's output). It refuses unless
the second compile's object is that object byte for byte (and, with --binary, unless the binary
has the given sha256), and writes the table unit_vectorised_loops: every loop the unit's record
reports vectorised, by function, source line and width, or the one row none, and unit_slp, the
straight-line vectoriser's places in the unit. <source>, <object> and <path> must be relative,
with no `..`, so that the record names no place outside the tree. By default
results/<host>/records/unit-vectorisation-<stem>-<UTC stamp>.txt.

    python3 -I scripts/simd_vectorisation_record.py --read <record.yaml> [--source <cpp>]

prints the table from a record already made, compiling nothing.
"""

import argparse
import datetime
import hashlib
import importlib.util
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "bench/simd_bench.cpp"
OBJECT = "CMakeFiles/aadp_bench_simd.dir/bench/simd_bench.cpp.o"
BINARY = "bin/aadp_bench_simd"
PRICER = "src/pricer/pricer.cpp"
PRICER_OBJECT = "CMakeFiles/aadp_pricer.dir/src/pricer/pricer.cpp.o"
RECORD_ARGS = "-Xclang -opt-record-file -Xclang {file} -Xclang -opt-record-format -Xclang yaml"
KERNELS = (("exp", "InlineExp"), ("log", "InlineLog"), ("inverse-normal", "InlineInverseNormal"),
           ("normal-cdf", "InlineNormalCdf"))  # fmt: skip
NOVEC = "for (std::size_t i = 0; i < n; ++i) out[i] = F(in[i]);"
PLAIN = "for (std::size_t i = 0; i < in.size(); ++i) out[i] = F(in[i]);"
INDIRECT = "for (std::size_t i = 0; i < in->size(); ++i) {"
XOSHIRO = "for (std::uint64_t& word : out) word = generator.Next();"
PHILOX_PLAIN = "void PhiloxScalar("
PHILOX_NOVEC = "void PhiloxNovec("
LOOP_PASS = "loop-vectorize"
SLP_PASS = "slp-vectorizer"


class Refused(Exception):
    pass


def report_summary():
    sys.dont_write_bytecode = True  # importing leaves no scripts/__pycache__ in the tracked tree
    spec = importlib.util.spec_from_file_location("report_summary", ROOT / "scripts" / "report_summary.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def once(lines, want, what):
    at = [i + 1 for i, line in enumerate(lines) if line == want]
    if len(at) != 1:
        raise Refused(f"{SOURCE}: {what} `{want}` occurs {len(at)} times, not once")
    return at[0]


def first_loop_in(lines, marker):
    starts = [i for i, line in enumerate(lines) if marker in line]
    if len(starts) != 1:
        raise Refused(f"{SOURCE}: `{marker}` occurs {len(starts)} times, not once")
    loops = [i + 1 for i, line in enumerate(lines) if i > starts[0] and line.startswith("for (")]
    if not loops:
        raise Refused(f"{SOURCE}: no loop after `{marker}`")
    return loops[0]


def template_of(form, inline_name):
    return f"5{form}IXadL_ZNS_{len(inline_name)}{inline_name}Ed"


def loops_of(text):
    """(row, source line, function mark or "", calls read) for each timed scalar loop."""
    lines = [line.strip() for line in text.splitlines()]
    indirect = once(lines, INDIRECT, "the indirect loop")
    philox_plain = first_loop_in(lines, PHILOX_PLAIN)
    xoshiro = once(lines, XOSHIRO, "the xoshiro256++ loop")
    if NOVEC not in lines and PLAIN not in lines:  # the file as measured at 8bb2116
        rows = [(f"{k}-scalar", indirect, "", False) for k, _ in KERNELS]
        rows.append(("philox-scalar", philox_plain, "9AddPhilox", True))
    else:
        novec, plain = once(lines, NOVEC, "the novec loop"), once(lines, PLAIN, "the plain loop")
        rows = []
        for k, inline_name in KERNELS:
            rows += [(f"{k}-novec", novec, template_of("Novec", inline_name), True),
                     (f"{k}-plain", plain, template_of("Plain", inline_name), True),
                     (f"{k}-indirect", indirect, "", False)]  # fmt: skip
        rows.append(("philox-novec", first_loop_in(lines, PHILOX_NOVEC), "11PhiloxNovec", True))
        rows.append(("philox-plain", philox_plain, "9AddPhilox", True))
    rows.append(("xoshiro256pp-scalar", xoshiro, "10AddXoshiro", True))
    return rows


def indirect_function(f):
    """The math closure: the timed closure made in PrepareMath (not the lane closures, whose loops
    stand on other lines)."""
    return "function6__func" in f and "11PrepareMath" in f


DOC = re.compile(r"^--- !(\w+)\s*$")
FIELD = re.compile(r"^(Pass|Name|Function):\s+(.*?)\s*$")
ARG = re.compile(r"^  - (\w+):\s+(.*?)\s*$")
LOC = re.compile(r"File:\s*(.*?),\s*Line:\s*(\d+),\s*Column:\s*(\d+)")


def unquote(value):
    if len(value) >= 2 and value[0] == value[-1] == "'":
        return value[1:-1].replace("''", "'")
    if len(value) >= 2 and value[0] == value[-1] == '"':
        return value[1:-1]
    return value


def remarks(path):
    """Each remark of a YAML optimisation record: kind, Pass, Name, Function, its own DebugLoc as
    (file, line) and its arguments as a list of (key, value)."""
    cur, loc = None, None
    with open(path, encoding="utf-8", errors="replace") as h:
        for raw in h:
            line = raw.rstrip("\n")
            m = DOC.match(line)
            if m:
                if cur is not None:
                    yield cur
                cur, loc = {"kind": m[1], "args": [], "loc": None}, None
                continue
            if cur is None:
                continue
            if loc is not None:
                loc += " " + line.strip()
                if "}" in line:
                    m = LOC.search(loc)
                    cur["loc"] = (unquote(m[1]), int(m[2])) if m else None
                    loc = None
                continue
            if line.startswith("DebugLoc:"):
                loc = line
                if "}" in line:
                    m = LOC.search(loc)
                    cur["loc"] = (unquote(m[1]), int(m[2])) if m else None
                    loc = None
                continue
            m = FIELD.match(line)
            if m:
                cur[m[1]] = unquote(m[2])
                continue
            m = ARG.match(line)
            if m:
                cur["args"].append((m[1], unquote(m[2])))
    if cur is not None:
        yield cur


def short_name(mangled):
    """A nested name `_ZN<len><id>...E...` as `a::b::c`; anything else as it is, cut to 64."""
    if not mangled.startswith("_ZN"):
        return mangled[:64]
    parts, rest = [], mangled[3:]
    while (n := re.match(r"\d+", rest)) and len(rest) >= len(n[0]) + int(n[0]):
        size = int(n[0])
        parts.append(rest[len(n[0]) : len(n[0]) + size])
        rest = rest[len(n[0]) + size :]
    if not parts or not rest.startswith("E"):
        return mangled[:64]
    name = "::".join("anon" if p == "_GLOBAL__N_1" else p for p in parts)
    return name[:64]


def where(r):
    """A remark's place as `<file basename>:<line>`, or `unknown`."""
    return f"{os.path.basename(r['loc'][0])}:{r['loc'][1]}" if r["loc"] else "unknown"


def cell_name(function):
    """A function's short name as a text cell: characters a cell cannot hold become `_`."""
    return re.sub(r"[^A-Za-z0-9._+:%=/-]", "_", short_name(function))[:64]


def read_record(yaml_path, source_text, source_name="simd_bench.cpp"):
    """The table's rows, (row, vectorised, width, inlined, out_of_line), and the straight-line
    vectoriser's sites for each row, (row, function, source line): every place the record shows
    the SLP vectoriser at work in the loop's functions or in a call of the project's code the loop
    leaves out of line."""
    loops = loops_of(source_text)
    wanted = {line for _, line, _, _ in loops}
    at_line = {}  # line -> {function: {"vf": int, "vectorised": bool}}
    missed_calls = {}  # function -> set of callee short names
    slp = {}  # function -> set of places
    for r in remarks(yaml_path):
        if r.get("Pass") == SLP_PASS:
            if r["kind"] == "Passed":
                slp.setdefault(r.get("Function", ""), set()).add(where(r))
            continue
        if r.get("Pass") == "inline" and r["kind"] == "Missed":
            args = dict(r["args"])
            callee, caller = args.get("Callee", ""), args.get("Caller", "")
            if callee.startswith("_ZN4aadp") or "_GLOBAL__N_1" in callee:
                missed_calls.setdefault(caller, set()).add(short_name(callee))
            continue
        if r.get("Pass") != "loop-vectorize" or not r["loc"]:
            continue
        file, line = r["loc"]
        if os.path.basename(file) != source_name or line not in wanted:
            continue
        entry = at_line.setdefault(line, {}).setdefault(r.get("Function", ""), {"vf": 1, "vectorised": False})
        if r["kind"] == "Passed" and r.get("Name") == "Vectorized":
            entry["vectorised"] = True
            entry["vf"] = max(entry["vf"], int(dict(r["args"]).get("VectorizationFactor", "1")))
    rows, slp_rows = [], []
    for key, line, mark, calls in loops:
        pick = (lambda f, mark=mark: mark in f) if mark else indirect_function
        functions = {f: e for f, e in at_line.get(line, {}).items() if pick(f)}
        if not functions:
            raise Refused(f"{key}: the record has no loop-vectorize remark for its loop (line {line})")
        flags = [e["vectorised"] for e in functions.values()]
        word = "yes" if all(flags) else "no" if not any(flags) else "in_part"
        if key.endswith("-novec") and word != "no":
            raise Refused(f"{key}: the record shows the loop vectorised ({word}); a novec loop must not be")
        out = []
        if calls:
            out = sorted(set().union(*(missed_calls.get(f, set()) for f in functions)))
            inlined, out_text = ("no", "+".join(out)) if out else ("yes", "none")
        else:
            inlined, out_text = "none", "through_a_pointer"
        rows.append((key, word, max(e["vf"] for e in functions.values()), inlined, out_text))
        sites = sorted({(cell_name(f), w) for f, places in slp.items() if f in functions or short_name(f) in out
                        for w in places})  # fmt: skip
        slp_rows += [(key, f, w) for f, w in sites] or [(key, "none", "none")]
    return rows, slp_rows


def slp_sites(yaml_path):
    """Every place the record shows the straight-line vectoriser at work: (function, place)."""
    return sorted({(cell_name(r.get("Function", "")), where(r)) for r in remarks(yaml_path)
                   if r.get("Pass") == SLP_PASS and r["kind"] == "Passed"})  # fmt: skip


def slp_table_text(rs, rows, name, unit):
    """rows: (key, function, place) with keys `<loop>` (one table of the bench's loops) or None
    (a unit's sites); each key's rows numbered from 1, or the one row `<key>.0 none none`."""
    columns = [("function", "text", "-"), ("source_line", "text", "-")]
    cells, count = [], {}
    for key, f, w in rows:
        if f == "none":
            cells.append((f"{key}.0", [rs.text_cell("none"), rs.text_cell("none")]))
            continue
        count[key] = count.get(key, 0) + 1
        cells.append((f"{key}.{count[key]}", [rs.text_cell(f), rs.text_cell(w[:64])]))
    title = f"Where the straight-line vectoriser combined operations in {unit} (row .0: nowhere)"
    return rs.table(name, title, columns, cells)


def vectorised_loops(yaml_path):
    """Every loop the record of the pricer's unit reports vectorised: (function, file:line, width),
    one entry a function and line, in order; nothing else of that unit is read."""
    found = {}
    for r in remarks(yaml_path):
        if r.get("Pass") == "loop-vectorize" and r["kind"] == "Passed" and r.get("Name") == "Vectorized":
            where = f"{os.path.basename(r['loc'][0])}:{r['loc'][1]}" if r["loc"] else "unknown"
            key = (short_name(r.get("Function", "")), where)
            width = int(dict(r["args"]).get("VectorizationFactor", "1"))
            found[key] = max(found.get(key, 1), width)
    return [(f, w, vf) for (f, w), vf in sorted(found.items())]


def loops_table_text(rs, rows, name, unit):
    columns = [("function", "text", "-"), ("source_line", "text", "-"), ("width", "integer", "lanes")]
    if rows:
        cells = [(f"loop-{i + 1}", [rs.text_cell(f[:64]), rs.text_cell(w[:64]), str(vf)]) for i, (f, w, vf) in enumerate(rows)]
    else:
        cells = [("none", [rs.text_cell("none"), rs.text_cell("none"), "0"])]
    title = f"Loops of {unit} the record reports vectorised (row none: no such loop)"
    return rs.table(name, title, columns, cells)


def unit_loops(build, root, work, rel, object_rel):
    """A unit's second compile, refused unless its object is the measured one byte for byte; then
    every loop its record reports vectorised. Returns (rows, compiler, the object's sha256)."""
    obj, record, compiler = compile_record(build, root, work, rel)
    measured = build / object_rel
    if not measured.is_file() or obj.read_bytes() != measured.read_bytes():
        raise Refused(f"the second compile's object is not {object_rel} byte for byte; no record is made")
    return vectorised_loops(record), compiler, sha256(measured), slp_sites(record)


def make_unit(args):
    """--unit mode: one unit of any measured build, for any bench binary."""
    rs = report_summary()
    # The record names these paths: relative ones only, so that no record carries a place
    # outside the tree.
    for option, value in (("--unit", args.unit), ("--unit-object", args.unit_object), ("--binary", args.binary)):
        if value and (Path(value).is_absolute() or ".." in Path(value).parts):
            raise Refused(f"{option} {value}: not a path inside the root or the build")
    root = Path(args.root).resolve()
    build = Path(args.build).resolve()
    if not re.fullmatch(r"[0-9a-f]{40}", args.commit):
        raise Refused("--commit is not a full commit hash")
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", args.host):
        raise Refused("--host is not a host label")
    header = [("summary", "unit_vectorisation 1"), ("summary_tool", "scripts/simd_vectorisation_record.py"),
              ("commit", args.commit), ("host_label", args.host), ("build_dir", build.name), ("unit", args.unit),
              ("unit_sha256", sha256(root / args.unit))]  # fmt: skip
    if args.binary or args.binary_sha256:
        if not (args.binary and args.binary_sha256) or not re.fullmatch(r"[0-9a-f]{64}", args.binary_sha256):
            raise Refused("--binary and --binary-sha256 (64 lowercase hex digits) go together")
        if not (build / args.binary).is_file() or sha256(build / args.binary) != args.binary_sha256:
            raise Refused(f"{args.binary}: its sha256 is not the measured binary's {args.binary_sha256}")
        header += [("binary", args.binary), ("binary_sha256", args.binary_sha256)]
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    default = root / "results" / args.host / "records" / f"unit-vectorisation-{Path(args.unit).stem}-{stamp}.txt"
    out = Path(args.out or default).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    work = out.parent / (out.name + ".work")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    try:
        rows, compiler, object_sha, sites = unit_loops(build, root, work, args.unit, args.unit_object)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    header += [("compiler", os.path.basename(compiler)), ("record_arguments", RECORD_ARGS.format(file="<file>")),
               ("object", args.unit_object), ("object_sha256", object_sha)]  # fmt: skip
    tables = [loops_table_text(rs, rows, "unit_vectorised_loops", args.unit),
              slp_table_text(rs, [("site", f, w) for f, w in sites] or [("site", "none", "none")], "unit_slp", args.unit)]
    out.write_text(rs.summary_file(header, tables),
                   encoding="utf-8")  # fmt: skip
    print(f"simd_vectorisation_record: wrote {out.name}: {len(rows)} vectorised loops; object as measured")


def table_text(rs, rows):
    columns = [("vectorised", "text", "-"), ("width", "integer", "lanes"), ("inlined", "text", "-"),
               ("out_of_line", "text", "-")]  # fmt: skip
    cells = [(key, [rs.text_cell(w), str(vf), rs.text_cell(i), rs.text_cell(o[:64])]) for key, w, vf, i, o in rows]
    title = "Timed scalar loops of aadp_bench_simd as the compiler's optimisation record reads them"
    return rs.table("simd_vectorisation", title, columns, cells)


def silent_passes(record, argv):
    """The vectorisers' passes of which the record holds no remark at all, passed, missed or
    analysis. Each speaks for a unit with a loop or a straight-line store that the build lets it
    look at, so a silent one means a record narrowed to the other pass, or made without its
    arguments, and every `none` read from it would be an absence of remarks, not of vectorising.
    The straight-line pass is not looked for when the build's own command switches it off
    (-fno-slp-vectorize, the last of it and -fslp-vectorize); the loop pass speaks of every loop
    even under -fno-vectorize, that vectorising was not forced."""
    spoke = {r.get("Pass") for r in remarks(record)}
    slp_flags = [a for a in argv if a in ("-fslp-vectorize", "-fno-slp-vectorize")]
    wanted = [LOOP_PASS] if slp_flags[-1:] == ["-fno-slp-vectorize"] else [LOOP_PASS, SLP_PASS]
    return [p for p in wanted if p not in spoke]


def compile_record(build, root, work, rel):
    """The second compile; returns (object path, record path). Refused if the record holds no
    remark of one of the two vectorisers' passes (silent_passes)."""
    source = (root / rel).resolve()
    with open(build / "compile_commands.json", encoding="utf-8") as h:
        entries = json.load(h)
    match = [e for e in entries if Path(e["directory"], e["file"]).resolve() == source]
    if len(match) != 1:
        raise Refused(f"{build}/compile_commands.json: {len(match)} commands for {rel}, not one")
    entry = match[0]
    argv = entry.get("arguments") or shlex.split(entry["command"])
    kept, skip = [], False
    for a in argv:
        if skip:
            skip = False
        elif a == "-o":
            skip = True
        elif a != "-c" and Path(entry["directory"], a).resolve() != source:
            kept.append(a)
    obj, record = work / (Path(rel).stem + ".o"), work / (Path(rel).stem + ".opt.yaml")
    added = RECORD_ARGS.format(file=record).split()
    done = subprocess.run([*kept, *added, "-o", str(obj), "-c", str(source)], cwd=entry["directory"],
                          capture_output=True, text=True, check=False)  # fmt: skip
    if done.returncode != 0 or not obj.is_file() or not record.is_file():
        raise Refused(f"the second compile failed (exit {done.returncode}): {done.stderr.strip()[-300:]}")
    silent = silent_passes(record, kept)
    if silent:
        raise Refused(f"{rel}: the record holds no remark of the {' or the '.join(silent)} pass, passed, missed or "
                      "analysis; a record narrowed to one vectoriser, or made without its arguments, is not read")
    return obj, record, kept[0]



def make(args):
    rs = report_summary()
    root = Path(args.root).resolve()
    build = Path(args.build).resolve()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", args.host):
        raise Refused("--host is not a host label")
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    out = Path(args.out or root / "results" / args.host / "records" / f"simd-vectorisation-{stamp}.txt").resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    binary, measured = build / BINARY, build / OBJECT
    if not re.fullmatch(r"[0-9a-f]{64}", args.binary_sha256):
        raise Refused("--binary-sha256 is not 64 lowercase hex digits")
    if not re.fullmatch(r"[0-9a-f]{40}", args.commit):
        raise Refused("--commit is not a full commit hash")
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", args.host):
        raise Refused("--host is not a host label")
    if not binary.is_file() or sha256(binary) != args.binary_sha256:
        raise Refused(f"{BINARY}: its sha256 is not the measured binary's {args.binary_sha256}")
    work = out.parent / (out.name + ".work")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    try:
        obj, record, compiler = compile_record(build, root, work, SOURCE)
        if not measured.is_file() or obj.read_bytes() != measured.read_bytes():
            raise Refused(f"the second compile's object is not {OBJECT} byte for byte; no record is made")
        source_text = (root / SOURCE).read_text(encoding="utf-8")
        rows, slp_rows = read_record(record, source_text)
        pricer_rows, _, pricer_sha, pricer_sites = unit_loops(build, root, work, PRICER, PRICER_OBJECT)
        header = [("summary", "simd_vectorisation 1"), ("summary_tool", "scripts/simd_vectorisation_record.py"),
                  ("registration", "docs/REGISTERED-RUNS.md, 5"), ("commit", args.commit),
                  ("host_label", args.host), ("build_dir", build.name), ("compiler", os.path.basename(compiler)),
                  ("record_arguments", RECORD_ARGS.format(file="<file>")),
                  ("source_sha256", hashlib.sha256(source_text.encode()).hexdigest()),
                  ("object_sha256", sha256(measured)), ("binary_sha256", args.binary_sha256),
                  ("pricer_object_sha256", pricer_sha)]  # fmt: skip
        tables = [table_text(rs, rows), slp_table_text(rs, slp_rows, "simd_slp", "each timed loop's functions"),
                  loops_table_text(rs, pricer_rows, "pricer_vectorised_loops", PRICER),
                  slp_table_text(rs, [("site", f, w) for f, w in pricer_sites] or [("site", "none", "none")],
                                 "pricer_slp", PRICER)]  # fmt: skip
        text = rs.summary_file(header, tables)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    out.write_text(text, encoding="utf-8")
    print(f"simd_vectorisation_record: wrote {out.name}: {len(rows)} loops; object and binary as measured")


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    for name in ("--build", "--binary-sha256", "--commit", "--host", "--out", "--read", "--source", "--unit",
                 "--unit-object", "--binary"):  # fmt: skip
        p.add_argument(name)
    p.add_argument("--root", default=str(ROOT))
    args = p.parse_args(argv)
    try:
        if args.unit or args.unit_object:
            if not (args.unit and args.unit_object and args.build and args.commit and args.host):
                p.error("--unit needs --unit-object, --build, --commit and --host")
            make_unit(args)
            return 0
        if args.read:
            rs = report_summary()
            source = Path(args.source or Path(args.root) / SOURCE)
            text = source.read_text(encoding="utf-8")
            rows, slp_rows = read_record(args.read, text, source.name)
            sys.stdout.write(table_text(rs, rows) + slp_table_text(rs, slp_rows, "simd_slp", "each timed loop's functions"))
            return 0
        if not (args.build and args.binary_sha256 and args.commit and args.host):
            p.error("--build, --binary-sha256, --commit and --host are needed, or --read")
        make(args)
        return 0
    except Refused as e:
        print(f"simd_vectorisation_record: refused: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
