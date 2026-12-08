#!/usr/bin/env python3
"""The map check (scripts/check_commit_ids.py): check, history and resolve on scratch git
repositories of their own, and the command docs/FAILING_COMMITS.md gives its reader
(tests/bench/failing_commits_command_test.py) on one.

    python3 -I tests/bench/commit_ids_test.py <scratch-dir>

The scratch directory is emptied. Its repositories hold three commits of a history and a map
from made-up ids of an earlier one to them; git's repository-location variables are cleared
first. Exit 0 when every case gives its expected result. Standard library only.
"""

import contextlib
import hashlib
import io
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
SCRIPTS = os.path.join(ROOT, "scripts")
COMMAND_TEST = os.path.join(HERE, "failing_commits_command_test.py")

sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
sys.path.insert(0, SCRIPTS)
import check_commit_ids as cic  # noqa: E402
import check_measured_sources as cms  # noqa: E402
import git_environment  # noqa: E402

FAILURES = []
# Made-up ids of the earlier history, as files cite them: two in full, one in a short form.
A, B, C = "a1" * 20, "b2" * 20, "c3c3c3c"
# Two rows that one short word matches, and an id that resolves neither way.
E1, E2 = "e5e5e5e1" + "0" * 32, "e5e5e5e2" + "0" * 32
NONE = "f6" * 20
CONSTANT = "the commit constant of a script or its test"
HEAD = "a commit field of a data table's head"
# The strict positions, written out here as the table of scripts/check_commit_ids.py should hold
# them: (what, the path or pattern of paths, a file there, its text with NONE at the position).
POSITIONS = [
    ("the commit line of a results file or record", "results/*.txt",
     "results/host/counters/r-20260101T000000Z.txt", f"tool_commit {NONE} (COMMIT file)\n"),
    ("the measured column of scripts/measured_sources.csv", "scripts/measured_sources.csv",
     "scripts/measured_sources.csv", f"# h\nhead\na.txt,timed,{NONE},{A},c,1,x,y\n"),
    ("the pinned column of scripts/measured_sources.csv", "scripts/measured_sources.csv",
     "scripts/measured_sources.csv", f"# h\nhead\na.txt,timed,{A},{NONE},c,1,x,y\n"),
    (CONSTANT, "scripts/branch_counts.py", "scripts/branch_counts.py", f"COMMIT = \"{NONE}\"\n"),
    (CONSTANT, "scripts/simd_rerun_verdict.py", "scripts/simd_rerun_verdict.py",
     f"PUBLISHED_COMMIT = \"{NONE}\"\n"),
    (CONSTANT, "tests/bench/branch_counts_test.py", "tests/bench/branch_counts_test.py",
     f"COMMIT = \"{NONE}\"\n"),
    (CONSTANT, "tests/simd/simd_rerun_verdict_test.py", "tests/simd/simd_rerun_verdict_test.py",
     f"PUBLISHED_COMMIT = \"{NONE}\"\n"),
    (HEAD, "references/*.csv", "references/table.csv",
     f"# Plan commit {A[:7]}, code of {NONE[:7]} run.\nx\n"),
    (HEAD, "bench/quantlib/ceilings.csv", "bench/quantlib/ceilings.csv",
     f"# Measured at commit {NONE[:7]}.\nx\n"),
    ("an id in a fault's covers, bug or reason", "faults/manifest.json", "faults/manifest.json",
     f"    {{\n      \"bug\": \"As {NONE[:7]} left it.\",\n"),
    ("a commit listed on docs/FAILING_COMMITS.md", "docs/FAILING_COMMITS.md",
     "docs/FAILING_COMMITS.md", f"| 1 | `{NONE}` | a test | kind |\n"),
    ("an end of a range of commits on a page", "*.md", "docs/TASKS.md",
     f"Ran {A[:7]}..{NONE[:7]} on the host.\n"),
    ("a part of a tracked file's name", "*", f"results/host/run-{NONE[:7]}.txt", "x\n"),
]


def expect(name, condition):
    print(("ok   " if condition else "FAIL ") + name)
    if not condition:
        FAILURES.append(name)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as h:
        h.write(text)


def git(root, *args):
    return subprocess.run(["git", "-C", root, "-c", "user.name=scratch",
                           "-c", "user.email=scratch@example.invalid", "-c", "commit.gpgsign=false",
                           "-c", "core.hooksPath=" + os.devnull,
                           *args], capture_output=True, text=True, check=True).stdout.strip()


def run(mode, root, *more):
    """(exit, stdout and stderr) of check_commit_ids.py <mode> on root."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            code = cic.main([mode, *more, "--root", root])
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 2
    return code, out.getvalue()


def resolved(root, cited):
    """(exit, stdout alone, stderr) of resolve."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = cic.main(["resolve", cited, "--root", root])
    return code, out.getvalue(), err.getvalue()


class Repo:
    """A scratch repository: three commits, a map from A, B and C to them, files that cite
    them, and every file tracked."""

    def __init__(self, scratch, name="repo"):
        self.root = os.path.join(scratch, name)
        os.makedirs(self.root)
        git(self.root, "init", "-q")
        self.commits = []
        for n in ("1", "2", "3"):
            write(os.path.join(self.root, "a.txt"), n + "\n")
            git(self.root, "add", "a.txt")
            git(self.root, "commit", "-q", "-m", "commit " + n)
            self.commits.append(git(self.root, "rev-parse", "HEAD"))
        self.trees = [git(self.root, "rev-parse", c + "^{tree}") for c in self.commits]
        self.side = git(self.root, "commit-tree", self.trees[1], "-p", self.commits[0], "-m", "side")
        git(self.root, "branch", "side", self.side)  # a commit a ref names, off HEAD's history
        self.reset()

    def rows(self):
        return [[A, self.commits[0], self.trees[0]], [B, self.commits[1], self.trees[1]],
                [C, self.commits[2], self.trees[2]]]

    def reset(self):
        """The map of rows() and the files that cite its ids, nothing else beside a.txt."""
        for name in os.listdir(self.root):
            if name not in (".git", "a.txt"):
                path = os.path.join(self.root, name)
                shutil.rmtree(path) if os.path.isdir(path) else os.remove(path)
        self.map(self.rows())
        self.file("notes.md", f"Measured at {A}, then {B}; the fix came with {C}.\n")
        self.file("results/host/run-20260101T000000Z.txt", f"x: 1\ncommit: {A}\n")

    def map(self, rows, header="cited_id,commit,tree"):
        self.file(cic.MAP, "# a scratch map\n" + header + "\n" +
                  "".join(",".join(r) + "\n" for r in rows))

    def file(self, path, text, tracked=True):
        write(os.path.join(self.root, path), text)
        if tracked:
            git(self.root, "add", "-A")

    def remove(self, path):
        os.remove(os.path.join(self.root, path))
        git(self.root, "add", "-A")


def passing_cases(r):
    code, out = run("check", r.root)
    expect("check: the map as built passes", code == 0 and "every row cited" in out)
    expect("check: it counts the strict-position ids it resolved through a row",
           "1 ids at strict positions, 1 through one row" in out)
    expect("check: it says how many strict-position ids it could not judge, none here",
           "0 id(s) at strict positions with no row, not judged here" in out)
    code, out = run("history", r.root)
    expect("history: the map as built passes", code == 0 and "3 rows, each giving HEAD" in out)
    code, out, err = resolved(r.root, A)
    expect("resolve: a mapped id prints the full id of its row's commit, alone",
           code == 0 and out == r.commits[0] + "\n" and err == "")
    expect("resolve: a short form of a mapped id does too",
           resolved(r.root, A[:9])[1] == r.commits[0] + "\n")
    code, out, err = resolved(r.root, r.commits[2][:9])
    expect("resolve: a commit of the history with no row prints its full id",
           code == 0 and out == r.commits[2] + "\n")


def argv_run(argv):
    """(exit, stdout, stderr) of check_commit_ids.py with argv as given."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            code = cic.main(argv)
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 2
    return code, out.getvalue(), err.getvalue()


USAGE = "usage: check_commit_ids.py {check,history,resolve} [id] [--root ROOT]\n"


def order_cases(r):
    """The one order, the mode, then the id if any, then options, held by the script itself on
    every Python: it reads every word before the parser does (the parser of 3.9.6 refuses
    resolve --root <dir> <id> and resolve --root <dir> -, that of 3.15.2 takes both). Each list
    it does not take is refused with the usage line, its reason and exit 2, nothing on stdout;
    the help heads its options "options", as it reads under 3.9.6 and 3.15.2."""
    root = r.root
    empty = os.path.join(os.path.dirname(root), "order-empty")
    os.makedirs(empty, exist_ok=True)

    def shown(words):
        text = " ".join(w if w else "''" for w in words) or "(nothing)"
        for long, short in ((empty, "<empty>"), (root, "<dir>"), (A, "<id>"), (B, "<id2>")):
            text = text.replace(long, short)
        return text

    for flag in ("-h", "--help"):
        code, out, err = argv_run([flag])
        expect(f"order: {flag} alone prints the usage line with the help, exit 0",
               code == 0 and out.startswith(USAGE) and err == "")
        expect(f"order: {flag} alone heads the options \"options\", not \"optional arguments\"",
               "\noptions:\n" in out and "optional arguments" not in out)
    # Taken: (argv, exit or None for any, stdout, stderr), each stream ("==", the whole of it),
    # ("in", words it holds) or None (anything but the usage line on stderr).
    needs_id = "check_commit_ids: resolve needs an id of 7 to 40 lowercase hex digits\n"
    taken = [
        (["resolve", A, "--root", root], 0, ("==", r.commits[0] + "\n"), ("==", "")),
        (["resolve", A, "--root=" + root], 0, ("==", r.commits[0] + "\n"), ("==", "")),
        (["check", "--root", root], 0, ("in", "every row cited"), ("==", "")),
        (["check", "--root", empty], 0, ("in", "every row cited"), ("==", "")),
        (["history", "--root", empty], 77, ("in", "NOT JUDGED"), ("==", "")),
        (["resolve"], 2, ("==", ""), ("==", needs_id)),
        (["resolve", "--root", root], 2, ("==", ""), ("==", needs_id)),
        (["resolve", "--root", A], 2, ("==", ""), ("==", needs_id)),
        (["resolve", "--root=" + A], 2, ("==", ""), ("==", needs_id)),
        (["resolve", A], None, None, None),
        (["resolve", A, "--root", B], None, None, None),
    ]

    def holds(text, rule):
        if rule is None:
            return True
        return text == rule[1] if rule[0] == "==" else rule[1] in text

    for argv, want, out_rule, err_rule in taken:
        code, out, err = argv_run(argv)
        expect(f"order: {shown(argv)} is taken" + (f", exit {want}" if want is not None else ""),
               (want is None or code == want) and holds(out, out_rule) and
               holds(err, err_rule) and not err.startswith("usage:"))
    options = "the options are --root"
    follows = "follows an option: the id or file comes right after the mode"
    modes = "the first word is one of check, history, resolve"
    refused = [
        ([], f"no mode: {modes}"),
        (["nomode"], f"'nomode' is not a mode: {modes}"),
        (["RESOLVE", A], f"'RESOLVE' is not a mode: {modes}"),
        ([""], f"'' is not a mode: {modes}"),
        (["", "resolve"], f"'' is not a mode: {modes}"),
        (["--root", root, "resolve", A], "the mode comes first, not '--root'"),
        (["--root=" + root, "resolve", A], f"the mode comes first, not '--root={root}'"),
        (["--root", root, "check"], "the mode comes first, not '--root'"),
        (["--root", root, "-h"], "the mode comes first, not '--root'"),
        (["--bogus", "resolve", A], "the mode comes first, not '--bogus'"),
        (["--", "resolve", A], "the mode comes first, not '--'"),
        (["resolve", "--root", root, A], f"'{A}' {follows}"),
        (["resolve", "--root=" + root, A], f"'{A}' {follows}"),
        (["check", "--root", empty, A], f"'{A}' {follows}"),
        (["resolve", A, "--root", root, "extra"], f"'extra' {follows}"),
        (["resolve", A, B], f"'{B}' is a second id or file: one, right after the mode"),
        (["resolve", A, B, "--root", root],
         f"'{B}' is a second id or file: one, right after the mode"),
        (["resolve", A, "--bogus"], f"'--bogus' is not an option: {options}"),
        (["resolve", "--bogus", A], f"'--bogus' is not an option: {options}"),
        (["resolve", A, "-x"], f"'-x' is not an option: {options}"),
        (["resolve", "-x", A], f"'-x' is not an option: {options}"),
        (["resolve", "--root", root, "-"], f"'-' is not an option: {options}"),
        (["resolve", "--root", root, "-", "-"], f"'-' is not an option: {options}"),
        (["resolve", A, "-"], f"'-' is not an option: {options}"),
        (["resolve", "-", "--root", root], f"'-' is not an option: {options}"),
        (["resolve", "-"], f"'-' is not an option: {options}"),
        (["resolve", "-1234567"], f"'-1234567' is not an option: {options}"),
        (["resolve", "-5"], f"'-5' is not an option: {options}"),
        (["resolve", "--root", root, "-a b"], f"'-a b' is not an option: {options}"),
        (["resolve", "--"], f"'--' is not an option: {options}"),
        (["resolve", A, "--"], f"'--' is not an option: {options}"),
        (["resolve", "--", A], f"'--' is not an option: {options}"),
        (["resolve", A, "--", "--root", root], f"'--' is not an option: {options}"),
        (["resolve", "--root", root, "--", A], f"'--' is not an option: {options}"),
        (["resolve", A, "--ro", root], f"'--ro' is not an option: {options}"),
        (["resolve", "--ro", root, A], f"'--ro' is not an option: {options}"),
        (["resolve", A, "--ro=" + root], f"'--ro={root}' is not an option: {options}"),
        (["resolve", A, "--root"], "--root needs a value"),
        (["resolve", A, "--root", ""], "--root '': a value is not empty and does not begin with -"),
        (["resolve", A, "--root="], "--root '': a value is not empty and does not begin with -"),
        (["resolve", A, "--root", "--"],
         "--root '--': a value is not empty and does not begin with -"),
        (["resolve", A, "--root", "-x"],
         "--root '-x': a value is not empty and does not begin with -"),
        (["resolve", A, "--root", root, "--root", empty], "--root is given twice"),
        (["resolve", A, "--root=" + root, "--root", root], "--root is given twice"),
        (["resolve", ""], "an empty word is no argument"),
        (["resolve", "", "--root", root], "an empty word is no argument"),
        (["resolve", A, ""], "an empty word is no argument"),
        (["-h", "resolve", A], "-h stands alone"),
        (["-h", "--root", root, "resolve", A], "-h stands alone"),
        (["--help", "resolve"], "--help stands alone"),
        (["resolve", "-h"], "-h stands alone"),
        (["resolve", "-h", "extra"], "-h stands alone"),
        (["resolve", A, "-h"], "-h stands alone"),
        (["resolve", A, "-h", "--root", root], "-h stands alone"),
        (["resolve", "--help", A], "--help stands alone"),
        (["check", A, "--root", empty], "check takes no id"),
    ]
    for argv, why in refused:
        code, out, err = argv_run(argv)
        expect(f"order: {shown(argv)} is refused: {shown([why])}",
               code == 2 and out == "" and err == f"{USAGE}check_commit_ids.py: error: {why}\n")


def form_cases(r):
    table = os.path.join(r.root, cms.TABLE)
    lines, sha = cms.digest("3\n", "exact")
    write(table, "# t\n" + ",".join(cms.COLUMNS) + "\n" +
          f"a.txt,timed,{A},{A},exact,{lines},{sha},scratch\n")
    git(r.root, "add", "-A")
    expect("check: a table's ids through the map pass", run("check", r.root)[0] == 0)
    rows = r.rows()
    bad = {
        "a header that is not cited_id,commit,tree": (rows, "cited,commit,tree",
                                                       "the columns must be cited_id,commit,tree"),
        "a row of four cells": ([rows[0] + ["x"]] + rows[1:], None, "a row is not"),
        "a cited id in capitals": ([[A.upper()] + rows[0][1:]] + rows[1:], None, "a row is not"),
        "a cited id that is not hex": ([["g" + A[1:]] + rows[0][1:]] + rows[1:], None,
                                       "a row is not"),
        "a short commit": ([[A, rows[0][1][:7], rows[0][2]]] + rows[1:], None, "a row is not"),
        "a short tree": ([[A, rows[0][1], rows[0][2][:7]]] + rows[1:], None, "a row is not"),
        "rows not sorted": ([rows[1], rows[0], rows[2]], None, "the rows are not sorted"),
        "a cited id twice": ([rows[0], rows[0]] + rows[1:], None, "a1a1a1a matches two rows"),
        "a cited id a prefix of another's": ([[A[:8]] + rows[0][1:]] + rows, None,
                                             "a1a1a1a matches two rows"),
    }
    for name, (map_rows, header, words) in bad.items():
        r.map(map_rows, header or "cited_id,commit,tree")
        code, out = run("check", r.root)
        expect(f"check: a map with {name} is refused", code == 2 and words in out)
    # The scripts read the form through one reader: the measured-sources check refuses the same
    # map in the same words.
    r.map([rows[1], rows[0], rows[2]])
    code, out = run("check", r.root)
    ours = [line.split(": ", 1)[1] for line in out.splitlines() if "not sorted" in line]
    cms_out = io.StringIO()
    with contextlib.redirect_stdout(cms_out):
        try:
            cms.main(["check", "--root", r.root])
        except SystemExit as e:
            print(e.code)
    theirs = [line.split(": ", 1)[1] for line in cms_out.getvalue().splitlines()
              if "not sorted" in line]
    expect("check: both checks refuse a map not of its form in the same words",
           len(ours) == 1 and ours == theirs)
    os.remove(table)
    r.reset()


def cited_cases(r):
    stray = "d4" * 20
    r.map(r.rows() + [[stray, r.commits[0], r.trees[0]]])
    uncited = f"FAIL scripts/commit_ids.csv: the row for {stray} is for an id that no tracked file"
    code, out = run("check", r.root)
    expect("check: a row for an id that no tracked file cites fails", code == 1 and uncited in out)
    r.file("other.md", f"Also {stray}.\n", tracked=False)
    expect("check: a file that git does not track does not count as citing",
           uncited in run("check", r.root)[1])
    r.file("other.md", f"Also {stray}.\n")
    expect("check: a tracked file that cites it makes the row pass", run("check", r.root)[0] == 0)
    for name, text in (("on its left", f"Also 0{stray[:39]}.\n"),
                       ("on its right", f"Also {stray[:39]}0.\n")):
        r.map(r.rows() + [[stray[:39], r.commits[0], r.trees[0]]])
        r.file("other.md", text)
        code, out = run("check", r.root)
        expect(f"check: an id found only inside a longer hex word {name} is not cited",
               code == 1 and f"the row for {stray[:39]} is for an id that no tracked file" in out)
    r.reset()

    r.file("other.md", f"Later {C}0.\n")
    code, out = run("check", r.root)
    expect("check: a tracked word longer than a row's cited id fails: the row must carry it",
           code == 1 and f"other.md:1: {C}0 has the row {C} as a proper prefix" in out)
    r.reset()

    r.map(r.rows() + [[E1, r.commits[0], r.trees[0]], [E2, r.commits[1], r.trees[1]]])
    r.file("other.md", f"{E1} and {E2}.\n")
    expect("check: two rows that share a prefix pass while no word matches both",
           run("check", r.root)[0] == 0)
    r.file("other.md", f"{E1} and {E2}, both {E1[:7]}.\n")
    code, out = run("check", r.root)
    expect("check: a tracked word that matches two rows fails",
           code == 1 and f"other.md:1: {E1[:7]} matches two rows, {E1} and {E2}" in out)
    r.reset()


def history_cases(r, scratch):
    rows = r.rows()
    for name, changed, words in (
            ("whose commit has another tree", [A, r.commits[1], r.trees[0]],
             f"gives {r.commits[1][:12]}, whose tree is {r.trees[1][:12]}, not {r.trees[0][:12]}"),
            ("whose tree is not its commit's", [A, r.commits[0], r.trees[1]],
             f"gives {r.commits[0][:12]}, whose tree is {r.trees[0][:12]}, not {r.trees[1][:12]}"),
            ("whose commit is off the history of HEAD", [A, r.side, r.trees[1]],
             f"gives {r.side[:12]}, which is not HEAD or an ancestor of it"),
            ("whose commit is not in the repository", [A, "0123456789" * 4, r.trees[0]],
             "gives 012345678901, which is not HEAD or an ancestor of it")):
        r.map([changed] + rows[1:])
        code, out = run("history", r.root)
        expect(f"history: a row {name} fails", code == 1 and words in out)
        code, out, err = resolved(r.root, A)
        expect(f"resolve: it refuses the id of a row {name}, printing nothing",
               code == 1 and out == "" and words in err)
    own = r.commits[2][:10]
    r.map(sorted(rows + [[own, r.commits[0], r.trees[0]]]))
    r.file("other.md", f"Also {own}.\n")
    code, out = run("history", r.root)
    expect("history: a row whose cited id is also a commit of the history fails",
           code == 1 and f"{own} names a row and also the commit {r.commits[2][:12]}" in out)
    code, out, err = resolved(r.root, own)
    expect("resolve: it refuses an id that names a row and a commit of the history, naming both",
           code == 1 and out == "" and r.commits[0] in err and r.commits[2] in err)
    r.reset()

    r.map(r.rows() + [[E1, r.commits[0], r.trees[0]], [E2, r.commits[1], r.trees[1]]])
    r.file("other.md", f"{E1} and {E2}.\n")
    code, out, err = resolved(r.root, E1[:7])
    expect("resolve: it refuses an id that matches two rows",
           code == 1 and out == "" and "matches two rows" in err)
    code, out, err = resolved(r.root, NONE)
    expect("resolve: it refuses an id that resolves neither way",
           code == 1 and out == "" and "resolves neither through" in err)
    r.reset()

    export = os.path.join(scratch, "export")
    shutil.copytree(r.root, export, ignore=shutil.ignore_patterns(".git"))
    code, out = run("history", export)
    expect("history: a tree with no .git is not judged, saying so, exit 77",
           code == cic.NOT_JUDGED and "NOT JUDGED: this tree has no .git" in out)
    expect("check: the same tree passes check, which needs no history",
           run("check", export)[0] == 0)
    code, out, err = resolved(export, A)
    expect("resolve: with no history it resolves nothing, exit 77",
           code == cic.NOT_JUDGED and out == "" and "NOT JUDGED" in err)
    shallow = os.path.join(scratch, "shallow")
    git(r.root, "commit", "-q", "-m", "the map and the files")
    subprocess.run(["git", "clone", "-q", "--depth", "1", "file://" + r.root, shallow],
                   capture_output=True, check=True)
    code, out = run("history", shallow)
    expect("history: a shallow clone is not judged, saying so, exit 77",
           code == cic.NOT_JUDGED and "NOT JUDGED: this clone is shallow" in out)


def strict_cases(r):
    """An id at a strict position: through a row, a commit of the history, or neither."""
    results = "results/host/run-20260101T000000Z.txt"
    r.file(results, f"x: 1\ncommit: {r.commits[2]}\n")
    code, out = run("check", r.root)
    expect("check: a strict id with no row is counted as not judged, not passed in silence",
           code == 0 and "1 id(s) at strict positions with no row, not judged here" in out)
    code, out = run("history", r.root)
    expect("history: a strict id that is a commit of the history passes",
           code == 0 and "0 through one row and 1 commits of this history" in out)
    r.file(results, f"x: 1\ncommit: {NONE}\n")
    code, out = run("history", r.root)
    expect("history: a strict id that resolves neither way fails",
           code == 1 and f"{results}:2: {NONE} (the commit line of a results file or record) "
           "resolves to no row and no commit of this history" in out)
    own = r.commits[2][:10]
    r.map(sorted(r.rows() + [[own, r.commits[0], r.trees[0]]]))
    r.file(results, f"x: 1\ncommit: {own}\n")
    code, out = run("history", r.root)
    expect("history: a strict id that names a row and a commit of the history fails",
           code == 1 and f"{results}:2: {own} (the commit line of a results file or record) "
           f"names the row {own} and also the commit {r.commits[2][:12]}" in out)
    r.reset()
    r.map(r.rows() + [[E1, r.commits[0], r.trees[0]], [E2, r.commits[1], r.trees[1]]])
    r.file("other.md", f"{E1} and {E2}.\n")
    r.file(results, f"x: 1\ncommit: {E1[:7]}\n")
    code, out = run("check", r.root)
    expect("check: a strict id that matches two rows fails",
           code == 1 and f"{results}:2: {E1[:7]} (the commit line of a results file or record) "
           "matches two rows" in out)
    r.reset()

    # Every row of the script's table of strict positions, given an id that resolves neither way.
    table = sorted((row[0], row[1]) for row in cic.POSITIONS)
    listed = sorted((what, paths) for what, paths, _, _ in POSITIONS)
    for row in sorted(set(table) - set(listed)):
        print(f"     the script's table has {row}, which this test has no case for")
    for row in sorted(set(listed) - set(table)):
        print(f"     this test has a case for {row}, which the script's table lacks")
    expect("positions: the script's table holds exactly the rows this test has a case for",
           table == listed)
    for what, paths, path, text in POSITIONS:
        r.file(path, text)
        code, out = run("history", r.root)
        named = [line for line in out.splitlines() if line.startswith(f"check_commit_ids: FAIL "
                                                                       f"{path}")]
        expect(f"history: an id that resolves neither way at {what} in {paths} fails",
               code == 1 and any(f"({what}) resolves to no row and no commit of this history"
                                 in line for line in named))
        r.reset()


def two_commits_cases(scratch):
    """An id at a strict position that is a prefix of two commits of the history names no one
    commit: two children of one commit, with ids that agree in their first 7 digits, merged."""
    r = Repo(scratch, "two")
    head = (f"tree {r.trees[2]}\nparent {r.commits[2]}\n"
            "author s <> 0 +0000\ncommitter s <> 0 +0000\n")
    seen = {}
    n = 0
    while True:
        body = (head + f"\nside {n}\n").encode()
        commit = hashlib.sha1(b"commit %d\0" % len(body) + body).hexdigest()
        if commit[:7] in seen:
            break
        seen[commit[:7]] = body
        n += 1
    made = [subprocess.run(["git", "-C", r.root, "hash-object", "-t", "commit", "-w", "--stdin"],
                           input=b, capture_output=True, check=True).stdout.decode().strip()
            for b in (seen[commit[:7]], body)]
    merge = git(r.root, "commit-tree", r.trees[2], "-p", made[0], "-p", made[1], "-m", "merge")
    git(r.root, "update-ref", "HEAD", merge)
    prefix = commit[:7]
    expect("two commits: the scratch history holds two commits whose ids share 7 digits",
           made[1] == commit and made[0][:7] == prefix and made[0] != made[1])
    expect("two commits: git itself refuses the prefix as naming no one commit",
           subprocess.run(["git", "-C", r.root, "rev-parse", "--verify", "--quiet",
                           prefix + "^{commit}"], capture_output=True).returncode != 0)
    results = "results/host/run-20260101T000000Z.txt"
    r.file(results, f"x: 1\ncommit: {prefix}\n")
    code, out = run("history", r.root)
    expect("history: a strict id that is a prefix of two commits of the history fails",
           code == 1 and f"{results}:2: {prefix} (the commit line of a results file or record) "
           "resolves to two commits of this history" in out)
    code, out, err = resolved(r.root, prefix)
    expect("resolve: it refuses a prefix of two commits of the history, printing nothing",
           code == 1 and out == "" and "is a prefix of two commits of this history" in err)
    # Listed with no row, the prefix is refused by the test itself. The page's command names the
    # first of the two commits in the order of their ids, the one the prefix would be read as if
    # the test took the first of its commits: that commit, its tree and its place in the history
    # of HEAD all hold, so the test's own refusal alone fails the listed id.
    for script in ("check_commit_ids.py", "git_environment.py"):
        shutil.copy2(os.path.join(SCRIPTS, script), os.path.join(r.root, "scripts", script))
    r.file("docs/FAILING_COMMITS.md", f"# Failing commits\n\nRun `git log -1 {min(made)} # "
           f"resolve <hash>`.\n\n| 1 | `{prefix}` | a test | kind |\n")
    done = subprocess.run([sys.executable, "-I", COMMAND_TEST, r.root], capture_output=True,
                          text=True, check=False)
    expect("command: a listed id with no row that is a prefix of two commits fails",
           done.returncode == 1 and f"FAIL {prefix}: has 0 rows in {cic.MAP} and is a prefix "
           "of 2 commits of the history of HEAD, not of exactly one of the two" in done.stdout)


def command_cases(r, scratch):
    """The command docs/FAILING_COMMITS.md gives, run by its test on a page that lists A and B."""
    with open(os.path.join(ROOT, "docs", "FAILING_COMMITS.md"), encoding="utf-8") as h:
        instruction = [line for line in h if "resolve <hash>" in line]
    expect("command: the page in this tree gives one line with the command", len(instruction) == 1)
    for script in ("check_commit_ids.py", "git_environment.py"):
        shutil.copy2(os.path.join(SCRIPTS, script), os.path.join(r.root, "scripts", script))
    table = f"| 1 | `{A}` | a test | kind |\n| 2 | `{B}` | a test | kind |\n"

    def page_test(text):
        r.file("docs/FAILING_COMMITS.md", text)
        done = subprocess.run([sys.executable, "-I", COMMAND_TEST, r.root], capture_output=True,
                              text=True, check=False)
        return done.returncode, done.stdout

    code, out = page_test("# Failing commits\n\n" + "".join(instruction) + "\n" + table)
    expect("command: the page's command reads every listed commit at the commit the map gives",
           code == 0 and "each of the 2 listed commits" in out)
    # A commit of this history, listed by its own id, which has no row.
    own = f"| 3 | `{r.commits[1]}` | a test | kind |\n"
    code, out = page_test("# Failing commits\n\n" + "".join(instruction) + "\n" + table + own)
    expect("command: a listed commit of this history with no row is read at that commit",
           code == 0 and "each of the 3 listed commits" in out and
           "2 through the map's row, with its tree, and 1 ids of this history" in out)
    head = git(r.root, "rev-parse", "HEAD")
    code, out = page_test("# Failing commits\n\nRun `git log -1 HEAD # resolve <hash>`.\n\n" + own)
    expect("command: a listed commit of this history that the command does not read fails",
           head != r.commits[1] and code == 1 and
           f"FAIL {r.commits[1][:12]}: git log names {head[:12]}, the history "
           f"{r.commits[1][:12]}" in out)
    # An id with a row that is also a prefix of a commit of the history: the test refuses it
    # itself, even where the command names the commit that row gives (HEAD, whatever the id).
    both = r.commits[2][:10]
    r.map(sorted(r.rows() + [[both, r.commits[2], r.trees[2]]]))
    code, out = page_test("# Failing commits\n\nRun `git log -1 HEAD # resolve <hash>`.\n\n"
                          f"| 1 | `{both}` | a test | kind |\n")
    expect("command: a listed id with a row that is also a prefix of a commit fails",
           head == r.commits[2] and code == 1 and
           f"FAIL {both}: has 1 rows in {cic.MAP} and is a prefix of 1 commits of the history "
           "of HEAD, not of exactly one of the two" in out)
    r.map(r.rows())
    code, out = page_test("# Failing commits\n\n`git log -1 <hash>` gives each one's message.\n\n"
                          + table)
    expect("command: a page whose command does not resolve the id fails",
           code == 1 and "gives 0 commands holding `resolve <hash>`" in out)
    code, out = page_test("# Failing commits\n\n" + "".join(instruction) + "\n" + table +
                          f"| 3 | `{NONE}` | a test | kind |\n")
    expect("command: a listed id with no row that is no commit of the history fails",
           code == 1 and f"FAIL {NONE[:12]}: has 0 rows" in out)
    r.map([[A, r.commits[1], r.trees[0]]] + r.rows()[1:])
    code, out = page_test("# Failing commits\n\n" + "".join(instruction) + "\n" + table)
    expect("command: a row the resolver refuses fails the listed commit",
           code == 1 and f"FAIL {A[:12]}: the command exits " in out)
    # Rows out of order: a split of the map's lines reads them, read_map refuses them.
    r.map([r.rows()[1], r.rows()[0], r.rows()[2]])
    code, out = page_test("# Failing commits\n\n" + "".join(instruction) + "\n" + table)
    expect("command: a map not of its form is refused in the words of read_map, exit 2",
           code == 2 and f"failing_commits_command_test: {cic.MAP}: the rows are not sorted by "
           f"cited_id ({A[:7]} after {B[:7]})" in out)
    r.reset()
    export = os.path.join(scratch, "command-export")
    shutil.copytree(r.root, export, ignore=shutil.ignore_patterns(".git"))
    done = subprocess.run([sys.executable, "-I", COMMAND_TEST, export], capture_output=True,
                          text=True, check=False)
    expect("command: with no history it is not judged, saying so, exit 77",
           done.returncode == 77 and "NOT JUDGED" in done.stdout)


def main():
    if len(sys.argv) != 2:
        print("usage: commit_ids_test.py <scratch-dir>")
        return 2
    git_environment.clear()
    scratch = os.path.abspath(sys.argv[1])
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    r = Repo(scratch)
    passing_cases(r)
    order_cases(r)
    form_cases(r)
    cited_cases(r)
    strict_cases(r)
    command_cases(r, scratch)
    history_cases(r, scratch)
    two_commits_cases(scratch)
    print(f"commit_ids_test: {len(FAILURES)} failure(s)")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
