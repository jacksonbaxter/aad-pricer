#!/usr/bin/env python3
"""Runs the command docs/FAILING_COMMITS.md gives its reader, exactly as the page gives it, for
every commit the page lists, in the repository at <root>.

    python3 -I tests/bench/failing_commits_command_test.py <root>

The page's commits are ids of this repository's history before it was rewritten, and it says
what to run, in a clone of this history, to read one's message: one command in backquotes that
holds `resolve <hash>`. For each commit the page's table lists, this puts the id in place of
<hash>, runs the command with /bin/sh at <root>, and requires exit 0 and a first line "commit
<id>" of git log naming the commit that the row of scripts/commit_ids.csv for that id gives, with
the row's tree and in the history of HEAD. The map is read through read_map of
scripts/check_commit_ids.py, loaded by its path, the reader the scripts read it through: a map
not of its form is refused in that reader's words, exit 2. The command's output is not printed: git log
prints the author's address. Where <root> has no history (no .git, or a shallow clone) it says
NOT JUDGED and exits 77. Exit 0 every listed commit read, 1 a failure, 2 could not run.
Standard library only.
"""

import importlib.util
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.normpath(os.path.join(HERE, "..", "..", "scripts"))

sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
sys.path.insert(0, SCRIPTS)
import git_environment  # noqa: E402


def _commit_ids():
    """scripts/check_commit_ids.py, whose read_map the scripts read the map through, loaded by
    its path."""
    spec = importlib.util.spec_from_file_location("check_commit_ids",
                                                  os.path.join(SCRIPTS, "check_commit_ids.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


commit_ids = _commit_ids()
PAGE = "docs/FAILING_COMMITS.md"
MAP = commit_ids.MAP
COMMAND = re.compile(r"`([^`\n]*resolve <hash>[^`\n]*)`")
LISTED = re.compile(r"^\| *[0-9]+ \| `([0-9a-f]{7,40})` \|", re.M)
NOT_JUDGED = 77


def git(root, *args):
    done = subprocess.run(["git", "-C", root, *args], capture_output=True, text=True, check=False)
    return done.returncode, done.stdout.strip()


def main():
    if len(sys.argv) != 2:
        print("usage: failing_commits_command_test.py <root>")
        return 2
    git_environment.clear()
    root = os.path.abspath(sys.argv[1])
    if not os.path.exists(os.path.join(root, ".git")):
        print("failing_commits_command_test: NOT JUDGED: this tree has no .git; no command run")
        return NOT_JUDGED
    if git(root, "rev-parse", "--is-shallow-repository")[1] != "false":
        print("failing_commits_command_test: NOT JUDGED: this clone is shallow; no command run")
        return NOT_JUDGED
    try:
        ids = commit_ids.read_map(root)
    except commit_ids.MapError as e:
        print(f"failing_commits_command_test: {e}")
        return 2
    with open(os.path.join(root, PAGE), encoding="utf-8") as h:
        page = h.read()
    commands = COMMAND.findall(page)
    if len(commands) != 1:
        print(f"failing_commits_command_test: FAIL {PAGE} gives {len(commands)} commands holding "
              f"`resolve <hash>`, not 1")
        return 1
    command = commands[0]
    listed = LISTED.findall(page)
    if not listed:
        print(f"failing_commits_command_test: FAIL {PAGE} lists no commit")
        return 1
    failures = 0
    for cited in listed:
        found = [(c, *ids[c]) for c in commit_ids.rows_for(ids, cited)]
        done = subprocess.run(["/bin/sh", "-c", command.replace("<hash>", cited)], cwd=root,
                              capture_output=True, text=True, check=False)
        heads = [line for line in done.stdout.split("\n") if line.startswith("commit ")]
        named = heads[0].split()[1] if heads else ""
        why = None
        if len(found) != 1:
            why = f"has {len(found)} rows in {MAP}, not 1"
        elif done.returncode != 0:
            why = f"the command exits {done.returncode}"
        elif named != found[0][1]:
            why = f"git log names {named[:12] or 'no commit'}, the map {found[0][1][:12]}"
        elif git(root, "rev-parse", named + "^{tree}")[1] != found[0][2]:
            why = f"{named[:12]} has another tree than the row's"
        elif git(root, "merge-base", "--is-ancestor", named, "HEAD")[0] != 0:
            why = f"{named[:12]} is not HEAD or an ancestor of it"
        if why:
            failures += 1
            print(f"failing_commits_command_test: FAIL {cited[:12]}: {why}")
    if failures:
        print(f"failing_commits_command_test: {failures} of {len(listed)} listed commits failed")
        return 1
    print(f"failing_commits_command_test: the page's command gives each of the {len(listed)} "
          f"listed commits' message at the commit of this history the map gives, with its tree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
