#!/usr/bin/env python3
"""Fails if measured code differs from what the reported runs were measured on, comments aside.

    python3 -I scripts/check_measured_sources.py check [--root <dir>] [--table <file>]
    python3 -I scripts/check_measured_sources.py history [--root <dir>] [--table <file>]
    python3 -I scripts/check_measured_sources.py strip <file> [--rule <rule>]
    python3 -I scripts/check_measured_sources.py write [--root <dir>] [--table <file>]

The table, scripts/measured_sources.csv, names every file compiled into or run by a reported
benchmark or report, with its class, the commit its reported runs were measured at, the commit
whose text the row holds (pinned), how its text is compared, its line count and SHA-256 after
that comparison's normalisation, and why it is in the table. Its header says which files are in
it and why. Three classes:
  timed     the code a reported figure times or rests on. Pinned is always the measured commit:
            nothing but comments may differ from it, ever.
  stamping  code of src/results and the stamp that a benchmark binary or the stamp links, which
            writes and checks results files outside any timed region. It may change, but only
            as a recorded change: pinned names the commit of its last deliberate change, and
            why says what changed and why no timing can depend on it.
  remeasure-pending
            timed code changed under a registered run that will measure it again, not yet
            measured again. Measured stays the commit the published figures were measured at;
            pinned names the commit of the change, in two steps as for a stamping row. why is
            exactly "registered run <n>; waits for: <host> [<host>...]": an entry of
            docs/REGISTERED-RUNS.md whose text names the file's path, and the hosts, folders
            under results/, whose published rows are still of the earlier file. A row whose file
            is the same as at its measured commit, by its rule, is refused, and so is an empty
            list: the class holds a change that a host waits for, or nothing. The commit that
            places one host's files of the run takes that host off the list; the one that takes
            the last host off sets measured and pinned to the commit measured and the class back
            to timed.

check needs no history, so it runs on a clone of one commit and on an export with no .git. It
normalises every file of the table as it is in the tree and compares the line count and hash
with the table's. It also fails on a file under the measured folders that the table does not
list (a file git tracks, or with no .git every file but build/ and data/), on a row whose file is
gone, and on a header that a C or C++ row includes, by #include "..." or #import "...", from
inside the tree, that the table does not list. It refuses a remeasure-pending row whose why is
not of its form, whose registration is missing or does not name the file, or whose list names a
host with no folder under results/, and, where the tree holds its history, one whose file is as
at its measured commit, that commit read through scripts/commit_ids.csv as below. Where the tree
holds its history but not that commit, through the map or itself, or that commit has no such
file, the comparison is not made: a NOT COMPARED line names the row's path, the commit and which
of the two it is, and the closing line counts such rows (it is unchanged when there are none).
The exit does not change for it; history is the mode that refuses then. Its last lines, on every
run, list the stamping files whose pinned commit is not their measured one and every
remeasure-pending file with the hosts that wait: the code that differs from what was measured.

history recomputes every row's line count and hash from `git show <commit>:<path>`, where
<commit> is the row's pinned commit read through scripts/commit_ids.csv as below, so the table
cannot hold a hash that its commit does not give, and refuses a remeasure-pending row as check
does, comparing its pinned text with its measured commit's, read the same way. It needs those
commits: where one is not in the repository (a clone of one commit), it says so and exits 77, and
nothing is judged. write recomputes the same two columns into the table: from git, read the same
way, or from the tree for an uncommitted row.

The table's commit ids are the ones the results files carry, and those files are not edited. This
repository's history was rewritten (the rewritten history was published on 2026-12-05), and every
commit id changed, so an id of the history before is not in a clone of this one.
scripts/commit_ids.csv, read from --root, says for such an id which commit of this history has the
same tree: columns cited_id (the id as the table carries it or as docs/REGISTERED-RUNS.md cites
it, at least 7 hex digits, its length not otherwise checked), commit and tree, each a full hash,
rows sorted by cited_id. Every git question the script asks about a table id, in every mode,
goes through one resolver. An id with a row is read at the row's commit, always; it fails if that
commit's tree is not the row's tree, and, where the cited id is in the repository too, if its tree
is not the row's tree. An id with no row is read at itself. Either way the commit read must be
HEAD or an ancestor of it, not merely an object of the repository, or it fails; where it is not in
the repository at all, history and write exit 77 as above, and check prints a NOT COMPARED line
for a remeasure-pending row's measured commit as above. The row's
commit is not trusted to be the one measured: history still recomputes every line count and hash
at it, and history reads every row of the map through the same resolver, so a row of the page's
is held to its tree and its ancestry too. Every mode that reads the table refuses a map not of its
form: those three columns, the cited id of 7 to 40 hex digits and the other two full hashes, rows
sorted by cited_id, no cited id that matches two rows (equal, or one a prefix of the other), and no
row whose cited id the table does not carry and docs/REGISTERED-RUNS.md does not cite as a whole
hex word, not inside a longer one. So the map holds ids of the table and of that page, and no
other. No map is a map with no rows.

Re-pinning a stamping row after a deliberate change: in the commit that makes the change, set
the row's pinned to "uncommitted", write in why what changed and why no timing can depend on it,
and run write; in the next commit, set pinned to that commit's full hash and run history. A
remeasure-pending row is pinned the same way, its registration already in the tree.

Rules, each keeping every line where it was, so __LINE__ and an assertion's line cannot move:
  c        C, C++, Objective-C++ and Metal. Each comment, // or /* */, becomes one space and
           keeps its newlines; a // comment whose line ends in a backslash goes on, as the
           compiler reads it. String and character literals, raw strings with any delimiter and
           prefix, and digit separators (1'000) are code and kept byte for byte, so a // or /*
           inside one is not a comment. Then trailing blanks are dropped from every line.
  hash     Shell and CMake. A line whose first non-blank character is # becomes empty, except
           line 1 when it starts with #! and a CMake bracket comment (#[[ or #[=[), which are
           kept. A # after code on the same line is kept as code. Trailing blanks are dropped.
  exact    No normalisation: data files, JSON, and the two sources CMake embeds as text in the
           Metal library string (cmake/area_metal.cmake), whose comments are bytes of the binary.
  lookup   scripts/run_bench.sh: the hash rule with every empty line dropped, then the lines
           from the one that is exactly "measure=" up to the next line starting "reason=", not
           included, become one line "<measuring wrapper look-up>". Those lines only find the path
           of the measuring wrapper; the command, its arguments, pinning and environment are built
           after them and are compared. Both anchors must be there. Line numbers of a shell script
           are compiled into nothing, so this rule, unlike the others, does not keep them: a
           comment of any length and the look-up may change the line count.

Exit codes: 0 all as recorded, 1 a difference (a resolved commit with another tree than the map's,
or off the history of HEAD, among them), 2 could not run (a table or map not of its form among
them), 77 (history, write) a pinned commit is not in the repository. Standard library only.
"""

import argparse
import csv
import hashlib
import io
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True  # importing leaves no scripts/__pycache__ in the tracked tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import git_environment  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_ROOT = os.path.dirname(HERE)
TABLE = "scripts/measured_sources.csv"
COLUMNS = ["path", "class", "measured", "pinned", "rule", "lines", "sha256", "why"]
MAP = "scripts/commit_ids.csv"
MAP_COLUMNS = ["cited_id", "commit", "tree"]
FULL = re.compile(r"[0-9a-f]{40}")
CITED = re.compile(r"[0-9a-f]{7,40}")
PENDING = "remeasure-pending"
CLASSES = ("timed", "stamping", PENDING)
RULES = ("c", "hash", "exact", "lookup")
UNCOMMITTED = "uncommitted"
SKIP = 77
REGISTRATIONS = "docs/REGISTERED-RUNS.md"
RESULTS = "results"
WAITS = re.compile(r"registered run ([1-9][0-9]*); waits for:((?: [A-Za-z0-9][A-Za-z0-9._-]*)*)")

# The measured folders and files, every file of which must be in the table. Files elsewhere are
# there because a measured file includes them, a measured binary links them, or they set the
# bench builds' flags; the table's header lists them.
MEASURED_PREFIXES = (
    "src/ad/", "src/pricer/", "src/mc/", "src/math/", "src/rng/", "src/simd/", "src/f32/",
    "src/metal/", "src/svi/", "src/data/", "src/platform/", "bench/",
    "tools/metal_report/", "tools/quote_sensitivity_report/", "tools/local_vol_report/",
    "tools/svi_fit/", "tools/essvi_report/",
)
MEASURED_FILES = ("scripts/run_bench.sh",)

# Where #include "..." is looked for: the including file's folder, then the include directories
# the build gives measured targets (cmake/AadpTargets.cmake, area_aad_bench, area_quantlib,
# area_oracle). Every candidate that exists counts, so an ambiguous name is held both ways.
INCLUDE_BASES = ("src", "bench", "tests", "tools/quadrature", "tools/run_oracles")
INCLUDE = re.compile(r'^[ \t]*#[ \t]*(?:include|import)[ \t]*"([^"\n]+)"', re.MULTILINE)

RAW_PREFIXES = {"R", "LR", "uR", "UR", "u8R"}
IDENT_START = re.compile(r"[A-Za-z_]")
IDENT = re.compile(r"[A-Za-z0-9_]*")
LOOKUP_LINE = "<measuring wrapper look-up>"


class LexError(Exception):
    pass


def _line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def strip_c(text):
    """The text with every C or C++ comment replaced by one space, newlines and literals kept."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "/":
            start = i
            i += 2
            out.append(" ")
            while i < n:
                if text[i] == "\n":
                    j = i - 1
                    if j > start + 1 and text[j] == "\r":
                        j -= 1
                    if j > start + 1 and text[j] == "\\":
                        out.append("\n")
                        i += 1
                        continue
                    break
                i += 1
            continue
        if c == "/" and nxt == "*":
            end = text.find("*/", i + 2)
            if end < 0:
                raise LexError(f"line {_line_of(text, i)}: unterminated /* comment")
            out.append(" ")
            out.append("\n" * text.count("\n", i, end))
            i = end + 2
            continue
        if c == '"':
            i = _copy_quoted(text, i, '"', out)
            continue
        if c == "'":
            i = _copy_quoted(text, i, "'", out)
            continue
        if c.isdigit() or (c == "." and nxt.isdigit()):
            # A pp-number: digits, letters, dots, signs after an exponent and digit separators.
            j = i + 1
            while j < n:
                d = text[j]
                if d.isalnum() or d in "._":
                    j += 1
                elif d in "+-" and text[j - 1] in "eEpP":
                    j += 1
                elif d == "'" and j + 1 < n and (text[j + 1].isalnum() or text[j + 1] == "_"):
                    j += 2
                else:
                    break
            out.append(text[i:j])
            i = j
            continue
        if IDENT_START.match(c):
            j = IDENT.match(text, i + 1).end()
            word = text[i:j]
            out.append(word)
            i = j
            if word in RAW_PREFIXES and i < n and text[i] == '"':
                i = _copy_raw(text, i, out)
            continue
        out.append(c)
        i += 1
    stripped = "".join(out)
    if stripped.count("\n") != text.count("\n"):
        raise LexError("the stripped text lost or gained a line")
    return _drop_trailing_blanks(stripped)


def _copy_quoted(text, i, quote, out):
    j = i + 1
    n = len(text)
    while j < n:
        d = text[j]
        if d == "\\":
            j += 2
            continue
        if d == quote:
            out.append(text[i:j + 1])
            return j + 1
        if d == "\n":
            break
        j += 1
    kind = "string" if quote == '"' else "character"
    raise LexError(f"line {_line_of(text, i)}: unterminated {kind} literal")


def _copy_raw(text, i, out):
    open_paren = text.find("(", i + 1)
    delimiter = text[i + 1:open_paren] if open_paren >= 0 else None
    if delimiter is None or len(delimiter) > 16 or re.search(r'[\s()\\"]', delimiter):
        raise LexError(f"line {_line_of(text, i)}: malformed raw string")
    close = text.find(")" + delimiter + '"', open_paren + 1)
    if close < 0:
        raise LexError(f"line {_line_of(text, i)}: unterminated raw string")
    end = close + len(delimiter) + 2
    out.append(text[i:end])
    return end


def _drop_trailing_blanks(text):
    return "\n".join(line.rstrip(" \t") for line in text.split("\n"))


def strip_hash(text):
    lines = text.split("\n")
    for k, line in enumerate(lines):
        body = line.lstrip(" \t")
        if not body.startswith("#"):
            continue
        if k == 0 and line.startswith("#!"):
            continue
        if body.startswith("#[[") or body.startswith("#[="):
            continue
        lines[k] = ""
    return _drop_trailing_blanks("\n".join(lines))


def strip_lookup(text):
    lines = [line for line in strip_hash(text).split("\n") if line]
    try:
        start = lines.index("measure=")
    except ValueError:
        raise LexError('no line "measure=" opens the look-up of the measuring wrapper') from None
    for end in range(start + 1, len(lines)):
        if lines[end].startswith("reason="):
            return "\n".join(lines[:start] + [LOOKUP_LINE] + lines[end:])
    raise LexError('no line starting "reason=" closes the look-up of the measuring wrapper')


def normalise(text, rule):
    if rule == "c":
        return strip_c(text)
    if rule == "hash":
        return strip_hash(text)
    if rule == "lookup":
        return strip_lookup(text)
    if rule == "exact":
        return text
    raise LexError(f"unknown rule {rule}")


def digest(text, rule):
    """(line count, sha256 hex) of the normalised text. Lines are counted as newlines."""
    norm = normalise(text, rule)
    return norm.count("\n"), hashlib.sha256(norm.encode("utf-8", "surrogateescape")).hexdigest()


def decode(data):
    return data.decode("utf-8", "surrogateescape")


def _fail(message):
    raise SystemExit(f"check_measured_sources: {message}")


def read_table(path):
    with open(path, encoding="utf-8") as h:
        body = [line for line in h if not line.startswith("#")]
    reader = csv.DictReader(io.StringIO("".join(body)))
    if reader.fieldnames != COLUMNS:
        _fail(f"the table's columns must be {','.join(COLUMNS)}")
    rows = []
    seen = set()
    full = re.compile(r"[0-9a-f]{40}")
    for row in reader:
        p = row["path"]
        if row["class"] not in CLASSES:
            _fail(f"{p}: unknown class {row['class']}")
        if row["rule"] not in RULES:
            _fail(f"{p}: unknown rule {row['rule']}")
        if not full.fullmatch(row["measured"]):
            _fail(f"{p}: measured must be a full commit hash")
        if not (full.fullmatch(row["pinned"]) or
                (row["pinned"] == UNCOMMITTED and row["class"] in ("stamping", PENDING))):
            _fail(f"{p}: pinned must be a full commit hash, or uncommitted for a stamping or "
                  f"{PENDING} row")
        if row["class"] == "timed" and row["pinned"] != row["measured"]:
            _fail(f"{p}: a timed row is pinned to its measured commit, always")
        if row["class"] == PENDING and row["pinned"] == row["measured"]:
            _fail(f"{p}: a {PENDING} row is pinned to the commit of its change, not its "
                  f"measured commit")
        if not row["why"].strip():
            _fail(f"{p}: why is empty")
        if p in seen:
            _fail(f"{p}: listed twice")
        seen.add(p)
        rows.append(row)
    return rows


def read_map(root, rows):
    """{cited_id: (commit, tree)} from the map in root, refused unless of its form; {} when
    there is no map."""
    path = os.path.join(root, MAP)
    if not os.path.isfile(path):
        return {}
    with open(path, encoding="utf-8") as h:
        body = [line for line in h if not line.startswith("#")]
    reader = csv.DictReader(io.StringIO("".join(body)))
    if reader.fieldnames != MAP_COLUMNS:
        _fail(f"{MAP}: the columns must be {','.join(MAP_COLUMNS)}")
    carried = {r["measured"] for r in rows} | {r["pinned"] for r in rows}
    page = registrations_page(root)
    ids = {}
    last = ""
    for entry in reader:
        values = [entry.get(c) or "" for c in MAP_COLUMNS]
        if None in entry or not (CITED.fullmatch(values[0]) and FULL.fullmatch(values[1]) and
                                 FULL.fullmatch(values[2])):
            _fail(f"{MAP}: a row is not a cited id of 7 to 40 hex digits and two full commit "
                  f"hashes: {','.join(values)}")
        cited, commit, tree = values
        if any(c.startswith(cited) or cited.startswith(c) for c in ids):
            _fail(f"{MAP}: {cited[:7]} matches two rows")
        if cited < last:
            _fail(f"{MAP}: the rows are not sorted by cited_id ({cited[:7]} after {last[:7]})")
        if cited not in carried and not cited_on_page(page, cited):
            _fail(f"{MAP}: {cited[:7]} is not a commit the table carries or {REGISTRATIONS} "
                  f"cites")
        ids[cited] = (commit, tree)
        last = cited
    return ids


def registrations_page(root):
    """The text of the registrations page in root, or "" when there is none."""
    path = os.path.join(root, REGISTRATIONS)
    if not os.path.isfile(path):
        return ""
    with open(path, encoding="utf-8") as h:
        return h.read()


def cited_on_page(page, cited):
    """True when the page holds the id as a whole hex word, not inside a longer one."""
    return re.search(rf"(?<![0-9a-fA-F]){cited}(?![0-9a-fA-F])", page) is not None


def git(root, *args, binary=False):
    done = subprocess.run(["git", "-C", root, *args], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=False)
    if binary:
        return done.returncode, done.stdout
    return done.returncode, done.stdout.decode("utf-8", "surrogateescape")


class Commits:
    """The one resolver: the commit of the repository at root that a table id is read at,
    through the map, with the map's trees and the ancestry checked; failures gathered."""

    def __init__(self, root, ids):
        self.root = root
        self.ids = ids
        self.failures = []
        self.resolved = {}

    def tree(self, commit):
        """The commit's tree, or None when the commit is not in the repository."""
        code, out = git(self.root, "rev-parse", "--verify", "--quiet", commit + "^{tree}")
        return out.strip() if code == 0 else None

    def resolve(self, cited):
        """The commit to read for a table id, or None when it is not in the repository."""
        if cited in self.resolved:
            return self.resolved[cited]
        row = self.ids.get(cited)
        commit = row[0] if row else cited
        found = self.tree(commit)
        if row:
            if found is not None and found != row[1]:
                self.failures.append(f"{MAP}: {cited[:7]} is read at {commit[:7]}, whose tree "
                                     f"is {found[:7]}, not {row[1][:7]}")
            own = self.tree(cited)
            if own is not None and own != row[1]:
                self.failures.append(f"{MAP}: {cited[:7]} is in this repository with tree "
                                     f"{own[:7]}, not {row[1][:7]}")
        if found is not None and git(self.root, "merge-base", "--is-ancestor", commit,
                                     "HEAD")[0] != 0:
            self.failures.append(f"{commit[:7]}, read for {cited[:7]}, is not HEAD or an "
                                 f"ancestor of it")
        self.resolved[cited] = commit if found is not None else None
        return self.resolved[cited]

    def named(self, cited):
        """How a missing commit is named: with its row's commit when the map has one."""
        row = self.ids.get(cited)
        return f"{cited[:7]}, read at {row[0][:7]} by {MAP}," if row else cited[:7]


def tree_files(root):
    """Files of the tree: what git tracks when root holds a .git, else every file but build/,
    data/ and dot folders, as in an export."""
    if os.path.exists(os.path.join(root, ".git")):
        code, out = git(root, "ls-files", "-z")
        if code != 0:
            _fail("git ls-files failed")
        return {p for p in out.split("\0") if p}
    found = set()
    for top, dirs, files in os.walk(root):
        rel_top = os.path.relpath(top, root)
        if rel_top == ".":
            dirs[:] = [d for d in dirs if d not in ("build", "data") and not d.startswith(".")]
        for f in files:
            found.add(os.path.normpath(os.path.join(rel_top, f)))
    return found


def is_measured_path(path):
    return path in MEASURED_FILES or path.startswith(MEASURED_PREFIXES)


def includes(path, norm, files):
    """Files of the tree that a quoted include of the normalised text can name."""
    named = set()
    folder = os.path.dirname(path)
    for name in INCLUDE.findall(norm):
        for base in (folder, *INCLUDE_BASES):
            candidate = os.path.normpath(os.path.join(base, name))
            if candidate in files:
                named.add(candidate)
    return named


def registration(root, number):
    """The text of entry `number` of the registrations page in root, from its heading to the
    next, or None."""
    path = os.path.join(root, REGISTRATIONS)
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8") as h:
        text = h.read()
    head = re.search(rf"^## {number}\. \S", text, re.MULTILINE)
    if not head:
        return None
    following = re.search(r"^## ", text[head.end():], re.MULTILINE)
    end = head.end() + following.start() if following else len(text)
    return text[head.start():end]


def waits(row):
    """(registered run, [hosts]) from a remeasure-pending row's why, or None if not of its form."""
    named = WAITS.fullmatch(row["why"])
    if not named:
        return None
    return named.group(1), named.group(2).split()


def registration_failures(root, row):
    """Why a remeasure-pending row is not held by its registration and hosts, if it is not."""
    path = row["path"]
    held = waits(row)
    if held is None:
        return [f"{path}: {PENDING}, why is not \"registered run <n>; waits for: <host> ...\""]
    number, hosts = held
    failures = []
    if not hosts:
        failures.append(f"{path}: {PENDING}, no host waits: the row is timed at the commit "
                        f"measured, or not in this class")
    for host in hosts:
        if not os.path.isdir(os.path.join(root, RESULTS, host)):
            failures.append(f"{path}: {PENDING}, waits for {host}, which has no folder under "
                            f"{RESULTS}/")
    text = registration(root, number)
    if text is None:
        failures.append(f"{path}: {PENDING}, registered run {number} is not in {REGISTRATIONS}")
    elif not re.search(rf"(?<![\w/.-]){re.escape(path)}(?![\w/.-])", text):
        failures.append(f"{path}: {PENDING}, registered run {number} does not name the file")
    return failures


def same_as_measured(commits, row, lines, sha):
    """True when the row's file, as (lines, sha), is its measured commit's text by its rule;
    None when that commit cannot be read here."""
    commit = commits.resolve(row["measured"])
    if commit is None:
        return None
    code, data = git(commits.root, "show", f"{commit}:{row['path']}", binary=True)
    if code != 0:
        return None
    return digest(decode(data), row["rule"]) == (lines, sha)


def pending_summary(rows):
    pending = [r for r in rows if r["class"] == PENDING]
    for r in pending:
        held = waits(r)
        under = f"registered run {held[0]}" if held else "no registered run"
        hosts = " ".join(held[1]) if held and held[1] else "none named"
        print(f"  {r['path']}: changed since it was measured at {r['measured'][:7]}; measured "
              f"again under {under}; published rows still of the earlier file on: {hosts}")
    return len(pending)


def run_check(root, table_path):
    rows = read_table(table_path)
    commits = Commits(root, read_map(root, rows))
    files = tree_files(root)
    history = os.path.exists(os.path.join(root, ".git"))
    listed = {row["path"] for row in rows}
    failures = []
    unread = []
    for path in sorted(p for p in files if is_measured_path(p) and p not in listed):
        failures.append(f"{path}: a measured file that the table does not list")
    for row in rows:
        path = row["path"]
        full = os.path.join(root, path)
        if not os.path.isfile(full):
            failures.append(f"{path}: in the table, missing from the tree")
            continue
        with open(full, "rb") as h:
            text = decode(h.read())
        try:
            lines, sha = digest(text, row["rule"])
        except LexError as e:
            failures.append(f"{path}: cannot be read by rule {row['rule']}: {e}")
            continue
        pin = row["pinned"][:7] if row["pinned"] != UNCOMMITTED else UNCOMMITTED
        what = "outside its comments" if row["rule"] != "exact" else "in its bytes"
        if lines != int(row["lines"]):
            failures.append(f"{path}: {row['class']}, {lines} lines by rule {row['rule']}, "
                            f"{row['lines']} as recorded at {pin}")
        elif sha != row["sha256"]:
            failures.append(f"{path}: {row['class']}, differs from {pin} {what} "
                            f"(rule {row['rule']})")
        if row["rule"] == "c":
            for inc in sorted(includes(path, normalise(text, "c"), files) - listed):
                failures.append(f"{inc}: included by {path}, not in the table")
        if row["class"] == PENDING:
            failures.extend(registration_failures(root, row))
            if history and same_as_measured(commits, row, lines, sha):
                failures.append(f"{path}: {PENDING}, the same as at its measured commit "
                                f"{row['measured'][:7]}")
            elif history and same_as_measured(commits, row, lines, sha) is None:
                why = ("is not in this checkout" if commits.resolve(row["measured"]) is None
                       else "has no such file")
                unread.append(f"{path}: {PENDING}, its measured commit {row['measured'][:7]} "
                              f"{why}; the comparison with it was not made")
    failures.extend(commits.failures)
    for line in failures:
        print(f"check_measured_sources: FAIL {line}")
    for line in unread:
        print(f"check_measured_sources: NOT COMPARED {line}")
    changed = [r for r in rows if r["class"] == "stamping" and r["pinned"] != r["measured"]]
    counts = {c: sum(r["class"] == c for r in rows) for c in CLASSES}
    print(f"check_measured_sources: {counts['timed']} timed and {counts['stamping']} stamping "
          f"files; stamping files that differ from their measured commit: {len(changed)}")
    for r in changed:
        pin = r["pinned"][:7] if r["pinned"] != UNCOMMITTED else UNCOMMITTED
        print(f"  {r['path']}: measured {r['measured'][:7]}, now {pin}: {r['why']}")
    print(f"check_measured_sources: {counts[PENDING]} measured file(s) changed under a "
          f"registered run and not yet measured again ({PENDING})")
    pending_summary(rows)
    not_made = (f"; {len(unread)} comparison(s) with a measured commit not made, the file not "
                f"read at it" if unread else "")
    if failures:
        print(f"check_measured_sources: {len(failures)} difference(s){not_made}")
        return 1
    print(f"check_measured_sources: every file as recorded, comments aside{not_made}")
    return 0


def recompute(commits, rows, tree=False):
    """Yields (row, lines, sha) from git at the pinned commit, as resolved, or from the tree for
    an uncommitted row when tree is true. Raises SystemExit(SKIP) if a pinned commit is absent."""
    root = commits.root
    pinned = {r["pinned"] for r in rows if r["pinned"] != UNCOMMITTED}
    missing = sorted(c for c in pinned if commits.resolve(c) is None)
    if missing:
        code, shallow = git(root, "rev-parse", "--is-shallow-repository")
        how = " (this clone is shallow)" if code == 0 and shallow.strip() == "true" else ""
        for commit in missing:
            print(f"check_measured_sources: pinned commit {commits.named(commit)} is not in this "
                  f"repository{how}; nothing judged")
        raise SystemExit(SKIP)
    for row in rows:
        if row["pinned"] == UNCOMMITTED:
            if not tree:
                yield row, None, None
                continue
            with open(os.path.join(root, row["path"]), "rb") as h:
                data = h.read()
        else:
            code, data = git(root, "show", f"{commits.resolve(row['pinned'])}:{row['path']}",
                             binary=True)
            if code != 0:
                yield row, None, None
                continue
        lines, sha = digest(decode(data), row["rule"])
        yield row, lines, sha


def run_history(root, table_path):
    rows = read_table(table_path)
    commits = Commits(root, read_map(root, rows))
    failures = []
    for row, lines, sha in recompute(commits, rows):
        where = f"{row['path']} at {row['pinned'][:7]}"
        if row["pinned"] in commits.ids:
            where += f" (read at {commits.resolve(row['pinned'])[:7]})"
        if row["pinned"] == UNCOMMITTED:
            failures.append(f"{row['path']}: pinned to no commit yet")
        elif lines is None:
            failures.append(f"{where}: not in that commit")
        elif (lines, sha) != (int(row["lines"]), row["sha256"]):
            failures.append(f"{where}: gives {lines} lines and {sha[:12]}, the table "
                            f"{row['lines']} and {row['sha256'][:12]}")
        if row["class"] == PENDING:
            failures.extend(registration_failures(root, row))
            if lines is not None and same_as_measured(commits, row, lines, sha) is not False:
                failures.append(f"{row['path']}: {PENDING}, the same as at its measured commit "
                                f"{row['measured'][:7]}, or that commit lacks it")
    read = sum(commits.resolve(cited) is not None for cited in commits.ids)
    failures = commits.failures + failures
    for line in failures:
        print(f"check_measured_sources: FAIL {line}")
    if failures:
        return 1
    print(f"check_measured_sources: {len(rows)} rows recomputed from their pinned commits")
    if commits.ids:
        print(f"check_measured_sources: {read} of the {len(commits.ids)} commit(s) in {MAP} read "
              f"at the commit it gives, each with the tree it names")
    return 0


def run_write(root, table_path):
    with open(table_path, encoding="utf-8") as h:
        header = [line for line in h if line.startswith("#")]
    rows = read_table(table_path)
    commits = Commits(root, read_map(root, rows))
    for row, lines, sha in recompute(commits, rows, tree=True):
        if lines is None:
            _fail(f"{row['path']} is not at {row['pinned'][:7]}")
        row["lines"], row["sha256"] = str(lines), sha
    if commits.failures:
        for line in commits.failures:
            print(f"check_measured_sources: FAIL {line}")
        return 1
    with open(table_path, "w", encoding="utf-8", newline="") as h:
        h.writelines(header)
        w = csv.DictWriter(h, COLUMNS, lineterminator="\n")
        w.writeheader()
        w.writerows(sorted(rows, key=lambda r: r["path"]))
    print(f"check_measured_sources: wrote {len(rows)} rows")
    return 0


def main(argv):
    parser = argparse.ArgumentParser(prog="check_measured_sources.py")
    parser.add_argument("mode", choices=("check", "history", "strip", "write"))
    parser.add_argument("file", nargs="?")
    parser.add_argument("--root", default=DEFAULT_ROOT)
    parser.add_argument("--table")
    parser.add_argument("--rule", default="c", choices=RULES)
    args = parser.parse_args(argv)
    git_environment.clear()
    root = os.path.abspath(args.root)
    table = args.table or os.path.join(root, TABLE)
    try:
        if args.mode == "strip":
            if not args.file:
                parser.error("strip needs a file")
            with open(args.file, "rb") as h:
                sys.stdout.write(normalise(decode(h.read()), args.rule))
            return 0
        if not os.path.isfile(table):
            print(f"check_measured_sources: no table at {os.path.relpath(table, root)}")
            return 2
        if args.mode == "check":
            return run_check(root, table)
        if args.mode == "history":
            return run_history(root, table)
        return run_write(root, table)
    except LexError as e:
        print(f"check_measured_sources: {e}")
        return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except SystemExit as e:
        if isinstance(e.code, str):
            print(e.code)
            sys.exit(2)
        raise
