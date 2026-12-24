"""Shared by scripts/simd_call_verdict.py, scripts/branch_counts.py and
scripts/simd_rerun_verdict.py: reading stamped results files, the branch counters a wrapped run
carries, and writing a summary in the results-file syntax of src/results/report.hpp, so that a
reader of that syntax can take a cell by section, row and column.

A summary is a results file of report sections only, with a short header that has none of a
stamped run's keys: a stamped-file reader refuses it as a run, and the report reader reads it.
Loaded by path (importlib), since the scripts run with python3 -I.
"""

import json
import re
import struct

MAGIC = "aadp-results 1"
NAME = re.compile(r"^[a-z0-9_]{1,64}$")
COLUMN = re.compile(r"^[a-z][a-z0-9_]{0,63}$")
ROW_KEY = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
TEXT_CELL = re.compile(r"^[A-Za-z0-9._+:%=/-]{1,64}$")
UNIT = re.compile(r"^[A-Za-z0-9_%/.^-]{1,32}$")
TITLE = re.compile(r"^[A-Za-z0-9 .,:;()+/%='_-]{1,160}$")
EVENTS = ("instructions", "branches", "branch-misses")


class Refused(Exception):
    pass


def sections(text, where):
    """The header lines as a dict, and each section's body lines by name."""
    lines = text.split("\n")
    if not lines or lines[0] != MAGIC:
        raise Refused(f"{where}: not a results file")
    header, bodies, current = {}, {}, None
    for line in lines[1:]:
        if line.startswith("@section "):
            current = line[len("@section "):]
            if current in bodies:
                raise Refused(f"{where}: section {current} twice")
            bodies[current] = []
        elif current is None:
            key, sep, value = line.partition(": ")
            if sep:
                if key in header:
                    raise Refused(f"{where}: header key {key} twice")
                header[key] = value
        else:
            bodies[current].append(line)
    return header, {name: "\n".join(body) for name, body in bodies.items()}


def whole(header, key, where):
    try:
        value = int(header[key])
    except (KeyError, ValueError):
        raise Refused(f"{where}: no whole {key}") from None
    if value <= 0:
        raise Refused(f"{where}: {key} is not positive")
    return value


def benchmark_runs(bodies, where):
    try:
        return json.loads(bodies["benchmark_json"])["benchmarks"]
    except (KeyError, ValueError, TypeError):
        raise Refused(f"{where}: no readable benchmark_json") from None


def run_names(runs):
    return {run.get("run_name", "").split("/")[0] for run in runs}


def aggregate(runs, name, which, where):
    """The one aggregate `which` (mean, cv) of benchmark `name`'s manual time."""
    found = [
        run
        for run in runs
        if run.get("aggregate_name") == which and run.get("run_name", "").split("/")[0] == name
    ]
    if len(found) != 1:
        raise Refused(f"{where}: {len(found)} {which} aggregates of {name}, not 1")
    if which != "cv" and found[0].get("time_unit") != "ns":
        raise Refused(f"{where}: {name}'s {which} is not in ns")
    return float(found[0]["real_time"])


def counters(bodies, where):
    """The wrapper's section: its fixed lines, and each event's count, refusing a multiplexed one."""
    body = bodies.get("branch_counters")
    if body is None:
        raise Refused(f"{where}: no branch_counters section")
    fixed, events = {}, {}
    for line in body.split("\n"):
        word, _, rest = line.partition(" ")
        if word == "event":
            parts = rest.split(" ")
            if len(parts) != 4 or not all(p.isdigit() for p in parts[1:]):
                raise Refused(f"{where}: bad event line {line!r}")
            name, count, enabled, running = parts[0], *map(int, parts[1:])
            if running == 0 or running < enabled:
                raise Refused(f"{where}: {name} was multiplexed ({running} of {enabled} ns)")
            events[name] = count
        elif word:
            fixed[word] = rest
    if fixed.get("multiplexed") != "no":
        raise Refused(f"{where}: multiplexed {fixed.get('multiplexed')}: a multiplexed file is not used")
    if tuple(events) != EVENTS:
        raise Refused(f"{where}: events {list(events)}, not {list(EVENTS)}")
    return fixed, events


def per_call(low, high, where):
    """(count at the higher repetitions - count at 1) / the difference in calls, each event: the
    calls are repetitions x batches per repetition of each file."""
    calls = high["calls"] - low["calls"]
    if calls <= 0:
        raise Refused(f"{where}: the higher run has no more calls than the lower")
    return {e: (high["events"][e] - low["events"][e]) / calls for e in EVENTS}, calls


def real_cell(value):
    """report.hpp's one spelling of a finite double: the shortest %.<p>g that reads back exactly."""
    value = float(value)
    if value != value or value in (float("inf"), float("-inf")):
        raise Refused("a non-finite figure cannot be a cell")
    bits = struct.pack("<d", value)
    for digits in range(1, 18):
        text = "%.*g" % (digits, value)
        if struct.pack("<d", float(text)) == bits:
            return text
    return "%.17g" % value


def text_cell(value):
    if not TEXT_CELL.match(value):
        raise Refused(f"not a text cell: {value!r}")
    return value


def table(name, title, columns, rows, timing=False):
    """One report section. columns: (name, kind, unit); rows: (key, [cell, ...]) with each cell
    already spelled (real_cell, str(int), text_cell)."""
    if not NAME.match(name) or not TITLE.match(title) or title != title.strip():
        raise Refused(f"bad table {name!r} or title")
    lines = [f"@section report_{name}", "type table", f"title {title}", "targets none",
             f"timing {'yes' if timing else 'no'}", "uses_chain no"]  # fmt: skip
    for column, kind, unit in columns:
        if not COLUMN.match(column) or kind not in ("real", "integer", "text") or not UNIT.match(unit):
            raise Refused(f"bad column {column!r}")
        lines.append(f"column {column} {kind} {unit}")
    if not rows:
        raise Refused(f"table {name} has no row")
    for key, cells in rows:
        if not ROW_KEY.match(key) or len(cells) != len(columns):
            raise Refused(f"bad row {key!r} in {name}")
        lines.append(" ".join(["row", key, *cells]))
    return "\n".join(lines) + "\n"


def summary_file(header, tables):
    """A summary: the magic, `key: value` lines, a blank line, then the report sections."""
    lines = [MAGIC] + [f"{key}: {value}" for key, value in header] + [""]
    return "\n".join(lines) + "\n" + "".join(tables)


def read_table(text, name):
    """A summary's table `name` as {row key: {column: cell}}, for tests and for a reader of a
    summary inside these scripts."""
    _, bodies = sections(text, "summary")
    body = bodies.get(f"report_{name}")
    if body is None:
        raise Refused(f"summary has no report_{name}")
    columns, rows = [], {}
    for line in body.split("\n"):
        word, _, rest = line.partition(" ")
        if word == "column":
            columns.append(rest.split(" ")[0])
        elif word == "row":
            key, *cells = rest.split(" ")
            if len(cells) != len(columns):
                raise Refused(f"report_{name}: row {key} has {len(cells)} cells, not {len(columns)}")
            rows[key] = dict(zip(columns, cells, strict=True))
    return rows
