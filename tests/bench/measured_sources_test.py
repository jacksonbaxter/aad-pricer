#!/usr/bin/env python3
"""The measured-sources check (scripts/check_measured_sources.py): its rules on hand-made text,
then check and history on scratch trees.

    python3 -I tests/bench/measured_sources_test.py <scratch-dir>

The scratch directory is emptied. history runs on a scratch git repository of its own, with
git's repository-location variables cleared first. Exit 0 when every case gives its expected
result. Standard library only.
"""

import contextlib
import io
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.normpath(os.path.join(HERE, "..", "..", "scripts"))

sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
sys.path.insert(0, SCRIPTS)
import check_measured_sources as cms  # noqa: E402
import git_environment  # noqa: E402

FAILURES = []


def expect(name, condition):
    print(("ok   " if condition else "FAIL ") + name)
    if not condition:
        FAILURES.append(name)


def digest(text, rule="c"):
    return cms.digest(text, rule)


def lex_error(text, rule="c"):
    try:
        cms.normalise(text, rule)
    except cms.LexError:
        return True
    return False


BASE = (
    "// header comment\n"
    "#include \"ad/a.hpp\"  // trailing\n"
    "/* block\n   over two lines */ int x = 1'000'000;  // digits\n"
    "const char* s = \"// not a comment /* nor this */\";\n"
    "const char* r = R\"d(raw // kept\n/* kept */)d\";\n"
    "const char* u = u8R\"(also raw // kept)\";\n"
    "char q = '\"';  char slash = '/';\n"
    "int y = x / 2;  // \\\n"
    "continued comment line\n"
    "int z = __LINE__;\n"
)


def rule_cases():
    lines, sha = digest(BASE)
    expect("c: the text has as many lines as the source", lines == BASE.count("\n"))
    stripped = cms.normalise(BASE, "c")
    expect("c: a // comment goes", "header comment" not in stripped and "trailing" not in stripped)
    expect("c: a block comment goes and keeps its newline", "block" not in stripped and
           stripped.split("\n")[3].strip().startswith("int x = 1'000'000;"))
    expect("c: digit separators are code", "1'000'000" in stripped and "digits" not in stripped)
    expect("c: // and /* in a string are kept", "// not a comment /* nor this */" in stripped)
    expect("c: a raw string is kept, // and /* inside it too",
           "raw // kept\n/* kept */)d\"" in stripped)
    expect("c: a prefixed raw string is kept", "also raw // kept" in stripped)
    expect("c: quote and slash character literals are code", "'\"'" in stripped and
           "'/'" in stripped)
    expect("c: a // comment ending in a backslash goes on to the next line",
           "continued comment line" not in stripped and stripped.split("\n")[10] == "")
    expect("c: code after it stays where it was", stripped.split("\n")[11] == "int z = __LINE__;")

    edits = {
        "a comment reworded": BASE.replace("header comment", "another header"),
        "a block comment reworded": BASE.replace("over two lines", "over two lines, said again"),
        "a trailing comment added": BASE.replace("int z = __LINE__;", "int z = __LINE__;  // new"),
    }
    for name, text in edits.items():
        expect(f"c: {name} changes nothing", digest(text) == (lines, sha))
    mutations = {
        "a changed token": BASE.replace("x / 2", "x / 3"),
        "a changed operator": BASE.replace("x / 2", "x * 2"),
        "an added line": BASE.replace("int z", "\nint z"),
        "a removed line": BASE.replace("continued comment line\n", ""),
        "a changed string": BASE.replace("nor this", "nor that"),
        "a changed comment-like text in a raw string": BASE.replace("/* kept */", "/* kept! */"),
        "a changed // in a prefixed raw string": BASE.replace("also raw // kept", "also raw //"),
        "a changed character literal": BASE.replace("'/'", "'*'"),
        "a digit separator moved": BASE.replace("1'000'000", "10'000'00"),
        "a comment turned into code": BASE.replace("// header comment", "int header_comment;"),
        "code turned into a comment": BASE.replace("int z = __LINE__;", "// int z = __LINE__;"),
        "a line joined by a backslash": BASE.replace("int y = x / 2;  // \\\n"
                                                     "continued comment line\n",
                                                     "int y = x / 2;  //\n"
                                                     "continued comment line\n"),
    }
    for name, text in mutations.items():
        expect(f"c: {name} is a difference", digest(text) != (lines, sha))
    expect("c: an unterminated string cannot be read", lex_error('const char* s = "open;\n'))
    expect("c: an unterminated raw string cannot be read", lex_error('auto r = R"x(open)y";\n'))
    expect("c: an unterminated block comment cannot be read", lex_error("/* open\n"))

    shell = "#!/bin/bash\n# a comment\n  # indented\necho '#not' # kept\n#[[ kept ]]\nx=1\n"
    norm = cms.normalise(shell, "hash")
    expect("hash: the #! line stays", norm.startswith("#!/bin/bash\n"))
    expect("hash: whole-line comments go and keep their lines",
           norm.split("\n")[1:3] == ["", ""] and norm.count("\n") == shell.count("\n"))
    expect("hash: a # after code is kept as code", "echo '#not' # kept" in norm)
    expect("hash: a bracket comment is kept", "#[[ kept ]]" in norm)
    expect("hash: a changed command is a difference",
           digest(shell, "hash") != digest(shell.replace("x=1", "x=2"), "hash"))
    expect("hash: a reworded comment changes nothing",
           digest(shell, "hash") == digest(shell.replace("a comment", "other words"), "hash"))
    expect("hash: a reworded trailing comment is a difference",
           digest(shell, "hash") != digest(shell.replace("# kept", "# words"), "hash"))

    bench = ("x=1\n# look-up\nmeasure=\nfor c in a b; do\n  measure=$c\ndone\n"
             "reason=\ncommand=(\"$measure\" bin)\n")
    other = ("x=1\n# look-up, said otherwise\nmeasure=\n[[ -x ${A:-} ]] && measure=$A\n"
             "reason=\ncommand=(\"$measure\" bin)\n")
    expect("lookup: another wrapper look-up between the anchors changes nothing",
           digest(bench, "lookup") == digest(other, "lookup"))
    expect("lookup: a comment that grows by lines changes nothing",
           digest(bench, "lookup") == digest(bench.replace("# look-up\n", "# a\n# b\n\n# c\n"),
                                             "lookup"))
    expect("lookup: a changed command after the look-up is a difference",
           digest(bench, "lookup") != digest(bench.replace("bin)", "bin --x)"), "lookup"))
    expect("lookup: a changed line before the look-up is a difference",
           digest(bench, "lookup") != digest(bench.replace("x=1", "x=2"), "lookup"))
    expect("lookup: no opening anchor cannot be read", lex_error(bench.replace("measure=\n", ""),
                                                                 "lookup"))
    expect("lookup: no closing anchor cannot be read", lex_error(bench.replace("reason=", "r="),
                                                                 "lookup"))
    expect("exact: a reworded comment is a difference",
           digest(BASE, "exact") != digest(BASE.replace("header comment", "x"), "exact"))


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as h:
        h.write(text)


def run(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        try:
            code = cms.main(list(args))
        except SystemExit as e:
            if isinstance(e.code, str):
                print(e.code)  # as the script's own entry point prints it
            code = e.code if isinstance(e.code, int) else 2
    return code, out.getvalue()


def table(root, rows, header="# a scratch table\n"):
    path = os.path.join(root, cms.TABLE)
    with open(path, "w", encoding="utf-8") as h:
        h.write(header + ",".join(cms.COLUMNS) + "\n")
        for r in rows:
            h.write(",".join(r) + "\n")
    return path


def row(root, path, cls, measured, pinned, rule="c", why="scratch"):
    with open(os.path.join(root, path), encoding="utf-8") as h:
        lines, sha = cms.digest(h.read(), rule)
    return [path, cls, measured, pinned, rule, str(lines), sha, why]


USAGE = ("usage: check_measured_sources.py {check,history,strip,write} [file] [--root ROOT] "
         "[--table TABLE] [--rule {" + ",".join(cms.RULES) + "}]\n")


def argv_run(argv):
    """(exit, stdout, stderr) of check_measured_sources.py with argv as given."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            code = cms.main(argv)
        except SystemExit as e:
            code = e.code if isinstance(e.code, int) else 2
    return code, out.getvalue(), err.getvalue()


def order_cases(scratch):
    """The one order, the mode, then the file if any, then options, by the rule of
    scripts/check_commit_ids.py: each other order is refused with this script's usage line and
    exit 2, its reason, nothing on stdout, on every Python (the parser of 3.9.6 refuses
    strip --rule c - and that of 3.15.2 takes it, so the script tries to open a file named "-");
    the help heads its options "options", as it reads under 3.9.6 and 3.15.2."""
    root = os.path.join(scratch, "order")
    path = os.path.join(root, "a.cpp")
    table = os.path.join(root, "t.csv")
    write(path, "int a = 1;  // a\n")

    def shown(words):
        text = " ".join(w if w else "''" for w in words) or "(nothing)"
        return text.replace(path, "<file>").replace(table, "<table>").replace(root, "<dir>")

    for flag in ("-h", "--help"):
        code, out, err = argv_run([flag])
        expect(f"order: {flag} alone prints the usage line with the help, exit 0",
               code == 0 and out.startswith(USAGE) and err == "")
        expect(f"order: {flag} alone heads the options \"options\", not \"optional arguments\"",
               "\noptions:\n" in out and "optional arguments" not in out)
    # Taken: (argv, exit, the whole of stdout); none prints anything on stderr.
    no_table = "check_measured_sources: no table at t.csv\n"
    taken = [
        (["strip", path], 0, "int a = 1;\n"),
        (["strip", path, "--rule", "c"], 0, "int a = 1;\n"),
        (["strip", path, "--rule=c"], 0, "int a = 1;\n"),
        (["strip", path, "--rule", "exact"], 0, "int a = 1;  // a\n"),
        (["check", "--root", root, "--table", table], 2, no_table),
        (["check", "--table", table, "--root", root], 2, no_table),
        (["history", "--root", root, "--table", table], 2, no_table),
    ]
    for argv, want, whole in taken:
        code, out, err = argv_run(argv)
        expect(f"order: {shown(argv)} is taken, exit {want}",
               code == want and out == whole and err == "")
    options = "the options are --root, --table, --rule"
    follows = "follows an option: the id or file comes right after the mode"
    modes = "the first word is one of check, history, strip, write"
    value = "a value is not empty and does not begin with -"
    refused = [
        ([], f"no mode: {modes}"),
        (["STRIP", path], f"'STRIP' is not a mode: {modes}"),
        (["", "strip"], f"'' is not a mode: {modes}"),
        (["--rule", "c", "strip", path], "the mode comes first, not '--rule'"),
        (["--root", root, "check"], "the mode comes first, not '--root'"),
        (["--root", root, "write"], "the mode comes first, not '--root'"),
        (["--", "strip", path], "the mode comes first, not '--'"),
        (["strip", "--rule", "c", path], f"'{path}' {follows}"),
        (["strip", "--rule=c", path], f"'{path}' {follows}"),
        (["check", "--root", root, path], f"'{path}' {follows}"),
        (["check", "--table", table, "--root", root, path], f"'{path}' {follows}"),
        (["check", "--root", root, "--table", table, "extra"], f"'extra' {follows}"),
        (["write", "--root", root, "x"], f"'x' {follows}"),
        (["strip", path, path], f"'{path}' is a second id or file: one, right after the mode"),
        (["strip", path, "--bogus"], f"'--bogus' is not an option: {options}"),
        (["strip", "--bogus", path], f"'--bogus' is not an option: {options}"),
        (["strip", "--rule", "c", "-"], f"'-' is not an option: {options}"),
        (["strip", "-", "--rule", "c"], f"'-' is not an option: {options}"),
        (["strip", path, "-"], f"'-' is not an option: {options}"),
        (["strip", "-"], f"'-' is not an option: {options}"),
        (["strip", "-5"], f"'-5' is not an option: {options}"),
        (["strip", "--rule", "c", "-a b"], f"'-a b' is not an option: {options}"),
        (["strip", "--"], f"'--' is not an option: {options}"),
        (["strip", path, "--"], f"'--' is not an option: {options}"),
        (["strip", "--", path], f"'--' is not an option: {options}"),
        (["strip", path, "--", "--rule", "c"], f"'--' is not an option: {options}"),
        (["strip", path, "--rul", "c"], f"'--rul' is not an option: {options}"),
        (["strip", path, "--r", "c"], f"'--r' is not an option: {options}"),
        (["strip", "--rul", "c", path], f"'--rul' is not an option: {options}"),
        (["strip", path, "--rule"], "--rule needs a value"),
        (["strip", path, "--rule", "nope"], "--rule 'nope': one of " + ", ".join(cms.RULES)),
        (["strip", path, "--rule", "-x"], f"--rule '-x': {value}"),
        (["strip", path, "--rule", ""], f"--rule '': {value}"),
        (["check", "--root", root, "--table", "--root"], f"--table '--root': {value}"),
        (["strip", path, "--rule", "c", "--rule", "c"], "--rule is given twice"),
        (["strip", ""], "an empty word is no argument"),
        (["strip", "", "--rule", "c"], "an empty word is no argument"),
        (["-h", "strip", path], "-h stands alone"),
        (["strip", "-h"], "-h stands alone"),
        (["strip", path, "--help"], "--help stands alone"),
        (["strip", "--help", path], "--help stands alone"),
        (["strip"], "strip needs a file"),
        (["write", "x", "--root", root, "--table", table], "write takes no file"),
        (["check", path, "--root", root, "--table", table], "check takes no file"),
        (["history", "x", "--root", root, "--table", table], "history takes no file"),
    ]
    for argv, why in refused:
        code, out, err = argv_run(argv)
        expect(f"order: {shown(argv)} is refused: {shown([why])}",
               code == 2 and out == "" and
               err == f"{USAGE}check_measured_sources.py: error: {why}\n")


def tree_cases(scratch):
    """check on an export: no .git, so every file but build/ and data/ is in the tree."""
    root = os.path.join(scratch, "export")
    write(os.path.join(root, "src/ad/a.hpp"), "// a\n#include \"ad/b.hpp\"\nint a = 1;\n")
    write(os.path.join(root, "src/ad/b.hpp"), "int b = 2;  // b\n")
    write(os.path.join(root, "src/results/s.cpp"), "int s = 3;\n")
    write(os.path.join(root, "build/ignored.cpp"), "int ignored;\n")
    os.makedirs(os.path.join(root, "scripts"), exist_ok=True)
    m, p = "a" * 40, "b" * 40
    rows = [row(root, "src/ad/a.hpp", "timed", m, m), row(root, "src/ad/b.hpp", "timed", m, m),
            row(root, "src/results/s.cpp", "stamping", m, p, why="p: a recorded change")]
    table(root, rows)
    code, out = run("check", "--root", root)
    expect("check: an export as recorded passes", code == 0)
    expect("check: its summary lists the stamping file that differs from its measured commit",
           "src/results/s.cpp: measured aaaaaaa, now bbbbbbb: p: a recorded change" in out)

    write(os.path.join(root, "src/ad/b.hpp"), "int b = 2;  // b, reworded\n")
    expect("check: a reworded comment passes", run("check", "--root", root)[0] == 0)
    write(os.path.join(root, "src/ad/b.hpp"), "int b = 3;  // b\n")
    code, out = run("check", "--root", root)
    expect("check: a one-token change in a timed file fails, naming it",
           code == 1 and "FAIL src/ad/b.hpp: timed, differs from aaaaaaa" in out)
    write(os.path.join(root, "src/ad/b.hpp"), "int b = 2;  // b\n")
    write(os.path.join(root, "src/results/s.cpp"), "int s = 4;\n")
    code, out = run("check", "--root", root)
    expect("check: an unrecorded change in a stamping file fails, naming it",
           code == 1 and "FAIL src/results/s.cpp: stamping, differs from bbbbbbb" in out)
    write(os.path.join(root, "src/results/s.cpp"), "int s = 3;\n")
    write(os.path.join(root, "src/ad/c.hpp"), "int c;\n")
    code, out = run("check", "--root", root)
    expect("check: a measured file the table does not list fails",
           code == 1 and "FAIL src/ad/c.hpp: a measured file that the table does not list" in out)
    os.remove(os.path.join(root, "src/ad/c.hpp"))
    write(os.path.join(root, "src/oracle/d.hpp"), "int d;\n")
    write(os.path.join(root, "src/ad/a.hpp"), "// a\n#include \"oracle/d.hpp\"\nint a = 1;\n")
    code, out = run("check", "--root", root)
    expect("check: an included header the table does not list fails",
           code == 1 and "FAIL src/oracle/d.hpp: included by src/ad/a.hpp" in out)
    write(os.path.join(root, "src/ad/a.hpp"), "// a\n#include \"ad/b.hpp\"\nint a = 1;\n")
    os.remove(os.path.join(root, "src/ad/b.hpp"))
    code, out = run("check", "--root", root)
    expect("check: a listed file missing from the tree fails",
           code == 1 and "FAIL src/ad/b.hpp: in the table, missing from the tree" in out)
    write(os.path.join(root, "src/ad/b.hpp"), "int b = 2;  // b\n")
    expect("check: the export passes again", run("check", "--root", root)[0] == 0)

    bad = [r[:] for r in rows]
    bad[0][3] = p
    table(root, bad)
    code, out = run("check", "--root", root)
    expect("check: a timed row pinned off its measured commit is refused",
           code == 2 and "a timed row is pinned to its measured commit" in out)


def git(root, *args):
    return subprocess.run(["git", "-C", root, "-c", "user.name=scratch",
                           "-c", "user.email=scratch@example.invalid", "-c", "commit.gpgsign=false",
                           "-c", "core.hooksPath=" + os.devnull,
                           *args], capture_output=True, text=True, check=True).stdout.strip()


def history_cases(scratch):
    root = os.path.join(scratch, "repo")
    os.makedirs(root)
    git(root, "init", "-q")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;  // first\n")
    write(os.path.join(root, "scripts/.keep"), "")
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "measured")
    measured = git(root, "rev-parse", "HEAD")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;  // reworded\n")
    git(root, "commit", "-q", "-am", "a comment")
    table(root, [row(root, "src/ad/a.hpp", "timed", measured, measured)])
    expect("history: a table that its measured commit gives passes",
           run("history", "--root", root)[0] == 0)
    expect("check: the reworded comment passes against it", run("check", "--root", root)[0] == 0)

    write(os.path.join(root, "src/ad/a.hpp"), "int a = 2;  // reworded\n")
    forged = row(root, "src/ad/a.hpp", "timed", measured, measured)
    table(root, [forged])
    expect("check: a table rehashed from a changed tree passes check alone",
           run("check", "--root", root)[0] == 0)
    code, out = run("history", "--root", root)
    expect("history: it fails, since the measured commit gives another hash",
           code == 1 and "FAIL src/ad/a.hpp at " + measured[:7] in out)

    table(root, [row(root, "src/ad/a.hpp", "timed", "c" * 40, "c" * 40)])
    code, out = run("history", "--root", root)
    expect("history: a commit that is not in the repository skips with 77, saying so",
           code == cms.SKIP and "is not in this repository; nothing judged" in out)

    write(os.path.join(root, "src/results/s.cpp"), "int s = 5;\n")
    rows = [row(root, "src/ad/a.hpp", "timed", measured, measured),
            row(root, "src/results/s.cpp", "stamping", measured, cms.UNCOMMITTED, why="new")]
    rows[0][5], rows[0][6] = "0", "0"
    rows[1][5], rows[1][6] = "0", "0"
    table(root, rows)
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;  // reworded\n")
    expect("write: fills an uncommitted stamping row from the tree",
           run("write", "--root", root)[0] == 0 and run("check", "--root", root)[0] == 0)
    code, out = run("history", "--root", root)
    expect("history: an uncommitted row fails until it is pinned",
           code == 1 and "src/results/s.cpp: pinned to no commit yet" in out)


PAGE = ("# Registered runs\n\nAn introduction.\n\n"
        "## 1. Another run\n\nIt names src/ad/b.hpp only.\n\n"
        "## 2. The run that measures it again (scratch)\n\n"
        "It runs the program built from `src/ad/a.hpp` again.\n")
WHY = "registered run 2; waits for: host-a host-b"


def pending_tree_cases(scratch):
    """remeasure-pending on an export: the registration is read from the tree's page."""
    root = os.path.join(scratch, "pending-export")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 2;\n")
    write(os.path.join(root, "src/ad/b.hpp"), "int b = 2;\n")
    write(os.path.join(root, cms.REGISTRATIONS), PAGE)
    for host in ("host-a", "host-b"):
        write(os.path.join(root, cms.RESULTS, host, "file.txt"), "a results file\n")
    os.makedirs(os.path.join(root, "scripts"), exist_ok=True)
    m, p = "a" * 40, "b" * 40
    timed = row(root, "src/ad/b.hpp", "timed", m, m)

    def check_with(why, pinned=p, page=PAGE):
        write(os.path.join(root, cms.REGISTRATIONS), page)
        table(root, [row(root, "src/ad/a.hpp", cms.PENDING, m, pinned, why=why), timed])
        return run("check", "--root", root)

    code, out = check_with(WHY)
    expect("check: a pending row held by its registration passes", code == 0)
    expect("check: its last lines say the file changed, the run, and the hosts that wait",
           "src/ad/a.hpp: changed since it was measured at aaaaaaa; measured again under "
           "registered run 2; published rows still of the earlier file on: host-a host-b" in out
           and "1 measured file(s) changed under a registered run" in out)
    code, out = check_with("registered run 2; waits for: host-b")
    expect("check: one host waiting passes, and the line names it alone",
           code == 0 and "earlier file on: host-b\n" in out)
    code, out = check_with(WHY, pinned=cms.UNCOMMITTED)
    expect("check: a pending row may be uncommitted, as a stamping row", code == 0)
    for name, why in (("names no registered run", "a reason with no registration"),
                      ("has words after the hosts", WHY + "; a reason"),
                      ("has two spaces", WHY.replace(" host-b", "  host-b")),
                      ("has no list", "registered run 2")):
        code, out = check_with(why)
        expect(f"check: a pending row whose why {name} is refused",
               code == 1 and "FAIL src/ad/a.hpp: remeasure-pending, why is not" in out)
    code, out = check_with("registered run 2; waits for:")
    expect("check: a pending row that no host waits for is refused",
           code == 1 and "remeasure-pending, no host waits" in out)
    code, out = check_with("registered run 2; waits for: host-a host-c")
    expect("check: a pending row waiting for a host with no results folder is refused",
           code == 1 and "waits for host-c, which has no folder under results/" in out)
    code, out = check_with(WHY.replace("run 2;", "run 3;"))
    expect("check: a pending row naming a registration not on the page is refused",
           code == 1 and "registered run 3 is not in docs/REGISTERED-RUNS.md" in out)
    code, out = check_with(WHY, page=PAGE.replace("`src/ad/a.hpp`", "`src/ad/a.hpp.in`"))
    expect("check: a pending row whose registration does not name the file is refused",
           code == 1 and "registered run 2 does not name the file" in out)
    code, out = check_with(WHY, page=PAGE.replace("## 2.", "## 7."))
    expect("check: a page without the entry refuses the row", code == 1)
    code, out = check_with(WHY, pinned=m)
    expect("check: a pending row pinned to its measured commit is refused",
           code == 2 and "is pinned to the commit of its change" in out)
    table(root, [row(root, "src/ad/a.hpp", "timed", m, cms.UNCOMMITTED), timed])
    code, out = run("check", "--root", root)
    expect("check: a timed row left uncommitted is refused",
           code == 2 and "pinned must be a full commit hash" in out)


def pending_history_cases(scratch):
    root = os.path.join(scratch, "pending-repo")
    os.makedirs(root)
    git(root, "init", "-q")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;  // first\n")
    write(os.path.join(root, cms.REGISTRATIONS), PAGE)
    write(os.path.join(root, "scripts/.keep"), "")
    for host in ("host-a", "host-b"):
        write(os.path.join(root, cms.RESULTS, host, "file.txt"), "a results file\n")
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "measured")
    measured = git(root, "rev-parse", "HEAD")

    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;  // only the comment changed\n")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, cms.UNCOMMITTED, why=WHY)])
    code, out = run("check", "--root", root)
    expect("check: a pending row whose file is as at its measured commit is refused",
           code == 1 and "FAIL src/ad/a.hpp: remeasure-pending, the same as at its measured "
           "commit " + measured[:7] in out)
    git(root, "commit", "-q", "-am", "a comment")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, git(root, "rev-parse", "HEAD"),
                     why=WHY)])
    code, out = run("history", "--root", root)
    expect("history: a pending row pinned to a commit with the measured text is refused",
           code == 1 and "remeasure-pending, the same as at its measured commit" in out)

    write(os.path.join(root, "src/ad/a.hpp"), "int a = 2;  // the change\n")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, cms.UNCOMMITTED, why=WHY)])
    expect("check: the changed file passes as pending", run("check", "--root", root)[0] == 0)
    code, out = run("history", "--root", root)
    expect("history: an uncommitted pending row fails until it is pinned",
           code == 1 and "src/ad/a.hpp: pinned to no commit yet" in out)
    git(root, "commit", "-q", "-am", "the change")
    change = git(root, "rev-parse", "HEAD")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, change, why=WHY)])
    expect("history: the pending row pinned to its change passes",
           run("history", "--root", root)[0] == 0)

    # The placing of a host re-pins the row to the run's commit: one where the file is the one
    # pinned passes; one where it has changed again fails on its hash.
    write(os.path.join(root, "README.md"), "hand text\n")
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "hand text only")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, git(root, "rev-parse", "HEAD"),
                     why=WHY)])
    expect("history: a re-pin to a later commit with the same file passes",
           run("history", "--root", root)[0] == 0)
    pinned_row = row(root, "src/ad/a.hpp", cms.PENDING, measured, "", why=WHY)
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 3;  // changed again\n")
    git(root, "commit", "-q", "-am", "changed again")
    later = git(root, "rev-parse", "HEAD")
    pinned_row[3] = later
    table(root, [pinned_row])
    code, out = run("history", "--root", root)
    expect("history: a re-pin to a commit where the file's hash differs is refused",
           code == 1 and f"FAIL src/ad/a.hpp at {later[:7]}: gives 1 lines and " in out
           and f", the table 1 and {pinned_row[6][:12]}" in out)
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 2;  // the change\n")
    git(root, "commit", "-q", "-am", "back")
    table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, git(root, "rev-parse", "HEAD"),
                     why=WHY)])
    write(os.path.join(root, cms.REGISTRATIONS), PAGE.replace("`src/ad/a.hpp`", "the file"))
    code, out = run("history", "--root", root)
    expect("history: it refuses the row too when the registration does not name the file",
           code == 1 and "registered run 2 does not name the file" in out)


def ids_check(root):
    """scripts/check_commit_ids.py check on root, with every file of it tracked for the check
    and the index put back as HEAD has it after."""
    git(root, "add", "-A")
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = cms.commit_ids.main(["check", "--root", root])
    git(root, "read-tree", "HEAD")
    return code, out.getvalue()


def id_map(root, rows):
    with open(os.path.join(root, cms.MAP), "w", encoding="utf-8") as h:
        h.write("# a scratch map\n" + ",".join(cms.commit_ids.MAP_COLUMNS) + "\n")
        for r in rows:
            h.write(",".join(r) + "\n")


def map_cases(scratch):
    """history through scripts/commit_ids.csv: an id of a history this repository does not hold,
    read at the commit the map gives, its tree, its ancestry and the map's form checked."""
    root = os.path.join(scratch, "map-repo")
    os.makedirs(root)
    git(root, "init", "-q")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;\n")
    write(os.path.join(root, "scripts/.keep"), "")
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "first")
    first = git(root, "rev-parse", "HEAD")
    write(os.path.join(root, "notes.txt"), "a note\n")
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", "a note")
    noted = git(root, "rev-parse", "HEAD")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 2;\n")
    git(root, "commit", "-q", "-am", "a change")
    changed = git(root, "rev-parse", "HEAD")
    write(os.path.join(root, "src/ad/a.hpp"), "int a = 1;\n")
    git(root, "commit", "-q", "-am", "the change undone")
    tree = {c: git(root, "rev-parse", c + "^{tree}") for c in (first, noted, changed)}
    side = git(root, "commit-tree", tree[noted], "-p", first, "-m", "a side line")
    lines, sha = digest("int a = 1;\n")
    old, gone, other = "d" * 40, "c" * 40, "e" * 40

    def a_row(commit):
        return ["src/ad/a.hpp", "timed", commit, commit, "c", str(lines), sha, "scratch"]

    def history_with(rows, ids):
        table(root, rows)
        id_map(root, ids)
        return run("history", "--root", root)

    code, out = history_with([a_row(old)], [[old, noted, tree[noted]]])
    expect("history: an id absent from the repository with a row in the map is judged and passes",
           code == 0 and "1 of the 1 commit(s) in scripts/commit_ids.csv read" in out)
    expect("check: it passes with the map", run("check", "--root", root)[0] == 0)
    def table_text():
        with open(os.path.join(root, cms.TABLE), encoding="utf-8") as h:
            return h.read()

    before = table_text()
    expect("write: recomputes the same line count and hash through the map",
           run("write", "--root", root)[0] == 0 and table_text() == before)

    code, out = history_with([a_row(old)], [[old, noted, other]])
    expect("history: a row whose commit has another tree than the row's fails",
           code == 1 and f"FAIL scripts/commit_ids.csv: ddddddd is read at {noted[:7]}, whose tree "
           f"is {tree[noted][:7]}, not eeeeeee" in out)
    code, out = history_with([a_row(old)], [[old, first, tree[noted]]])
    expect("history: a row whose commit is changed to another commit fails",
           code == 1 and f"FAIL scripts/commit_ids.csv: ddddddd is read at {first[:7]}, whose tree "
           f"is {tree[first][:7]}, not {tree[noted][:7]}" in out)
    code, out = history_with([a_row(old)], [[old, changed, tree[changed]]])
    expect("history: a row naming another commit with that commit's tree fails on the hash",
           code == 1 and f"FAIL src/ad/a.hpp at ddddddd (read at {changed[:7]}): gives 1 lines "
           "and " in out)

    code, out = history_with([a_row(old), ["src/ad/b.hpp"] + a_row(gone)[1:]],
                             [[old, noted, tree[noted]]])
    expect("history: an absent id with no row skips with 77, saying so",
           code == cms.SKIP and "pinned commit ccccccc is not in this repository; nothing judged"
           in out)
    code, out = history_with([a_row(old)], [[old, "f" * 40, tree[noted]]])
    expect("history: a row whose commit is not in the repository skips with 77, naming both",
           code == cms.SKIP and "pinned commit ddddddd, read at fffffff by scripts/commit_ids.csv, "
           "is not in this repository; nothing judged" in out)

    code, out = history_with([a_row(first)], [[first, noted, tree[noted]]])
    expect("history: a cited id present in the repository with another tree than its row's fails",
           code == 1 and f"FAIL scripts/commit_ids.csv: {first[:7]} is in this repository with "
           f"tree {tree[first][:7]}, not {tree[noted][:7]}" in out)

    code, out = history_with([a_row(old)], [[old, side, tree[noted]]])
    expect("history: a row whose commit is off the history of HEAD fails",
           code == 1 and f"FAIL {side[:7]}, read for ddddddd, is not HEAD or an ancestor of it"
           in out)
    code, out = history_with([a_row(side)], [])
    expect("history: a pinned commit off the history of HEAD fails with no row too",
           code == 1 and f"FAIL {side[:7]}, read for {side[:7]}, is not HEAD or an ancestor" in out)

    # Which ids may have a row is the map check's rule (scripts/check_commit_ids.py check), over
    # every tracked file; this checker reads such a row like any other.
    code, out = history_with([a_row(old)], [["9" * 40, noted, tree[noted]],
                                            [old, noted, tree[noted]]])
    code, out = ids_check(root)
    expect("commit ids: a map row whose cited id no tracked file cites is refused",
           code == 1 and f"FAIL scripts/commit_ids.csv: the row for {'9' * 40} is for an id that "
           "no tracked file but the map cites" in out)
    expect("check: it leaves the stray row to the map check, which refuses it",
           run("check", "--root", root)[0] == 0 and run("history", "--root", root)[0] == 0
           and ids_check(root)[0] == 1)
    code, out = history_with([a_row(old)], [[old, noted, tree[noted]], [old, noted, tree[noted]]])
    expect("history: a cited id that matches two rows is refused",
           code == 2 and "scripts/commit_ids.csv: ddddddd matches two rows" in out)
    code, out = history_with([a_row(old), ["src/ad/b.hpp"] + a_row(gone)[1:]],
                             [[old, noted, tree[noted]], [gone, noted, tree[noted]]])
    expect("history: map rows not sorted by cited_id are refused",
           code == 2 and "the rows are not sorted by cited_id" in out)
    form = "a row is not a cited id of 7 to 40 hex digits and two full commit hashes"
    code, out = history_with([a_row(old)], [[old, noted[:7], tree[noted]]])
    expect("history: a map row with a short commit is refused", code == 2 and form in out)
    code, out = history_with([a_row(old)], [[old, noted, tree[noted][:7]]])
    expect("history: a map row with a short tree is refused as malformed, not compared",
           code == 2 and form in out)

    # A row for an id the registrations page cites, in the form it cites it.
    page = os.path.join(root, cms.REGISTRATIONS)
    short, longer = "abcdef1", "abcdef12"
    write(page, f"# Registered runs\n\nThe window exported `{short}`.\n")
    code, out = history_with([a_row(old)], [[short, noted, tree[noted]],
                                            [old, noted, tree[noted]]])
    expect("history: a short map row whose id the page cites passes",
           code == 0 and "2 of the 2 commit(s) in scripts/commit_ids.csv read" in out)
    code, out = history_with([a_row(old)], [[short, first, tree[noted]],
                                            [old, noted, tree[noted]]])
    expect("history: a page's row whose commit has another tree fails",
           code == 1 and f"FAIL scripts/commit_ids.csv: abcdef1 is read at {first[:7]}" in out)
    write(page, "# Registered runs\n\nNo commit is named here.\n")
    uncited = "FAIL scripts/commit_ids.csv: the row for abcdef1 is for an id that no tracked file"
    history_with([a_row(old)], [[short, noted, tree[noted]], [old, noted, tree[noted]]])
    code, out = ids_check(root)
    expect("commit ids: a short map row whose id no tracked file cites is refused",
           code == 1 and uncited in out)
    write(page, f"# Registered runs\n\nThe window exported `{longer}`.\n")
    history_with([a_row(old)], [[short, noted, tree[noted]], [old, noted, tree[noted]]])
    code, out = ids_check(root)
    expect("commit ids: a cited id found only inside a longer hex word on its right is refused",
           code == 1 and uncited in out)
    write(page, f"# Registered runs\n\nThe window exported `a{short}`.\n")
    history_with([a_row(old)], [[short, noted, tree[noted]], [old, noted, tree[noted]]])
    code, out = ids_check(root)
    expect("commit ids: a cited id found only inside a longer hex word on its left is refused",
           code == 1 and uncited in out)
    write(page, f"# Registered runs\n\n`{short}` and `{longer}`.\n")
    code, out = history_with([a_row(old)], [[short, noted, tree[noted]],
                                            [longer, noted, tree[noted]],
                                            [old, noted, tree[noted]]])
    expect("history: a cited id that is a prefix of another row's is refused",
           code == 2 and "scripts/commit_ids.csv: abcdef1 matches two rows" in out)
    code, out = history_with([a_row(old)], [["abcdef", noted, tree[noted]],
                                            [old, noted, tree[noted]]])
    expect("history: a cited id of fewer than 7 hex digits is refused", code == 2 and form in out)
    os.remove(page)
    os.remove(os.path.join(root, cms.MAP))

    # A remeasure-pending row's comparison with its measured commit, read through the map.
    write(page, PAGE)
    for host in ("host-a", "host-b"):
        write(os.path.join(root, cms.RESULTS, host, "file.txt"), "a results file\n")
    head = git(root, "rev-parse", "HEAD")
    absent = "b" * 40

    def pending_with(measured, ids, mode="check"):
        table(root, [row(root, "src/ad/a.hpp", cms.PENDING, measured, head, why=WHY)])
        id_map(root, ids)
        return run(mode, "--root", root)

    code, out = pending_with(absent, [])
    expect("check: a pending row whose measured commit is not in the checkout says the "
           "comparison was not made",
           code == 0 and "NOT COMPARED src/ad/a.hpp: remeasure-pending, its measured commit "
           "bbbbbbb is not in this checkout; the comparison with it was not made" in out and
           "every file as recorded, comments aside; 1 comparison(s) with a measured commit not "
           "made, the file not read at it" in out)
    code, out = pending_with(old, [[old, noted, tree[noted]]])
    expect("check: a pending row whose measured id has a map row is compared through it and "
           "refused unchanged",
           code == 1 and "FAIL src/ad/a.hpp: remeasure-pending, the same as at its measured "
           "commit ddddddd" in out and "NOT COMPARED" not in out)
    code, out = pending_with(old, [[old, noted, tree[noted]]], "history")
    expect("history: it refuses the unchanged pending row too",
           code == 1 and "remeasure-pending, the same as at its measured commit ddddddd" in out)
    code, out = pending_with(old, [[old, changed, tree[changed]]])
    expect("check: a pending row compared through the map passes when its file changed",
           code == 0 and "NOT COMPARED" not in out and
           out.rstrip().endswith("every file as recorded, comments aside"))
    # A measured commit that is HEAD's ancestor but has no such file: a root commit without it,
    # joined to HEAD by a merge that keeps HEAD's tree.
    bare = git(root, "commit-tree", git(root, "rev-parse", f"{first}:scripts"), "-m", "no file")
    git(root, "merge", "-q", "-s", "ours", "--allow-unrelated-histories", "-m", "join", bare)
    code, out = pending_with(bare, [])
    expect("check: a pending row whose measured commit has no such file says so, not compared",
           code == 0 and f"NOT COMPARED src/ad/a.hpp: remeasure-pending, its measured commit "
           f"{bare[:7]} has no such file; the comparison with it was not made" in out and
           "every file as recorded, comments aside; 1 comparison(s) with a measured commit not "
           "made, the file not read at it" in out)
    os.remove(page)
    os.remove(os.path.join(root, cms.MAP))


def main():
    if len(sys.argv) != 2:
        print("usage: measured_sources_test.py <scratch-dir>")
        return 2
    git_environment.clear()
    scratch = os.path.abspath(sys.argv[1])
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    rule_cases()
    order_cases(scratch)
    tree_cases(scratch)
    history_cases(scratch)
    pending_tree_cases(scratch)
    pending_history_cases(scratch)
    map_cases(scratch)
    print(f"measured_sources_test: {len(FAILURES)} failure(s)")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
