#!/usr/bin/env python3
"""Holds scripts/commit_ids.csv, the map from the commit ids of this repository's history before it
was rewritten to the commits of this history, and resolves an id through it.

    python3 -I scripts/check_commit_ids.py check [--root <dir>]
    python3 -I scripts/check_commit_ids.py history [--root <dir>]
    python3 -I scripts/check_commit_ids.py resolve <id> [--root <dir>]
        (prints the full id of the commit of this history that <id> names)

The one order: the mode, then the id if any, then options. This script reads every word itself
before Python's argument parser reads the list (refused, below): the id is a word that does
not begin with "-", right after the mode; every other word is --root with its value, given once,
the value not empty and not beginning with "-"; -h or --help stands alone. Any other list (an
option before the mode, the id after an option, "-", "-5", "--", an abbreviated or unknown
option, an empty word) is refused with the usage line and exit 2. Python 3.9.6's parser refuses
`resolve --root <dir> <id>` and 3.15.2's accepts it, and the two read a lone "-" after an option
differently, so the parser alone would make a caller's list pass on one machine and fail on
another. scripts/check_measured_sources.py takes its arguments by the same rule, through
parse_in_order here.

I rewrote this repository's history (the rewritten history was published on 2026-12-05): every
commit id changed and no tree did. The files keep the ids they were written with, so an id
written before then is of the earlier history, which a clone of this one does not hold. The map
gives, for each such id that a tracked file cites, the commit of this history with the same tree:
columns cited_id (the id in the longest form a tracked file cites it, 7 to 40 hex digits),
commit and tree (each a full hash), rows sorted by cited_id. Lines starting with # are comments.

check needs no history, so it runs on a clone of one commit and on an export with no .git (where
every file but build/, data/ and dot folders counts as tracked). It refuses a map not of its form
(exit 2): the header cited_id,commit,tree, three cells a row, lowercase hex only, commit and tree
of 40 digits, rows sorted by cited_id, no cited id equal to or a prefix of another row's. Then it
fails (exit 1) on:
  - a row whose cited id no tracked file other than the map cites as a whole hex word (not
    inside a longer run of hex digits): the map cannot grow by itself;
  - a tracked hex word of at most 40 digits that has a row's cited id as a proper prefix: the
    row must carry the longest form cited;
  - a tracked hex word of 7 or more digits that is a prefix of two rows' cited ids;
  - an id at a strict position (POSITIONS below) that is a prefix of two rows' cited ids.
An id at a strict position that is a prefix of exactly one row's cited id resolves through that
row; one with no row is counted on a line of its own as not judged here, since only the history
can say whether it is a commit of this history. history judges them.

history needs the history of the checked head (HEAD at --root). It fails (exit 1) on a row whose
commit is not HEAD or an ancestor of it, or whose commit's tree is not the row's tree; on a row
whose cited id is also a prefix of a commit in that history (one id, two meanings); and on an id
at a strict position that has no row and is not a prefix of exactly one commit in that history,
or that has a row and is also a prefix of a commit in it. Where the tree has no history (no .git,
or a shallow clone), it prints one NOT JUDGED line and exits 77; nothing is passed silently.

resolve prints one line, the full id of the commit of this history that <id> names: through the
row whose cited id <id> is a prefix of, that row's commit, when it is HEAD or an ancestor of it
and has the row's tree; else the one commit in the history of HEAD whose id <id> is a prefix of.
It refuses (exit 1, the reason on stderr, nothing on stdout) an id that is a prefix of two rows'
cited ids, of two commits in the history, or of a row's cited id and a commit in the history
both, a row whose commit fails either test above, and an id that resolves neither way. An object
that merely lies in the repository's store, off the history of HEAD, does not count. Without the
history it exits 77. docs/FAILING_COMMITS.md and scripts/verify_commits.sh resolve through it.

Strict positions are places known to hold a commit id: there every id must resolve. They are
the POSITIONS table below, one row for each path or pattern of paths. Everywhere else (the
hand-written pages, the text of RESULTS.md and README.md, comments, docstrings, messages, and
sample or fixture text in tests) is prose: a clone of this history alone cannot tell an unlisted
id of the earlier history from any other hex word, so there this check holds the rows (each
cited, in its longest form, matching one row, its commit and tree true) and reads no id as one
that must resolve. It does not read the cells of results/verdicts.csv and results/headline.csv,
which are notes in words, nor any word of 41 or more hex digits (hashes of contents, not commit
ids). Nor does it read, anywhere:
  - a file that is not text (one holding a NUL byte): when the map was built, a search of each
    such tracked file found no id of the earlier history in one;
  - a hex word with a capital letter: git writes ids in lowercase, and so do the files;
  - in a fault's text and in a file's name, a word of digits alone or of letters alone: dates,
    counts and words of the letters a to f abound there. The thirteen all-digit words that cite
    a commit of the earlier history are all on pages, none in a fault's text or a file's name:
    there they are read as prose words, and one, which ends a range, as a strict id too.

The scripts and their tests read the map through read_map here: scripts/check_measured_sources.py
and tests/bench/failing_commits_command_test.py load this file by its path. The pages' generator
(parse_commit_ids in src/results/docs.cpp) has a reader of its own, for the one sentence it
writes on RESULTS.md, which checks the header and the count of cells and nothing else of the
form. The form is held by this check alone, which runs wherever the pages check runs.
Exit codes: 0 all held, 1 a failure, 2 could not run (a map not of its form among them), 77
(history, resolve) the tree has no history. Standard library only.
"""

import argparse
import bisect
import fnmatch
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True  # importing leaves no scripts/__pycache__ in the tracked tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import git_environment  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_ROOT = os.path.dirname(HERE)
MAP = "scripts/commit_ids.csv"
MAP_COLUMNS = ["cited_id", "commit", "tree"]
FULL = re.compile(r"[0-9a-f]{40}")
CITED = re.compile(r"[0-9a-f]{7,40}")
# A hex word: a run of hex digits with none on either side. Only lowercase words of 7 to 40
# digits can be ids; the rest are read only as the boundary of a word.
WORD = re.compile(r"[0-9a-fA-F]+")
NOT_JUDGED = 77
ID = r"([0-9a-f]{7,40})(?![0-9a-fA-F])"


class MapError(Exception):
    pass


def read_map(root):
    """{cited_id: (commit, tree)} from the map in root, in file order; MapError unless the map is
    of its form; {} when there is no map."""
    path = os.path.join(root, MAP)
    if not os.path.isfile(path):
        return {}
    with open(path, encoding="utf-8") as h:
        body = [line for line in h.read().split("\n") if not line.startswith("#")]
    if body and body[-1] == "":
        body.pop()
    if not body or body[0] != ",".join(MAP_COLUMNS):
        raise MapError(f"{MAP}: the columns must be {','.join(MAP_COLUMNS)}")
    ids = {}
    last = ""
    for line in body[1:]:
        values = line.split(",")
        if len(values) != 3 or not (CITED.fullmatch(values[0]) and FULL.fullmatch(values[1]) and
                                    FULL.fullmatch(values[2])):
            raise MapError(f"{MAP}: a row is not a cited id of 7 to 40 hex digits and two full "
                           f"commit hashes: {line}")
        cited, commit, tree = values[:3]
        if any(c.startswith(cited) or cited.startswith(c) for c in ids):
            raise MapError(f"{MAP}: {cited[:7]} matches two rows")
        if cited < last:
            raise MapError(f"{MAP}: the rows are not sorted by cited_id ({cited[:7]} after "
                           f"{last[:7]})")
        ids[cited] = (commit, tree)
        last = cited
    return ids


def rows_for(ids, word):
    """The rows' cited ids that word is a prefix of. ids is the map as read_map gives it, whose
    rows are sorted by cited id."""
    cited = list(ids)
    at = bisect.bisect_left(cited, word)
    end = at
    while end < len(cited) and cited[end].startswith(word):
        end += 1
    return cited[at:end]


# A word that is read as an id where hex words that are not ids abound (a fault's text, a file's
# name): 7 to 40 lowercase hex digits with at least one digit and one letter, so that a date, a
# count or an English word of the letters a to f is not taken for one.
MIXED = re.compile(r"(?<![0-9A-Za-z_.\\])((?=[0-9a-f]*[a-f])(?=[0-9a-f]*[0-9])[0-9a-f]{7,40})"
                   r"(?![0-9A-Za-z_])")
ALL = re.compile(r"^.*$", re.M)
COMMIT_LINE = re.compile(r"^(?:commit|tool_commit|wrapper_commit)[: \t].*$", re.M)
COMMIT_LINE_ID = re.compile(r"^[a-z_]+:?[ \t]+" + ID)
TABLE_ROW = re.compile(r"^[^#\n].*$", re.M)
CONSTANT = re.compile(r"^(?:COMMIT|PUBLISHED_COMMIT) = \".*$", re.M)
CONSTANT_ID = re.compile(r"\"" + ID + r"\"$")
TABLE_HEAD = re.compile(r"^#.*$", re.M)
TABLE_HEAD_ID = re.compile(r"(?:[Cc]ommit|code of) " + ID)
FAULT_TEXT = re.compile(r"^ *\"(?:covers|bug|reason)\": \".*$", re.M)
LISTED = re.compile(r"^\| *[0-9]+ \| `.*$", re.M)
LISTED_ID = re.compile(r"^\| *[0-9]+ \| `" + ID + r"` \|")
RANGE = re.compile(r"(?<![0-9A-Za-z.])([0-9a-f]{7,40})\.\.\.?([0-9a-f]{7,40})(?![0-9A-Za-z])")

# The strict positions, one row for each path or pattern of paths (fnmatch, * crossing folders):
# (what, the paths, the lines read, the ids in such a line as groups). Each id there must resolve,
# through exactly one row of the map or in the history of HEAD. The last row reads the path
# itself, not the file's lines. tests/bench/commit_ids_test.py has a case for each row.
POSITIONS = (
    ("the commit line of a results file or record", "results/*.txt", COMMIT_LINE, COMMIT_LINE_ID),
    ("the measured column of scripts/measured_sources.csv", "scripts/measured_sources.csv",
     TABLE_ROW, re.compile(r"^[^,]*,[^,]*," + ID + r"(?=,)")),
    ("the pinned column of scripts/measured_sources.csv", "scripts/measured_sources.csv",
     TABLE_ROW, re.compile(r"^[^,]*,[^,]*,[^,]*," + ID + r"(?=,)")),
    ("the commit constant of a script or its test", "scripts/branch_counts.py", CONSTANT,
     CONSTANT_ID),
    ("the commit constant of a script or its test", "scripts/simd_rerun_verdict.py", CONSTANT,
     CONSTANT_ID),
    ("the commit constant of a script or its test", "tests/bench/branch_counts_test.py",
     CONSTANT, CONSTANT_ID),
    ("the commit constant of a script or its test", "tests/simd/simd_rerun_verdict_test.py",
     CONSTANT, CONSTANT_ID),
    ("a commit field of a data table's head", "references/*.csv", TABLE_HEAD, TABLE_HEAD_ID),
    ("a commit field of a data table's head", "bench/quantlib/ceilings.csv", TABLE_HEAD,
     TABLE_HEAD_ID),
    ("an id in a fault's covers, bug or reason", "faults/manifest.json", FAULT_TEXT, MIXED),
    ("a commit listed on docs/FAILING_COMMITS.md", "docs/FAILING_COMMITS.md", LISTED, LISTED_ID),
    ("an end of a range of commits on a page", "*.md", ALL, RANGE),
    ("a part of a tracked file's name", "*", None, MIXED),
)


def git(root, *args):
    done = subprocess.run(["git", "-C", root, *args], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=False)
    return done.returncode, done.stdout.decode("utf-8", "surrogateescape")


def has_git(root):
    return os.path.exists(os.path.join(root, ".git"))


def tracked_files(root):
    """What git tracks when root holds a .git, else every file but build/, data/ and dot folders,
    as in an export. Never a file under the top-level data/."""
    if has_git(root):
        code, out = git(root, "ls-files", "-z")
        if code != 0:
            raise MapError("git ls-files failed")
        files = {p for p in out.split("\0") if p}
    else:
        files = set()
        for top, dirs, names in os.walk(root):
            rel_top = os.path.relpath(top, root)
            if rel_top == ".":
                dirs[:] = [d for d in dirs if d not in ("build", "data") and
                           not d.startswith(".")]
            for name in names:
                files.add(os.path.normpath(os.path.join(rel_top, name)))
    return sorted(p for p in files if not p.startswith("data/"))


def texts_of(root, files):
    """{path: text} of the tracked files other than the map, binaries left out."""
    texts = {}
    for path in files:
        if path == MAP:
            continue
        full = os.path.join(root, path)
        if os.path.islink(full) or not os.path.isfile(full):
            continue
        with open(full, "rb") as h:
            data = h.read()
        if b"\0" in data:
            continue
        texts[path] = data.decode("utf-8", "surrogateescape")
    return texts


class Lines:
    """Line numbers of offsets in one text, read forward."""

    def __init__(self, text):
        self.text, self.at, self.line = text, 0, 1

    def of(self, offset):
        if offset < self.at:
            self.at, self.line = 0, 1
        self.line += self.text.count("\n", self.at, offset)
        self.at = offset
        return self.line


def words_of(texts):
    """{hex word of 7 to 40 lowercase digits: (path, line) of its first place}."""
    words = {}
    for path, text in texts.items():
        lines = Lines(text)
        for m in WORD.finditer(text):
            w = m.group(0)
            if 7 <= len(w) <= 40 and w == w.lower() and w not in words:
                words[w] = (path, lines.of(m.start()))
    return words


def strict_ids(files, texts):
    """[(path, line, what, id)] at every strict position."""
    found = []
    for what, paths, lines, pattern in POSITIONS:
        if lines is None:
            for path in files:
                if fnmatch.fnmatchcase(path, paths):
                    found.extend((path, 0, what, m.group(1)) for m in pattern.finditer(path))
    for path, text in texts.items():
        for what, paths, lines, pattern in POSITIONS:
            if lines is None or not fnmatch.fnmatchcase(path, paths):
                continue
            numbers = Lines(text)
            for line in lines.finditer(text):
                for m in pattern.finditer(line.group(0)):
                    number = numbers.of(line.start())
                    found.extend((path, number, what, i) for i in m.groups() if i)
    return sorted(found)


def where(path, line):
    return f"{path}:{line}" if line else path


def run_check(root):
    ids = read_map(root)
    files = tracked_files(root)
    texts = texts_of(root, files)
    words = words_of(texts)
    failures = []
    for cited in ids:
        if cited not in words:
            failures.append(f"{MAP}: the row for {cited} is for an id that no tracked file "
                            f"but the map cites")
    lengths = sorted({len(c) for c in ids})
    for w, (path, line) in sorted(words.items()):
        for n in lengths:
            if n < len(w) and w[:n] in ids:
                failures.append(f"{where(path, line)}: {w} has the row {w[:n]} as a proper "
                                f"prefix: the row must carry the longest form cited")
        matched = rows_for(ids, w)
        if len(matched) > 1:
            failures.append(f"{where(path, line)}: {w} matches two rows, "
                            f"{' and '.join(matched)}")
    strict = strict_ids(files, texts)
    through = unjudged = 0
    for path, line, what, cited in strict:
        matched = rows_for(ids, cited)
        if len(matched) > 1:
            failures.append(f"{where(path, line)}: {cited} ({what}) matches two rows, "
                            f"{' and '.join(matched)}")
        elif matched:
            through += 1
        else:
            unjudged += 1
    for line in failures:
        print(f"check_commit_ids: FAIL {line}")
    print(f"check_commit_ids: {len(ids)} rows in {MAP}; {len(strict)} ids at strict positions, "
          f"{through} through one row")
    print(f"check_commit_ids: {unjudged} id(s) at strict positions with no row, not judged here: "
          f"only the history can say whether each is a commit of it (history judges them)")
    if failures:
        print(f"check_commit_ids: {len(failures)} failure(s)")
        return 1
    print("check_commit_ids: every row cited, in its longest form, no cited form matching two "
          "rows")
    return 0


class History:
    """The commits in the history of HEAD at root, each with its tree."""

    def __init__(self, root):
        self.why_not = None
        self.trees = {}
        if not has_git(root):
            self.why_not = "this tree has no .git"
            return
        code, shallow = git(root, "rev-parse", "--is-shallow-repository")
        if code != 0:
            self.why_not = "git cannot read this repository"
            return
        if shallow.strip() == "true":
            self.why_not = "this clone is shallow"
            return
        code, out = git(root, "log", "--format=%H %T", "HEAD")
        if code != 0:
            self.why_not = "HEAD has no history"
            return
        for line in out.split("\n"):
            if line:
                commit, tree = line.split()
                self.trees[commit] = tree
        self.ordered = sorted(self.trees)

    def commits_for(self, word):
        """The commits in the history whose id word is a prefix of (at most two)."""
        at = bisect.bisect_left(self.ordered, word)
        return [c for c in self.ordered[at:at + 2] if c.startswith(word)]


def row_failures(history, cited, commit, tree):
    """Why a row does not hold in the history, if it does not."""
    failures = []
    if commit not in history.trees:
        failures.append(f"{MAP}: the row for {cited} gives {commit[:12]}, which is not HEAD or "
                        f"an ancestor of it")
    elif history.trees[commit] != tree:
        failures.append(f"{MAP}: the row for {cited} gives {commit[:12]}, whose tree is "
                        f"{history.trees[commit][:12]}, not {tree[:12]}")
    own = history.commits_for(cited)
    if own:
        failures.append(f"{MAP}: {cited} names a row and also the commit {own[0][:12]} of this "
                        f"history")
    return failures


def not_judged(why, mode):
    what = ("no row's commit or tree, and no id at a strict position without a row, was judged"
            if mode == "history" else "nothing was resolved")
    print(f"check_commit_ids: NOT JUDGED: {why}; {what}",
          file=sys.stdout if mode == "history" else sys.stderr)
    return NOT_JUDGED


def run_history(root):
    ids = read_map(root)
    history = History(root)
    if history.why_not:
        return not_judged(history.why_not, "history")
    failures = []
    for cited, (commit, tree) in ids.items():
        failures.extend(row_failures(history, cited, commit, tree))
    files = tracked_files(root)
    strict = strict_ids(files, texts_of(root, files))
    in_history = 0
    for path, line, what, cited in strict:
        matched = rows_for(ids, cited)
        own = history.commits_for(cited)
        if matched and own:
            failures.append(f"{where(path, line)}: {cited} ({what}) names the row {matched[0]} "
                            f"and also the commit {own[0][:12]} of this history")
        elif not matched and len(own) != 1:
            how = "two commits of this history" if own else "no row and no commit of this history"
            failures.append(f"{where(path, line)}: {cited} ({what}) resolves to {how}")
        elif not matched:
            in_history += 1
    for line in failures:
        print(f"check_commit_ids: FAIL {line}")
    if failures:
        print(f"check_commit_ids: {len(failures)} failure(s)")
        return 1
    print(f"check_commit_ids: {len(ids)} rows, each giving HEAD or an ancestor of it with the "
          f"row's tree; {len(strict)} ids at strict positions, {len(strict) - in_history} through "
          f"one row and {in_history} commits of this history")
    return 0


def resolve(root, cited):
    """(the full id, None) or (None, why it is refused)."""
    ids = read_map(root)
    history = History(root)
    if history.why_not:
        return None, NOT_JUDGED
    matched = rows_for(ids, cited)
    own = history.commits_for(cited)
    if len(matched) > 1:
        return None, f"{cited} matches two rows of {MAP}, {' and '.join(matched)}"
    if len(own) > 1:
        return None, f"{cited} is a prefix of two commits of this history"
    if matched and own:
        return None, (f"{cited} names the row for {matched[0]} of {MAP}, which gives "
                      f"{ids[matched[0]][0]}, and also the commit {own[0]} of this history")
    if matched:
        commit, tree = ids[matched[0]]
        failures = row_failures(history, matched[0], commit, tree)
        if failures:
            return None, "; ".join(failures)
        return commit, None
    if own:
        return own[0], None
    return None, (f"{cited} resolves neither through {MAP} nor to a commit in the history of "
                  f"HEAD")


def refused(argv, modes, options):
    """Why this script does not take argv, read word by word; None when it does. It takes -h or
    --help alone, or one of modes, then an id or file if any (a word that does not begin with
    "-", right after the mode), then options: each exactly one of the names in options (a dict
    from each name to its choices, or None), once, as `--name value` or `--name=value`, with a
    value that is not empty and does not begin with "-" (one of the choices where it has
    some). Any other word ("-", "-5", "--", an unknown or abbreviated option, a missing value,
    an empty word) is refused, so that no list reaches Python's argument parser whose reading
    depends on the parser's version."""
    if argv in (["-h"], ["--help"]):
        return None
    if not argv:
        return f"no mode: the first word is one of {', '.join(modes)}"
    mode = argv[0]
    if mode in ("-h", "--help"):
        return f"{mode} stands alone"
    if mode not in modes:
        if mode.startswith("-"):
            return f"the mode comes first, not {mode!r}"
        return f"{mode!r} is not a mode: the first word is one of {', '.join(modes)}"
    names = ", ".join(options)
    seen = set()
    i = 2 if len(argv) > 1 and argv[1] and not argv[1].startswith("-") else 1
    while i < len(argv):
        word = argv[i]
        if word == "":
            return "an empty word is no argument"
        if word in ("-h", "--help"):
            return f"{word} stands alone"
        if not word.startswith("-"):
            if not seen:
                return f"{word!r} is a second id or file: one, right after the mode"
            return f"{word!r} follows an option: the id or file comes right after the mode"
        name, eq, value = word.partition("=")
        if name not in options:
            return f"{word!r} is not an option: the options are {names}"
        if name in seen:
            return f"{name} is given twice"
        seen.add(name)
        if eq:
            i += 1
        else:
            value = argv[i + 1] if i + 1 < len(argv) else None
            i += 2
        if value is None:
            return f"{name} needs a value"
        if value == "" or value.startswith("-"):
            return f"{name} {value!r}: a value is not empty and does not begin with -"
        if options[name] and value not in options[name]:
            return f"{name} {value!r}: one of {', '.join(options[name])}"
    return None


def parser_for(prog, usage, description=None):
    """An argument parser whose usage line is usage, and the group to add its options to, with
    the options under one heading, "options", which Python 3.9's parser would call "optional
    arguments" (so the help reads the same under the two Pythons tried, 3.9.6 and 3.15.2)."""
    parser = argparse.ArgumentParser(prog=prog, usage=usage, description=description,
                                     add_help=False)
    options = parser.add_argument_group("options")
    options.add_argument("-h", "--help", action="help", help="show this help message and exit")
    return parser, options


def parse_in_order(parser, argv, modes, options):
    """parser.parse_args(argv) for an argv this script takes (refused); else the usage line, the
    reason and exit 2, by parser.error, whatever the Python version."""
    why = refused(argv, modes, options)
    if why:
        parser.error(why)
    return parser.parse_args(argv)


def main(argv):
    modes = ("check", "history", "resolve")
    parser, options = parser_for(
        "check_commit_ids.py", "%(prog)s {check,history,resolve} [id] [--root ROOT]",
        "resolve <id> prints the full id of the commit of this history that <id> names, through "
        "scripts/commit_ids.csv or in the history of HEAD")
    parser.add_argument("mode", choices=modes)
    parser.add_argument("id", nargs="?")
    options.add_argument("--root", default=DEFAULT_ROOT)
    args = parse_in_order(parser, argv, modes, {"--root": None})
    git_environment.clear()
    root = os.path.abspath(args.root)
    try:
        if args.mode == "resolve":
            if args.id is None or not CITED.fullmatch(args.id):
                print("check_commit_ids: resolve needs an id of 7 to 40 lowercase hex digits",
                      file=sys.stderr)
                return 2
            commit, why = resolve(root, args.id)
            if why == NOT_JUDGED:
                return not_judged(History(root).why_not, "resolve")
            if commit is None:
                print(f"check_commit_ids: refused: {why}", file=sys.stderr)
                return 1
            print(commit)
            return 0
        if args.id is not None:
            parser.error(f"{args.mode} takes no id")
        if args.mode == "check":
            return run_check(root)
        return run_history(root)
    except MapError as e:
        print(f"check_commit_ids: {e}", file=sys.stderr if args.mode == "resolve" else sys.stdout)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
