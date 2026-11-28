#!/usr/bin/env python3
"""Rebuilds the rows of references/measured_results.csv from a plan run and compares bytes.

    python3 -I scripts/compare_measured.py <runner-output> <measured_results.csv>

The committed file is the runner's output put into CSV, under a comment header. Only the data
rows are compared. Exit codes: 0 identical; 1 different, which includes a runner output with no
rows; 2 unusable input: wrong arguments, or a committed file with no data rows.
"""

import re
import sys

ROW = re.compile(
    r"^(?P<id>\S+)\s+estimate=(?P<estimate>\S+) reference=(?P<reference>\S+) "
    r"se=(?P<se>\S+) bound=(?P<bound>\S+) (?P<verdict>\S+) condition=\S+$"
)


def runner_rows(text):
    rows = []
    for line in text.splitlines():
        match = ROW.match(line)
        if match:
            rows.append(",".join(match[name] for name in match.groupdict()))
    return rows


def committed_rows(text):
    lines = [line for line in text.splitlines() if line and not line.startswith("#")]
    if not lines or not lines[0].startswith("id,"):
        return None
    return lines[1:]


def compare(produced_text, committed_text):
    """(exit code, message lines) for a runner output against the committed file's text.

    The runner has exited 0 by the time this runs, so an output with no rows is a failure of
    the run (1), not unusable input. A line the row form does not read drops out of the
    produced rows, so the two lists differ and that is a failure too."""
    produced = runner_rows(produced_text)
    committed = committed_rows(committed_text)
    if committed is None or not committed:
        return 2, ["compare_measured: no data rows in the committed file"]
    if not produced:
        return 1, ["compare_measured: DIFFERENT, no result rows in the runner output"]
    if produced == committed:
        return 0, [f"compare_measured: {len(produced)} rows byte-identical"]
    lines = [f"compare_measured: DIFFERENT, {len(produced)} rows against {len(committed)}"]
    for new, old in zip(produced, committed):
        if new != old:
            lines.append(f"  first difference: produced {new}")
            lines.append(f"                    committed {old}")
            break
    return 1, lines


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(argv[1], encoding="utf-8") as file:
        produced_text = file.read()
    with open(argv[2], encoding="utf-8") as file:
        committed_text = file.read()
    code, lines = compare(produced_text, committed_text)
    for line in lines:
        print(line, file=sys.stderr if code == 2 else sys.stdout)
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv))
