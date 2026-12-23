#!/usr/bin/env python3
"""The repo scan (scripts/scan_repo.py) on agent notes files, in memory and in a scratch repo.
Also, in memory, the one user-name exception: the account in CITATION.cff's repository address.

    python3 -I tests/data/scan_repo_test.py <scratch-dir>

The scratch directory is emptied and holds a git repo of its own. Exit 0 when every case gives
its expected verdict. Standard library only.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCAN = os.path.join(HERE, "..", "..", "scripts", "scan_repo.py")
# Importing must not write scripts/__pycache__ into the working tree.
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(SCAN))

import git_environment  # noqa: E402
import scan_repo  # noqa: E402

# Split, so that this file does not match the scan's own markers.
NOTES = "CLAUDE" + ".md"
SETTINGS = "." + "claude/settings.json"

NOTE_PATHS = [
    NOTES,
    "CLAUDE" + ".local.md",
    "claude" + ".md",
    "docs/" + NOTES,
    "AGENTS.md",
    "GEMINI.md",
    ".cursorrules",
    ".windsurfrules",
    ".github/copilot-instructions.md",
    SETTINGS,
    ".cursor/rules/style.mdc",
]
PLAIN_PATHS = ["README.md", "docs/NOTES.md", "docs/TASKS.md", "src/claude_free.cpp"]

GITIGNORE = b"/." + b"claude/settings.local.json\n/" + NOTES.encode() + b"\n"


def note_findings(path=None, content=None):
    scan = scan_repo.Scan(None, None, None)
    if path is not None and content is None:
        scan.scan_path(path)
    else:
        scan.scan_notes(path, content)
    return [kind for _, _, kind in scan.findings].count("private-note")


# A made-up account name, searched as the current user's would be.
ACCOUNT = "someaccount"
CITATION_URL = b'repository-code: "https://github.com/' + ACCOUNT.encode() + b'/aad-pricer"\n'


def user_findings(path, content):
    scan = scan_repo.Scan(scan_repo.name_pattern([ACCOUNT]), None, None)
    scan.scan_file(path, content)
    return [kind for _, _, kind in scan.findings].count("user")


def user_cases():
    yield "the citation file's repository address is excused", user_findings(
        "CITATION.cff", CITATION_URL
    ), 0
    yield "the same address in another file is a finding", user_findings(
        "README.md", CITATION_URL
    ), 1
    yield "the name elsewhere in the citation file is a finding", user_findings(
        "CITATION.cff", CITATION_URL + b'title: "' + ACCOUNT.upper().encode() + b'"\n'
    ), 1
    yield "another repository's address is a finding", user_findings(
        "CITATION.cff", CITATION_URL.replace(b"/aad-pricer", b"/aad-pricer-fork")
    ), 1


HOST = "deb" + "ian"  # split, so that this file does not match the scan's forbidden name


def name_findings(text=None, path=None, file="docs/NOTES.md", kind="forbidden-name"):
    scan = scan_repo.Scan(None, None, None)
    if path is not None:
        scan.scan_path(path)
    else:
        scan.scan_file(file, text.encode())
    return [found for _, _, found in scan.findings].count(kind)


# Measured files that once held the name in a comment: the rule reads them as it reads any file.
ONCE_NAMED = (
    "bench/harness_selftest.cpp",
    "src/platform/cpu_info.hpp",
    "src/results/provenance.hpp",
)


NAME_CASES = [
    (f"on {HOST} the test failed", 1),
    (f"`{HOST}` runs the bench", 1),
    (f"{HOST.capitalize()}, `linux-zen1`.", 1),
    (f"an AMD machine running {HOST.capitalize()})", 1),
    (f"{HOST.upper()} AT NIGHT", 1),
    (f"an export from {HOST}_sync has no .git", 1),
    (f"the x{HOST}_sync tool", 1),
    (f"`linux-zen1` runs {HOST.capitalize()} 13 on an AMD Ryzen", 0),
    (f"{HOST}\t12 and {HOST}13", 0),
    (f"a {HOST}ish name", 0),
]


def cases():
    yield from user_cases()
    for text, expected in NAME_CASES:
        yield f"forbidden name in {text!r}", name_findings(text), expected
    yield "a path naming the host is a finding", name_findings(path=f"docs/{HOST}.md"), 1
    text = f"// on {HOST} the test failed"
    yield (
        "the name in a comment of each once-named measured file is a finding",
        sum(name_findings(text, file=path) for path in ONCE_NAMED),
        len(ONCE_NAMED),
    )
    for path in NOTE_PATHS:
        yield f"tracked {path} is a finding", note_findings(path), 1
    for path in PLAIN_PATHS:
        yield f"tracked {path} is not a finding", note_findings(path), 0
    yield "the two .gitignore lines are excused", note_findings(".gitignore", GITIGNORE), 0
    yield (
        "the same lines elsewhere are findings",
        note_findings("README.md", GITIGNORE),
        2,
    )
    yield (
        "another .gitignore line is a finding",
        note_findings(".gitignore", b"/" + NOTES.encode() + b".bak\n"),
        1,
    )


def git(scratch, *arguments):
    subprocess.run(
        ["git", "-C", scratch, *arguments], check=True, stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )  # fmt: skip


def scan(scratch, *flags):
    done = subprocess.run(
        [sys.executable, "-I", SCAN, "--root", scratch, *flags], capture_output=True, text=True
    )
    return done.returncode, done.stdout


def repo_cases(scratch):
    """A root notes file on disk but untracked and ignored passes; tracked, it fails."""
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    for name, content in (
        ("README.md", b"A synthetic repo.\n"),
        (".gitignore", GITIGNORE),
        (NOTES, b"Instructions for a session.\n"),
    ):
        with open(os.path.join(scratch, name), "wb") as file:
            file.write(content)
    git(scratch, "init", "-q")
    git(scratch, "add", "--", "README.md", ".gitignore")
    code, output = scan(scratch)
    yield "with no data/ the row check cannot run, so the scan cannot pass", code, 2, output
    said = "scan_repo: could not run the TAIFEX row check: there is no data/ directory"
    yield "the scan says why it could not run", int(said in output.splitlines()), 1, output
    # The flag for a clone without the data: it passes and says what did not run, and it excuses
    # nothing else.
    allow = "--allow-missing-data"
    code, output = scan(scratch, allow)
    yield "with no data/, --allow-missing-data passes the scan", code, 0, output
    said = "scan_repo: TAIFEX row check did NOT run: there is no data/ directory"
    yield "and the scan still says the row check did not run", int(said in output), 1, output
    git(scratch, "add", "-f", "--", NOTES)
    code, output = scan(scratch, allow)
    yield "--allow-missing-data still fails a tracked notes file", code, 1, output
    git(scratch, "rm", "-q", "--cached", "--", NOTES)
    # A made-up data file, untracked, so that the row check runs; no line of it is real data.
    os.makedirs(os.path.join(scratch, "data"))
    with open(os.path.join(scratch, "data", "Synthetic.csv"), "wb") as file:
        file.write(b"Header,Of,The,File\nSYNTH-1,a made-up row,0.5,1\n")
    code, output = scan(scratch)
    yield "untracked root notes file passes the scan", code, 0, output
    ignored = subprocess.run(
        ["git", "-C", scratch, "check-ignore", "-q", "--", NOTES], check=False
    ).returncode
    yield "the root notes file is ignored", ignored, 0, ""
    git(scratch, "add", "-f", "--", NOTES)
    code, output = scan(scratch)
    yield "tracked root notes file fails the scan", code, 1, output
    named = f"{NOTES}:0: private-note" in output.splitlines()
    yield "the finding names the tracked path", int(named), 1, output


def main():
    if len(sys.argv) != 2:
        print("usage: scan_repo_test.py <scratch-dir>", file=sys.stderr)
        return 2
    # So that the scratch repo is the one git acts on, even from a hook or rebase --exec.
    git_environment.clear()
    scratch = os.path.abspath(sys.argv[1])
    results = [(name, got, expected, "") for name, got, expected in cases()]
    results += list(repo_cases(scratch))
    failures = 0
    for name, got, expected, output in results:
        verdict = "ok" if got == expected else "FAILED"
        print(f"{verdict:6} {name}: {got}, expected {expected}")
        if got != expected:
            failures += 1
            for line in output.splitlines():
                print("       " + line)
    print(f"scan_repo_test: {len(results) - failures} of {len(results)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
