#!/usr/bin/env python3
"""Tests of scripts/fault_injection.py, on a small throwaway CMake project.

    python3 -I faults/test_fault_injection.py

Needs cmake, ninja and a C++ compiler, and takes under a minute. Scratch files go to
build/fault-selftest/. Each test copies the runner into a project of its own and drives it as a
user would, so the exit code and the output are what is checked.
"""

import contextlib
import importlib.util
import io
import json
import os
import platform
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
RUNNER = REPO / "scripts" / "fault_injection.py"
GIT_ENVIRONMENT = REPO / "scripts" / "git_environment.py"  # The runner imports it.
SCRATCH = REPO / "build" / "fault-selftest"

sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
sys.path.insert(0, str(GIT_ENVIRONMENT.parent))
import git_environment  # noqa: E402

# So that each project's git is its own, even when this is started from a hook or rebase --exec,
# and however its tests are started: as a script, by unittest or by any other runner's import.
git_environment.clear()

PRESETS = {
    "version": 6,
    "configurePresets": [
        {
            "name": "release",
            "generator": "Ninja",
            "binaryDir": "${sourceDir}/build/release",
            "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
        }
    ],
}
LISTS = """cmake_minimum_required(VERSION 3.25)
project(tiny CXX)
add_executable(tiny_check main.cpp)
set_target_properties(tiny_check PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
# A target this build never has, as aadp_count_branches on macOS, for a fault of another system.
if(TINY_ELSEWHERE)
  add_executable(tiny_elsewhere main.cpp)
endif()
"""
MAIN = """#include <cstdio>
#include <cstring>
static const int kLimit = 3;
int Add(int a, int b) { return a + b; }
int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--fail") == 0) return 1;
  if (argc > 1 && std::strcmp(argv[1], "--chatty") == 0) std::puts("ADD IS WRONG");
  if (Add(2, 3) != 5) {
    std::puts("ADD IS WRONG");
    return 1;
  }
  if (kLimit != 3) {
    std::puts("LIMIT IS WRONG");
    return 2;
  }
  return 0;
}
"""


def fault(fault_id, edits, **overrides):
    entry = {
        "id": fault_id,
        "kind": "oracle",
        "covers": "the adder",
        "bug": "A deliberate bug for the runner's own tests.",
        "edits": edits,
        "preset": "release",
        "targets": ["tiny_check"],
        "command": ["{build}/bin/tiny_check"],
        "detect": "test",
        "reason": "ADD IS WRONG",
        "timeout_s": 20,
    }
    entry.update(overrides)
    return entry


def swap(find, replace, file="main.cpp"):
    return {"file": file, "find": find, "replace": replace}


LOGS = Path("build/fault/logs")  # The runner's log folder in a project, as the runner lays it out.
LOG_LINES = 40  # The last lines of each log that a missing row shows,
LOG_FILES = 12  # of the newest logs, at most this many,
LOG_WIDTH = 400  # and of each line its first this many characters.


def modified(log):
    try:
        return log.lstat().st_mtime
    except OSError:  # Gone since the listing: read_lines says so.
        return 0.0


def read_lines(log, root):
    """The lines of a log, or one line saying why it could not be read: an error here must not
    hide the failure the logs are shown for."""
    try:
        return log.read_text(errors="replace").splitlines()
    except Exception as error:
        why = str(error).replace(f"{root}/", "").replace(str(Path.home()), "<home>")
        return [f"could not be read: {type(error).__name__}: {why}"]


def cut_line(line):
    if len(line) <= LOG_WIDTH:
        return line
    return f"{line[:LOG_WIDTH]} ..., its first {LOG_WIDTH} of {len(line)} characters"


def log_tails(root):
    """The end of each log the runner left in the project at root, newest last, each under its
    path in the project. A run that stopped early names its log, which a CI machine throws away."""
    if root is None:
        return ""
    logs = sorted((root / LOGS).glob("*"), key=lambda log: (modified(log), log.name))
    if not logs:
        return f"\nno log in {LOGS}"
    text = ""
    if len(logs) > LOG_FILES:
        text += f"\n{len(logs) - LOG_FILES} older logs of {LOGS} not shown"
        logs = logs[-LOG_FILES:]
    for log in logs:
        lines = read_lines(log, root)
        cut = f", its last {LOG_LINES} of {len(lines)} lines" if len(lines) > LOG_LINES else ""
        tail = "\n".join(cut_line(line) for line in lines[-LOG_LINES:])
        text += f"\n--- {log.relative_to(root)}{cut}:\n" + tail
    return text


class Rows(dict):
    """A report's rows by fault id. Reading one that is not there fails the test with the runner's
    whole output, since a run that stopped before its faults prints why and no row, and with the
    end of the project's logs when there is a project."""

    def __init__(self, rows, output, root=None):
        super().__init__(rows)
        self.output, self.root = output, root

    def __missing__(self, name):
        message = f"no row for {name!r} in the runner's output:\n{self.output}"
        raise AssertionError(message + log_tails(self.root))


class Project:
    def __init__(self, name, faults):
        self.root = SCRATCH / name
        if self.root.exists():
            shutil.rmtree(self.root)
        (self.root / "scripts").mkdir(parents=True)
        (self.root / "faults").mkdir()
        shutil.copy(RUNNER, self.root / "scripts" / "fault_injection.py")
        shutil.copy(GIT_ENVIRONMENT, self.root / "scripts" / "git_environment.py")
        (self.root / "CMakePresets.json").write_text(json.dumps(PRESETS))
        (self.root / "CMakeLists.txt").write_text(LISTS)
        (self.root / "main.cpp").write_text(MAIN)
        self.write_manifest(faults)

    def write_manifest(self, faults):
        text = json.dumps({"schema": 1, "faults": faults}, indent=1)
        (self.root / "faults" / "manifest.json").write_text(text)

    def commit(self):
        identity = ["-c", "user.name=test", "-c", "user.email=test@example.invalid"]
        for command in (["init", "-q"], ["add", "-A"], ["commit", "-q", "-m", "x"]):
            subprocess.run(["git", "-C", str(self.root), *identity, *command], check=True)

    def run(self, *arguments):
        return subprocess.run(
            [sys.executable, "-I", "scripts/fault_injection.py", *arguments],
            cwd=self.root,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )

    def committed(self, faults=None):
        if faults is not None:
            self.write_manifest(faults)
        self.commit()
        return self

    def rows(self, output):
        rows = {}
        for line in output.splitlines():
            fields = [part.strip() for part in line.split(" | ")]
            if len(fields) == 6 and not line.startswith("columns:"):
                rows[fields[0]] = fields
        return Rows(rows, output, self.root)


class MissingRows(unittest.TestCase):
    def made_up(self, name):
        """A project root with nothing in it but what the test puts there."""
        root = SCRATCH / name
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True)
        return type("MadeUp", (), {"root": root})

    def test_a_missing_row_fails_with_the_runners_output_and_a_present_one_is_read(self):
        project = self.made_up("missing-row")
        stopped = "fault_injection: could not run: RuntimeError('no build tree')\n"
        with self.assertRaises(AssertionError) as caught:
            Project.rows(project, stopped)["built"]
        self.assertIn(stopped, str(caught.exception))
        self.assertIn("no row for 'built'", str(caught.exception))
        row = "built | the adder | pass | 1 | ADD IS WRONG | caught\n"
        self.assertEqual(
            Project.rows(project, stopped + row)["built"],
            ["built", "the adder", "pass", "1", "ADD IS WRONG", "caught"],
        )

    def test_a_missing_row_shows_the_end_of_each_log_the_runner_left(self):
        project = self.made_up("missing-row-logs")
        logs = project.root / LOGS
        logs.mkdir(parents=True)
        missing = 'CMake Error: Unable to find a build program corresponding to "Ninja".'
        (logs / "configure-release.txt").write_text(f"-- Configuring incomplete\n{missing}\n")
        long = [f"long log line {n:02d}" for n in range(1, LOG_LINES + 6)]
        (logs / "real-baseline-run.txt").write_text("\n".join(long) + "\n")
        stopped = "fault_injection: could not run: CannotRun('cmake --preset release failed')\n"
        with self.assertRaises(AssertionError) as caught:
            Project.rows(project, stopped)["built"]
        message = str(caught.exception)
        self.assertIn(stopped, message)
        self.assertIn(f"--- {LOGS}/configure-release.txt:\n", message)
        self.assertIn(missing, message)
        cut = f", its last {LOG_LINES} of {len(long)} lines:\n"
        self.assertIn(f"--- {LOGS}/real-baseline-run.txt{cut}", message)
        self.assertIn(long[-1], message)
        self.assertNotIn(long[4], message)
        self.assertNotIn(str(project.root), message)

    def missing_row_message(self, project):
        """The message of the error that reading a missing row raises, which must be the test's
        failure and not another error that hides it."""
        with self.assertRaises(Exception) as caught:
            Project.rows(project, "fault_injection: could not run: CannotRun('x')\n")["built"]
        self.assertIsInstance(caught.exception, AssertionError, repr(caught.exception))
        return str(caught.exception)

    def test_a_log_that_cannot_be_read_is_named_and_the_others_still_shown(self):
        project = self.made_up("missing-row-unreadable")
        logs = project.root / LOGS
        logs.mkdir(parents=True)
        (logs / "a-directory").mkdir()
        (logs / "a-broken-link.txt").symlink_to(logs / "nowhere.txt")
        (logs / "configure-release.txt").write_text("CMake Error: the last line\n")
        message = self.missing_row_message(project)
        self.assertIn(f"--- {LOGS}/a-directory:\ncould not be read: IsADirectoryError: ", message)
        self.assertIn(
            f"--- {LOGS}/a-broken-link.txt:\ncould not be read: FileNotFoundError: ", message
        )
        self.assertIn(f"--- {LOGS}/configure-release.txt:\nCMake Error: the last line", message)
        self.assertNotIn(str(project.root), message)

    def test_only_the_newest_logs_are_shown_and_the_others_counted(self):
        project = self.made_up("missing-row-many")
        logs = project.root / LOGS
        logs.mkdir(parents=True)
        for n in range(LOG_FILES + 1):
            log = logs / f"log-{n:02d}.txt"
            log.write_text(f"line of log {n:02d}\n")
            os.utime(log, (1_000_000 + n, 1_000_000 + n))
        message = self.missing_row_message(project)
        self.assertIn(f"\n1 older logs of {LOGS} not shown\n", message)
        self.assertNotIn("log-00.txt", message)
        for n in range(1, LOG_FILES + 1):
            self.assertIn(f"--- {LOGS}/log-{n:02d}.txt:\nline of log {n:02d}", message)

    def test_a_long_line_is_cut_and_says_so(self):
        project = self.made_up("missing-row-wide")
        logs = project.root / LOGS
        logs.mkdir(parents=True)
        wide = "x" * LOG_WIDTH + "y" * 100
        (logs / "configure-release.txt").write_text(f"short\n{wide}\n")
        message = self.missing_row_message(project)
        cut = f"{'x' * LOG_WIDTH} ..., its first {LOG_WIDTH} of {len(wide)} characters"
        self.assertIn(f"--- {LOGS}/configure-release.txt:\nshort\n{cut}", message)
        self.assertNotIn("y", message.split(f"{LOGS}/configure-release.txt", 1)[1])


class Verdicts(unittest.TestCase):
    def verdict(self, name, *faults):
        project = Project(name, list(faults)).committed()
        done = project.run()
        return done, project.rows(done.stdout), project

    def test_a_real_bug_is_caught_and_the_tree_is_left_alone(self):
        done, rows, project = self.verdict("caught", fault("real", [swap("a + b", "a - b")]))
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertEqual(rows["real"][1:], ["the adder", "pass", "1", "ADD IS WRONG", "caught"])
        self.assertEqual((project.root / "main.cpp").read_text(), MAIN)
        self.assertEqual((project.root / "build/fault/copy/main.cpp").read_text(), MAIN)

    def test_a_fault_that_changes_no_behaviour_is_not_caught(self):
        done, rows, _ = self.verdict("no-change", fault("same", [swap("a + b", "b + a")]))
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["same"][3:], ["0", "command passed", "not-caught"])

    def test_a_find_matching_nothing_is_not_applied(self):
        done, rows, _ = self.verdict("nothing", fault("gone", [swap("a * b", "a - b")]))
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["gone"][5], "not-applied")
        self.assertIn("find matched 0 times", rows["gone"][4])

    def test_a_find_matching_twice_is_not_applied(self):
        done, rows, _ = self.verdict("twice", fault("two", [swap("ADD IS WRONG", "ADD")]))
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["two"][5], "not-applied")
        self.assertIn("find matched 2 times", rows["two"][4])

    def test_overlapping_matches_count(self):
        done, rows, _ = self.verdict("overlap", fault("lap", [swap("  ", "\t")]))
        self.assertEqual(rows["lap"][5], "not-applied", done.stdout)
        self.assertNotIn("find matched 1 times", rows["lap"][4])

    def test_a_compile_error_in_test_mode_is_not_caught(self):
        done, rows, _ = self.verdict("compile", fault("broken", [swap("a + b", "a + nowhere")]))
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["broken"][3], "build-failed")
        self.assertEqual(rows["broken"][5], "not-caught")
        self.assertIn("did not compile", rows["broken"][4])

    def test_a_failure_for_another_reason_is_not_caught(self):
        done, rows, _ = self.verdict(
            "other", fault("other", [swap("kLimit = 3", "kLimit = 4")], reason="ADD IS WRONG")
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["other"][3], "2")
        self.assertEqual(rows["other"][5], "not-caught")

    def test_a_timeout_is_not_caught_even_if_the_reason_printed(self):
        hang = 'std::puts("ADD IS WRONG"); std::fflush(stdout); for (volatile int i = 0;;) i = 0;\n'
        done, rows, _ = self.verdict(
            "timeout", fault("hang", [swap("  if (kLimit != 3) {", hang + "  if (kLimit != 3) {")],
                             timeout_s=2)
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["hang"][3:], ["timeout", "timed out after 2 s", "not-caught"])

    def test_build_mode_catches_a_named_compile_error(self):
        edit = {"file": "main.cpp", "append": '\nstatic_assert(1 == 2, "NAMED REASON");\n'}
        done, rows, _ = self.verdict(
            "build", fault("assert", [edit], detect="build", reason="NAMED REASON")
        )
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertEqual(rows["assert"][5], "caught")

    def test_build_mode_needs_the_build_to_fail_for_the_named_reason(self):
        done, rows, _ = self.verdict(
            "build-other",
            fault("wrong", [swap("a + b", "a + nowhere")], detect="build", reason="NAMED REASON"),
            fault("fine", [swap("a + b", "b + a")], detect="build", reason="NAMED REASON"),
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["wrong"][5], "not-caught")
        self.assertEqual(rows["fine"][3:], ["0", "build succeeded", "not-caught"])

    def test_a_check_with_no_build_runs_directly(self):
        done, rows, project = self.verdict(
            "no-build",
            fault(
                "script",
                [swap("a + b", "a - b")],
                targets=[],
                command=["grep", "-c", "a [+] b", "main.cpp"],
                reason="^0$",
            ),
        )
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertEqual(rows["script"][5], "caught")
        self.assertFalse((project.root / "build/fault/copy/build/release").exists())

    def test_a_failing_baseline_is_reported_as_such(self):
        done, rows, _ = self.verdict(
            "baseline",
            fault("bad", [swap("a + b", "a - b")], command=["{build}/bin/tiny_check", "--fail"]),
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["bad"][2], "fail")
        self.assertEqual(rows["bad"][5], "baseline-failed")

    def test_a_regex_matching_the_baseline_proves_nothing(self):
        done, rows, _ = self.verdict(
            "chatty",
            fault("loud", [swap("a + b", "a - b")], command=["{build}/bin/tiny_check", "--chatty"]),
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["loud"][5], "baseline-failed")
        self.assertIn("matches the passing baseline", rows["loud"][4])

    def test_several_edits_and_a_restore_between_faults(self):
        done, rows, project = self.verdict(
            "several",
            fault(
                "pair",
                [
                    swap("a + b", "a - b"),
                    {"file": "main.cpp", "append": "\n// A second edit.\n"},
                ],
            ),
            fault("half", [swap("a + b", "a - b"), swap("no such text", "x")]),
            # Only correct if neither mutation above outlived its fault in the objects.
            fault("after", [swap("kLimit = 3", "kLimit = 4")], reason="LIMIT IS WRONG"),
        )
        self.assertEqual(rows["pair"][5], "caught", done.stdout)
        self.assertEqual(rows["half"][5], "not-applied", done.stdout)
        self.assertEqual(rows["after"][2:], ["pass", "2", "LIMIT IS WRONG", "caught"])
        self.assertEqual((project.root / "build/fault/copy/main.cpp").read_text(), MAIN)


def script(text):
    """A check with no build: a small shell script, run in the copy."""
    return {"targets": [], "command": ["sh", "-c", text]}


class ChecksAsTheyReallyRun(unittest.TestCase):
    def outcome(self, name, *faults, before=None):
        project = Project(name, list(faults)).committed()
        if before:
            before(project)
        done = project.run()
        return done, project.rows(done.stdout), project

    def test_a_baseline_that_passes_with_another_exit(self):
        check = 'grep -q "a - b" main.cpp && { echo PLANTED; exit 3; }; exit 2'
        done, rows, _ = self.outcome(
            "baseline-exit",
            fault("right", [swap("a + b", "a - b")], baseline_exit=2, reason="PLANTED",
                  **script(check)),
            fault("exact", [swap("a + b", "a - b")], baseline_exit=2, mutated_exit=3,
                  reason="PLANTED", **script(check)),
            fault("wrong", [swap("a + b", "a - b")], baseline_exit=2, mutated_exit=4,
                  reason="PLANTED", **script(check)),
            fault("same", [swap("a + b", "a + b + 0")], baseline_exit=2, reason="PLANTED",
                  **script(check)),
            fault("strict", [swap("a + b", "a - b")], reason="PLANTED", **script(check)),
        )
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["right"][2:], ["pass", "3", "PLANTED", "caught"])
        self.assertEqual(rows["exact"][5], "caught")
        self.assertEqual(rows["wrong"][3:], ["3", "expected exit 4", "not-caught"])
        self.assertEqual(rows["same"][3:], ["2", "command passed", "not-caught"])
        self.assertEqual(rows["strict"][2:4], ["fail", "-"])
        self.assertEqual(rows["strict"][5], "baseline-failed")

    def test_the_job_limit_reaches_the_command_and_a_nested_check(self):
        check = (
            'test "$1" = 3 && test "$AADP_JOBS" = 3 || { echo WRONG JOBS; exit 2; }; '
            'grep -q "a - b" main.cpp && { echo PLANTED; exit 1; }; exit 0'
        )
        entry = fault("jobs", [swap("a + b", "a - b")], targets=[],
                      command=["sh", "-c", check, "sh", "{jobs}"], reason="PLANTED")
        project = Project("job-limit", [entry]).committed()
        done = project.run("--jobs", "3")
        self.assertEqual(project.rows(done.stdout)["jobs"][5], "caught", done.stdout)

    def test_a_mutated_exit_equal_to_the_baseline_is_refused(self):
        entry = fault("bad", [swap("a + b", "a - b")], baseline_exit=3, mutated_exit=3)
        done = Project("exit-clash", [entry]).committed().run()
        self.assertEqual(done.returncode, 2, done.stdout)
        self.assertIn("mutated_exit equals", done.stdout)

    def test_the_git_field_gives_a_tree_of_its_own_and_leaves_the_real_index(self):
        check = (
            'test "$(git ls-files main.cpp)" = main.cpp || { echo NO TREE; exit 2; }; '
            'grep -q "a - b" main.cpp && { echo PLANTED; exit 1; }; exit 0'
        )
        real_tree = fault("tree", [swap("a + b", "a - b")], git=True, reason="PLANTED",
                          **script(check))
        no_tree = fault("no-tree", [swap("a + b", "a - b")], reason="PLANTED", **script(check))
        done, rows, project = self.outcome("git-tree", real_tree, no_tree)
        self.assertEqual(rows["tree"][5], "caught", done.stdout)
        self.assertEqual(rows["no-tree"][5], "baseline-failed", done.stdout)
        self.assertFalse((project.root / "build/fault/copy/.git").exists())
        index = subprocess.run(
            ["git", "-C", str(project.root), "ls-files"], stdout=subprocess.PIPE, text=True
        )
        self.assertNotIn("build/", index.stdout)
        self.assertIn("main.cpp", index.stdout)

    def test_the_data_field_gives_a_private_copy_and_a_missing_one_is_baseline_failed(self):
        check = (
            'read line < data/sample.txt; test "$line" = real || { echo NO DATA; exit 2; }; '
            'grep -q "a - b" main.cpp || exit 0; '
            "echo overwritten > data/sample.txt; echo PLANTED; exit 1"
        )
        entry = fault("reads", [swap("a + b", "a - b")], data=True, reason="PLANTED",
                      **script(check))

        def add_data(project):
            (project.root / "data").mkdir()
            (project.root / "data/sample.txt").write_text("real\n")

        done, rows, project = self.outcome("data-copy", entry, before=add_data)
        self.assertEqual(rows["reads"][5], "caught", done.stdout)
        self.assertEqual((project.root / "data/sample.txt").read_text(), "real\n")
        self.assertFalse((project.root / "build/fault/copy/data").exists())
        done, rows, _ = self.outcome("data-gone", entry)
        self.assertEqual(rows["reads"][5], "baseline-failed", done.stdout)
        self.assertIn("no data/", rows["reads"][4])

    def test_a_line_of_another_file_is_appended_and_a_short_file_is_not_applied(self):
        def add_data(project):
            (project.root / "data").mkdir()
            (project.root / "data/sample.txt").write_bytes(b"header\r\nROW\xa4\x40\r\nlast\r\n")

        check = 'LC_ALL=C grep -q "ROW" notes.txt && { echo PLANTED; exit 1; }; exit 0'

        def appended(line):
            return [{"file": "notes.txt", "append_line_of": "data/sample.txt", "line": line}]

        project = Project(
            "append-line",
            [
                fault("second", appended(2), data=True, reason="PLANTED", **script(check)),
                fault("beyond", appended(9), data=True, reason="PLANTED", **script(check)),
            ],
        )
        (project.root / "notes.txt").write_text("notes\n")
        project.commit()
        add_data(project)
        done = project.run()
        rows = project.rows(done.stdout)
        self.assertEqual(rows["second"][5], "caught", done.stdout)
        self.assertEqual(rows["beyond"][5], "not-applied", done.stdout)
        self.assertIn("has 3 lines", rows["beyond"][4])
        self.assertEqual((project.root / "build/fault/copy/notes.txt").read_text(), "notes\n")

    def test_output_files_are_searched_and_never_stale(self):
        check = (
            "mkdir -p build/logs; test ! -e build/logs/a.log || exit 9; "
            'grep -q "a - b" main.cpp && { echo PLANTED > build/logs/a.log; exit 1; }; exit 0'
        )
        entry = fault("logged", [swap("a + b", "a - b")], output_files=["build/logs/*.log"],
                      reason="PLANTED", **script(check))
        done, rows, project = self.outcome("output-files", entry)
        self.assertEqual(rows["logged"][3:], ["1", "PLANTED", "caught"], done.stdout)
        self.assertIn("PLANTED", (project.root / "build/fault/logs/logged-mutated-run.txt")
                      .read_text())
        done = project.run()
        self.assertEqual(project.rows(done.stdout)["logged"][5], "caught", done.stdout)

    def test_a_preset_tool_finds_the_build_tree_and_the_tools_where_it_expects_them(self):
        check = (
            'test -f build/release/CMakeCache.txt || { echo NO BUILD; exit 2; }; '
            'test -x build/tools/fake-tool || { echo NO TOOL; exit 2; }; '
            'grep -q "a - b" main.cpp && { echo PLANTED; exit 1; }; exit 0'
        )
        entry = fault("preset", [swap("a + b", "a - b")], configure=["release"], reason="PLANTED",
                      **script(check))

        def add_tool(project):
            (project.root / "build/tools").mkdir(parents=True)
            (project.root / "build/tools/fake-tool").write_text("")
            (project.root / "build/tools/fake-tool").chmod(0o755)

        done, rows, project = self.outcome("preset-paths", entry, before=add_tool)
        self.assertEqual(rows["preset"][5], "caught", done.stdout)
        # A second run keeps the build tree: only the export's files are synced.
        kept = project.root / "build/fault/copy/build/release/kept.txt"
        kept.write_text("kept\n")
        self.assertEqual(project.run().returncode, 0)
        self.assertTrue(kept.exists())

    def test_a_run_that_was_killed_leaves_no_fixture_behind(self):
        entry = fault("real", [swap("a + b", "a - b")])
        project = Project("killed", [entry]).committed()
        self.assertEqual(project.run().returncode, 0)
        copy = project.root / "build/fault/copy"
        (copy / ".git").mkdir()
        (copy / "data").mkdir()
        (copy / "data/left.txt").write_text("left\n")
        self.assertEqual(project.run().returncode, 0)
        self.assertFalse((copy / ".git").exists())
        self.assertFalse((copy / "data").exists())


class Refusals(unittest.TestCase):
    def test_a_path_leaving_the_copy_is_refused_before_anything_runs(self):
        for name, path in (("dots", "../../outside.txt"), ("absolute", "/outside.txt")):
            project = Project(name, [fault("escape", [swap("x", "y", file=path)])]).committed()
            done = project.run()
            self.assertEqual(done.returncode, 2, done.stdout)
            self.assertIn("refusing path outside the copy", done.stdout)
            self.assertFalse((project.root / "build/fault/copy").exists())

    def test_a_symlink_leaving_the_copy_is_refused_and_its_target_kept(self):
        project = Project("symlink", [fault("link", [swap("KEEP", "GONE", file="link.txt")])])
        outside = SCRATCH / "symlink-target.txt"
        outside.write_text("KEEP\n")
        (project.root / "link.txt").symlink_to(outside)
        done = project.committed().run()
        rows = project.rows(done.stdout)
        self.assertEqual(rows["link"][5], "not-applied", done.stdout)
        self.assertIn("resolves outside the copy", rows["link"][4])
        self.assertEqual(outside.read_text(), "KEEP\n")

    def test_jobs_above_the_limit_are_refused(self):
        project = Project("jobs", [fault("real", [swap("a + b", "a - b")])]).committed()
        done = project.run("--jobs", "7")
        self.assertEqual(done.returncode, 2, done.stdout)
        self.assertIn("--jobs must be between 1 and 6", done.stdout)

    def test_unknown_fault_and_bad_manifest_could_not_run(self):
        project = Project("bad", [fault("real", [swap("a + b", "a - b")])]).committed()
        done = project.run("--only", "nope")
        self.assertEqual(done.returncode, 2, done.stdout)
        self.assertIn("no such fault", done.stdout)
        entry = fault("real", [swap("a + b", "a - b")])
        del entry["bug"]
        project = Project("schema", [entry]).committed()
        self.assertEqual(project.run().returncode, 2)

    def test_a_broken_preset_could_not_run(self):
        project = Project("preset", [fault("real", [swap("a + b", "a - b")], preset="nope")])
        done = project.committed().run()
        self.assertEqual(done.returncode, 2, done.stdout)


class TheRealManifest(unittest.TestCase):
    def setUp(self):
        self.faults = json.loads((REPO / "faults" / "manifest.json").read_text())["faults"]

    def test_no_fault_runs_all_of_check_sh_so_the_step_cannot_run_itself(self):
        nested = [f for f in self.faults if f.get("command", [""])[0] == "scripts/check.sh"]
        self.assertTrue(nested)
        for entry in nested:
            command = entry["command"]
            self.assertIn("--only", command, entry["id"])
            steps = command[command.index("--only") + 1].split(",")
            self.assertNotIn("fault-injection", steps, entry["id"])

    def test_only_the_pinned_faults_carry_a_system(self):
        # The Linux ones are against aadp_count_branches, which cmake/area_bench.cmake builds on
        # Linux only. The Darwin ones are against aadp_metal_test, aadp_metal_report and
        # aadp_metal_info, or aadp_metal, which compiles the Metal backend: cmake/area_metal.cmake
        # builds them on macOS only, since the backend needs an Apple platform. Marking one more
        # fault fails here: the mark must never become a way to drop a fault.
        pinned = {
            "count-branches-never-enabled": "Linux",
            "count-branches-failure-swallowed": "Linux",
            "count-branches-sha256-round": "Linux",
            "count-branches-signal-not-passed": "Linux",
            "count-branches-orphan": "Linux",
            "metal-philox-mulhi": "Darwin",
            "metal-philox-key-swap": "Darwin",
            "metal-uniform-one": "Darwin",
            "metal-fast-math": "Darwin",
            "metal-contract-on": "Darwin",
            "metal-exp-via-exp2": "Darwin",
            "metal-log-via-shift": "Darwin",
            "metal-compensation-dropped": "Darwin",
            "metal-denormal-probe-normal": "Darwin",
            "metal-uint-probe-truncates": "Darwin",
            "metal-buffer-offset": "Darwin",
            "metal-draw-second-word": "Darwin",
            "metal-onestep-weight": "Darwin",
            "metal-no-device-skip": "Darwin",
            "metal-report-stdout": "Darwin",
            "metal-report-run-flags-text": "Darwin",
            "metal-report-price-cells": "Darwin",
            "metal-report-relative": "Darwin",
            "metal-report-gpu2-ratio": "Darwin",
            "metal-report-time-price": "Darwin",
            "metal-report-time-timed": "Darwin",
            "metal-report-buffers": "Darwin",
            "metal-report-prices-only": "Darwin",
            "metal-report-relative-row-missing": "Darwin",
        }
        marked = {f["id"]: f["system"] for f in self.faults if "system" in f}
        self.assertEqual(marked, pinned)

    def test_every_fault_applies_to_this_tree(self):
        done = subprocess.run(
            [sys.executable, "-I", str(RUNNER), "--static"], cwd=REPO, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True,
        )  # fmt: skip
        self.assertNotIn("| not-applied |", done.stdout)
        # Without data/, only the faults that read it go unjudged, and that is not a pass.
        self.assertEqual(done.returncode, 0 if (REPO / "data").is_dir() else 2, done.stdout)

    def test_no_fault_fixes_its_own_job_count(self):
        for entry in self.faults:
            command = entry.get("command", [])
            if "--jobs" in command:
                self.assertEqual(command[command.index("--jobs") + 1], "{jobs}", entry["id"])


class Static(unittest.TestCase):
    """--static: no build, the tree on disk, and the run's own rule for an edit."""

    def static(self, project, *arguments):
        done = project.run("--static", *arguments)
        lines = [line for line in done.stdout.splitlines() if " | " in line]
        rows = {line.split(" | ")[0]: line.split(" | ")[1:] for line in lines}
        return done, Rows(rows, done.stdout)

    def test_a_stale_find_is_named_and_fails_with_nothing_built(self):
        project = Project(
            "static-stale",
            [
                fault("fine", [swap("a + b", "a - b")]),
                fault("gone", [swap("a * b", "a - b")]),
                fault("two", [swap("ADD IS WRONG", "ADD")]),
                fault("lap", [swap("  ", "\t")]),
            ],
        ).committed()
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertNotIn("fine", rows)
        self.assertEqual(
            rows["gone"], ["not-applied", "edit 1 of 1: find matched 0 times in main.cpp"]
        )
        self.assertIn("find matched 2 times", rows["two"][1])
        self.assertEqual(rows["lap"][0], "not-applied")
        self.assertIn("static: 4 faults, 4 edits: applies=1 not-applied=3 unjudged=0", done.stdout)
        self.assertFalse((project.root / "build").exists())

    def test_a_missing_row_fails_with_the_output(self):
        project = Project("static-missing", [fault("fine", [swap("a + b", "a - b")])]).committed()
        done, rows = self.static(project)
        self.assertIn("static: 1 faults, 1 edits: applies=1", done.stdout)
        with self.assertRaises(AssertionError) as caught:
            rows["fine"]
        self.assertIn(f"no row for 'fine' in the runner's output:\n{done.stdout}",
                      str(caught.exception))

    def test_a_bare_gtest_reason_is_named_and_fails(self):
        edit = [swap("a + b", "a - b")]
        project = Project(
            "static-bare",
            [
                fault("bare", edit, reason=r"\[  FAILED  \] Adder\.Adds"),
                fault("bare-start", edit, reason=r"^\[  FAILED  \] Adder\.Adds"),
                fault("anchored", edit, reason=r"^\[  FAILED  \] Adder\.Adds(?:/\d+)?(?: \(|$)"),
                fault("other", edit),
            ],
        ).committed()
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(rows["bare"][0], "bare-reason")
        self.assertEqual(rows["bare-start"][0], "bare-reason")
        self.assertNotIn("anchored", rows)
        self.assertNotIn("other", rows)
        self.assertIn("applies=4 not-applied=0 unjudged=0 bare-reason=2", done.stdout)

    def test_the_tree_on_disk_is_judged_not_head(self):
        project = Project("static-disk", [fault("real", [swap("a + b", "a - b")])]).committed()
        self.assertEqual(self.static(project)[0].returncode, 0)
        (project.root / "main.cpp").write_text(MAIN.replace("a + b", "b + a"))
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("find matched 0 times", rows["real"][1])
        # The manifest on disk too: a fault re-pointed and not yet committed applies.
        project.write_manifest([fault("real", [swap("b + a", "b - a")])])
        self.assertEqual(self.static(project)[0].returncode, 0)

    def test_each_edit_is_judged_on_the_bytes_the_edits_before_it_left(self):
        project = Project(
            "static-order",
            [
                fault("chain", [swap("a + b", "a - b"), swap("a - b", "a * b")]),
                fault("alone", [swap("a - b", "a * b")]),
                fault("used-up", [swap("a + b", "a - b"), swap("a + b", "a * b")]),
                fault(
                    "appended",
                    [{"file": "main.cpp", "append": "\n// MARK\n"}, swap("// MARK", "// DONE")],
                ),
            ],
        ).committed()
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertNotIn("chain", rows)
        self.assertNotIn("appended", rows)
        self.assertIn("edit 1 of 1: find matched 0 times", rows["alone"][1])
        self.assertIn("edit 2 of 2: find matched 0 times", rows["used-up"][1])
        self.assertEqual((project.root / "main.cpp").read_text(), MAIN)

    def test_a_file_outside_the_export_does_not_apply(self):
        project = Project(
            "static-files",
            [
                fault("untracked", [swap("x", "y", file="new.txt")]),
                fault("missing", [swap("x", "y", file="nowhere.txt")]),
                fault("built", [swap("x", "y", file="build/made.txt")]),
                fault("link", [swap("KEEP", "GONE", file="link.txt")]),
            ],
        )
        outside = SCRATCH / "static-symlink-target.txt"
        outside.write_text("KEEP\n")
        (project.root / "link.txt").symlink_to(outside)
        project.committed()
        (project.root / "new.txt").write_text("x\n")
        (project.root / "build").mkdir()
        (project.root / "build/made.txt").write_text("x\n")
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("new.txt does not exist in the export", rows["untracked"][1])
        self.assertIn("nowhere.txt does not exist in the export", rows["missing"][1])
        self.assertIn("build/made.txt does not exist in the export", rows["built"][1])
        self.assertIn("link.txt resolves outside the copy", rows["link"][1])

    def test_data_is_judged_when_it_is_here_and_reported_when_it_is_not(self):
        def appended(line):
            return [{"file": "notes.txt", "append_line_of": "data/sample.txt", "line": line}]

        project = Project(
            "static-data",
            [
                fault("second", appended(2), data=True),
                fault("no-flag", appended(2)),
            ],
        )
        (project.root / "notes.txt").write_text("notes\n")
        project.committed()
        done, rows = self.static(project, "--only", "second")
        self.assertEqual(done.returncode, 2, done.stdout)
        self.assertEqual(rows["second"][0], "unjudged")
        self.assertIn("data/sample.txt is in data/, which is not here", rows["second"][1])
        self.assertIn("applies=0 not-applied=0 unjudged=1", done.stdout)
        # A clone without the data may pass, with the edit still named and counted.
        done, rows = self.static(project, "--only", "second", "--allow-missing-data")
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertEqual(rows["second"][0], "unjudged")
        (project.root / "data").mkdir()
        (project.root / "data/sample.txt").write_bytes(b"header\r\nROW\r\nlast\r\n")
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertNotIn("second", rows)
        self.assertIn("data/ is copied in only with data true", rows["no-flag"][1])
        project.write_manifest([fault("beyond", appended(9), data=True)])
        done, rows = self.static(project)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("data/sample.txt has 3 lines", rows["beyond"][1])

    def test_an_export_with_no_git_and_a_selection(self):
        project = Project("static-export", [])
        source = project.root / "src"
        source.mkdir()
        for name in ("CMakePresets.json", "CMakeLists.txt", "main.cpp", "faults"):
            shutil.move(project.root / name, source / name)
        Project.write_manifest(
            type("Export", (), {"root": source}),
            [
                fault("real", [swap("a + b", "a - b")]),
                fault("gone", [swap("a * b", "a - b")], kind="check"),
            ],
        )
        done, rows = self.static(project, "--source", "src", "--kind", "oracle")
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertIn("static: 1 faults, 1 edits: applies=1", done.stdout)
        done, rows = self.static(project, "--source", "src")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertEqual(list(rows), ["gone"])

    def test_options_that_mean_nothing_here_are_refused(self):
        project = Project("static-options", [fault("real", [swap("a + b", "a - b")])]).committed()
        for extra in (["--output", "x.txt"], ["--list"], ["--scope-note", "why"]):
            done = project.run("--static", *extra)
            self.assertEqual(done.returncode, 2, done.stdout)
            self.assertIn("--static takes no", done.stdout)


class Modes(unittest.TestCase):
    def test_source_mode_reads_an_export_with_no_git(self):
        project = Project("export-root", [])
        source = project.root / "src"
        source.mkdir()
        for name in ("CMakePresets.json", "CMakeLists.txt", "main.cpp", "faults"):
            shutil.move(project.root / name, source / name)
        (source / "COMMIT").write_text("abc1234\n")
        Project.write_manifest(
            type("Export", (), {"root": source}), [fault("real", [swap("a + b", "a - b")])]
        )
        done = project.run("--source", "src", "--output", "out/result.txt")
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertIn("commit: abc1234", done.stdout)
        self.assertTrue((project.root / "build/fault/copy/main.cpp").exists())
        self.assertEqual((source / "main.cpp").read_text(), MAIN)

    def test_committed_code_is_what_runs_not_the_working_tree(self):
        project = Project("committed", [fault("real", [swap("a + b", "a - b")])]).committed()
        (project.root / "main.cpp").write_text(MAIN.replace("a + b", "a + b + 0"))
        done = project.run()
        self.assertEqual(done.returncode, 0, done.stdout)

    def test_select_list_and_output(self):
        faults = [
            fault("one", [swap("a + b", "a - b")]),
            fault("two", [swap("kLimit = 3", "kLimit = 4")], kind="check",
                  reason="LIMIT IS WRONG"),
        ]
        project = Project("select", faults).committed()
        listed = project.run("--list", "--kind", "check")
        self.assertEqual(listed.returncode, 0, listed.stdout)
        self.assertEqual(listed.stdout.splitlines(),
                         ["two | check | test | the adder"])
        done = project.run("--only", "two", "--output", "build/result.txt")
        self.assertEqual(done.returncode, 0, done.stdout)
        text = (project.root / "build/result.txt").read_text()
        self.assertIn("claim: none\n", text)
        self.assertIn("compiler: ", text)
        self.assertIn("host_label: ", text)
        self.assertIn("utc_time: ", text)
        self.assertRegex(text, r"commit: [0-9a-f]{40}\n")
        self.assertIn("summary: caught=1 not-caught=0 not-applied=0 baseline-failed=0", text)
        self.assertNotIn(str(Path.home()), text)
        self.assertNotIn(os.environ.get("USER", "no user here"), text)

    def test_a_path_in_a_matched_reason_is_scrubbed(self):
        hook = swap("a + b", "a - b")
        marker = f'std::puts("{Path.home()}/secret/thing.cpp ADD IS WRONG");'
        edit = swap('std::puts("ADD IS WRONG");\n    return 1;', marker + "\n    return 1;")
        project = Project(
            "scrub", [fault("path", [hook, edit], reason=r"\S*thing\.cpp ADD IS WRONG")]
        ).committed()
        done = project.run("--output", "build/result.txt")
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertIn("<home>/secret/thing.cpp", (project.root / "build/result.txt").read_text())

    def test_a_reason_cut_short_inside_a_path_is_still_scrubbed(self):
        # The home directory straddles the 200-character limit once the padding is counted.
        hook = swap("a + b", "a - b")
        padding = "x" * (195 - len(str(Path.home())) // 2)
        text = f'{padding} {Path.home()}/secret/thing.cpp ADD IS WRONG'
        edit = swap('std::puts("ADD IS WRONG");\n    return 1;',
                    f'std::puts("{text}");\n    return 1;')
        project = Project("cut", [fault("cut", [hook, edit], reason="x+ .*ADD IS WRONG")])
        done = project.committed().run("--output", "build/result.txt")
        self.assertEqual(done.returncode, 0, done.stdout)
        self.assertIn("<home>", (project.root / "build/result.txt").read_text())

    def test_the_scope_line_names_what_a_subset_left_out_and_why(self):
        faults = [
            fault("one", [swap("a + b", "a - b")]),
            fault("two", [swap("kLimit = 3", "kLimit = 4")], reason="LIMIT IS WRONG"),
        ]
        project = Project("scope", faults).committed()
        done = project.run()
        self.assertIn("scope: all 2 faults\n", done.stdout)
        done = project.run("--only", "two", "--scope-note", "One is for another host.")
        self.assertIn(
            "scope: subset, 1 of 2 faults, leaving out one. One is for another host.\n", done.stdout
        )


SYMBOLIZER_NAMES = ("ASAN_SYMBOLIZER_PATH", "UBSAN_SYMBOLIZER_PATH", "TSAN_SYMBOLIZER_PATH")
PRINT_SYMBOLIZERS = (
    "import json, os; print('SYMBOLIZERS ' + json.dumps([os.environ.get(name) for name in "
    f"{SYMBOLIZER_NAMES!r}]))"
)
# A dsymutil that writes the bundle's DWARF file for the binary it is given.
DSYMUTIL = """#!{python} -I
import os, sys
dwarf = os.path.join(sys.argv[1] + ".dSYM", "Contents", "Resources", "DWARF")
os.makedirs(dwarf, exist_ok=True)
open(os.path.join(dwarf, os.path.basename(sys.argv[1])), "w").write("dwarf")
"""
MACH_O = b"\xcf\xfa\xed\xfe" + bytes(60)


def load_fault_injection(path=RUNNER):
    sys.dont_write_bytecode = True  # no scripts/__pycache__ in the tracked tree
    spec = importlib.util.spec_from_file_location("fault_injection_under_test", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Symbolizer(unittest.TestCase):
    """A fault's command gets the llvm-symbolizer beside the compiler that its preset's build tree
    in the copy names, unless the caller set the variable or there is none there."""

    def run_probe(self, name, with_symbolizer, caller=None, program=False):
        command = ["python3", "-I", "-c", PRINT_SYMBOLIZERS]
        command += ["{build}/bin/program"] if program else []
        probe = fault(
            "probe", [swap("a + b", "a - b")], preset="fakesym", targets=[],
            command=command, reason="NEVER PRINTED",
        )  # fmt: skip
        project = Project(name, [probe]).committed()
        toolchain = project.root / "build" / "toolchain" / "bin"
        toolchain.mkdir(parents=True)
        (toolchain / "clang++").write_text("")
        if with_symbolizer:
            (toolchain / "llvm-symbolizer").write_text("#!/bin/sh\n")
            (toolchain / "llvm-symbolizer").chmod(0o755)
        cache = project.root / "build" / "fault" / "copy" / "build" / "fakesym" / "CMakeCache.txt"
        cache.parent.mkdir(parents=True)
        cache.write_text(f"//The compiler\nCMAKE_CXX_COMPILER:FILEPATH={toolchain}/clang++\n")
        if program:
            (toolchain / "dsymutil").write_text(DSYMUTIL.format(python=sys.executable))
            (toolchain / "dsymutil").chmod(0o755)
            (cache.parent / "bin").mkdir()
            (cache.parent / "bin" / "program").write_bytes(MACH_O)
        environment = {k: v for k, v in os.environ.items() if k not in SYMBOLIZER_NAMES}
        environment.update(caller or {})
        done = subprocess.run(
            [sys.executable, "-I", "scripts/fault_injection.py"], cwd=project.root,
            env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )  # fmt: skip
        log = (project.root / "build/fault/logs/probe-baseline-run.txt").read_text()
        self.log, self.program = log, cache.parent / "bin" / "program"
        got = json.loads(log.split("SYMBOLIZERS ", 1)[1].splitlines()[0])
        return done, got, str(toolchain / "llvm-symbolizer")

    def test_a_command_gets_the_symbolizer_beside_its_build_trees_compiler(self):
        done, got, path = self.run_probe("symbolizer-found", True)
        self.assertEqual(got, [path] * 3, done.stdout)
        self.assertIn(
            "fakesym: symbolizer: <repo>/build/toolchain/bin/llvm-symbolizer, beside the compiler "
            "of build/fakesym\n",
            done.stdout,
        )

    def test_a_variable_the_caller_set_is_left_alone(self):
        caller = {"ASAN_SYMBOLIZER_PATH": "/caller/symbolizer"}
        done, got, path = self.run_probe("symbolizer-caller", True, caller)
        self.assertEqual(got, ["/caller/symbolizer", path, path], done.stdout)
        self.assertIn("ASAN_SYMBOLIZER_PATH as the caller set it\n", done.stdout)

    def test_with_no_symbolizer_there_the_environment_is_left_alone(self):
        done, got, _ = self.run_probe("symbolizer-none", False)
        self.assertEqual(got, [None] * 3, done.stdout)
        self.assertIn(
            "fakesym: symbolizer: no llvm-symbolizer beside <repo>/build/toolchain/bin/clang++, "
            "environment left alone\n",
            done.stdout,
        )

    def test_a_program_the_command_names_gets_a_dsym_bundle_on_macos_and_none_elsewhere(self):
        done, got, path = self.run_probe("symbolizer-dsym", True, program=True)
        self.assertEqual(got, [path] * 3, done.stdout)
        bundle = Path(f"{self.program}.dSYM")
        if platform.system() == "Darwin":
            dwarf = bundle / "Contents" / "Resources" / "DWARF" / "program"
            self.assertTrue(dwarf.is_file(), done.stdout)
            written = r"dSYM bundles written for \['\S*/bin/program'\], failed \[\]"
            self.assertRegex(self.log, "fault_injection: " + written)
        else:  # dSYM bundles are for macOS: elsewhere none is written and the log says nothing
            self.assertFalse(bundle.exists(), done.stdout)
            self.assertNotIn("dSYM bundles", self.log)

    def test_only_mach_o_programs_of_the_build_tree_get_a_bundle_and_only_until_it_is_current(self):
        module = load_fault_injection()
        root = SCRATCH / "dsym-unit"
        if root.exists():
            shutil.rmtree(root)
        toolchain = root / "toolchain" / "bin"
        toolchain.mkdir(parents=True)
        (toolchain / "clang++").write_text("")
        (toolchain / "dsymutil").write_text(DSYMUTIL.format(python=sys.executable))
        (toolchain / "dsymutil").chmod(0o755)
        build = root / "build" / "fuzz"
        (build / "bin").mkdir(parents=True)
        (build / "CMakeCache.txt").write_text(f"CMAKE_CXX_COMPILER:FILEPATH={toolchain}/clang++\n")
        inside, script, outside = build / "bin" / "target", build / "bin" / "script", root / "other"
        inside.write_bytes(MACH_O)
        script.write_text("#!/bin/sh\n")
        outside.write_bytes(MACH_O)
        command = [str(inside), str(script), str(outside), "-runs=1"]
        llvm = {"ASAN_SYMBOLIZER_PATH": str(toolchain / "llvm-symbolizer")}
        self.assertEqual(module.debug_info(command, build, llvm, "Darwin"), ([str(inside)], []))
        dwarf = build / "bin" / "target.dSYM" / "Contents" / "Resources" / "DWARF" / "target"
        self.assertTrue(dwarf.is_file())
        self.assertEqual(module.debug_info(command, build, llvm, "Darwin"), ([], []))
        self.assertFalse(Path(f"{outside}.dSYM").exists())
        self.assertFalse(Path(f"{script}.dSYM").exists())
        later = inside.stat().st_mtime + 5
        os.utime(inside, (later, later))
        self.assertEqual(module.debug_info(command, build, llvm, "Darwin"), ([str(inside)], []))
        os.utime(inside, (later + 5, later + 5))
        self.assertEqual(module.debug_info(command, build, llvm, "Linux"), ([], []))
        system = {"ASAN_SYMBOLIZER_PATH": "/usr/bin/atos"}
        self.assertEqual(module.debug_info(command, build, system, "Darwin"), ([], []))


SYSTEMS = ("Linux", "Darwin")


def other_than(system):
    return "Darwin" if system == "Linux" else "Linux"


class Systems(unittest.TestCase):
    """A fault marked for another system by its system field. Each test runs the project's runner
    in this process with a stand-in for this system passed to main, once as Linux and once as
    Darwin, so both directions are covered on any host. tiny_elsewhere is the target this build
    never has, as aadp_count_branches on macOS."""

    def run_as(self, system, project, *arguments):
        module = load_fault_injection(project.root / "scripts" / "fault_injection.py")
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            code = module.main(list(arguments), system=system)
        return code, output.getvalue()

    def test_a_fault_for_another_system_is_neither_built_nor_run(self):
        for system in SYSTEMS:
            other = other_than(system)
            with self.subTest(system=system):
                away = fault(
                    "away",
                    [swap("a + b", "a - b")],
                    targets=["tiny_check", "tiny_elsewhere"],
                    system=other,
                )
                project = Project(f"elsewhere-{system.lower()}", [away]).committed()
                code, output = self.run_as(system, project)
                self.assertEqual(
                    project.rows(output)["away"][2:],
                    ["-", "-", f"needs {other}: tiny_elsewhere not built on {system}",
                     "other-system"],
                    output,
                )  # fmt: skip
                self.assertEqual(code, 0, output)
                self.assertEqual(list((project.root / "build/fault/logs").glob("away-*")), [])

    def test_a_fault_marked_for_this_system_runs_as_any_other(self):
        for system in SYSTEMS:
            with self.subTest(system=system):
                here = fault("here", [swap("a + b", "a - b")], system=system)
                # With no mark, a target the build lacks is a baseline that fails, as ever.
                unmarked = fault("unmarked", [swap("a + b", "a - b")], targets=["tiny_elsewhere"])
                project = Project(f"here-{system.lower()}", [here, unmarked]).committed()
                code, output = self.run_as(system, project)
                rows = project.rows(output)
                self.assertEqual(rows["here"][2:], ["pass", "1", "ADD IS WRONG", "caught"], output)
                self.assertEqual(rows["unmarked"][5], "baseline-failed", output)
                self.assertIn("baseline build failed", rows["unmarked"][4])
                self.assertEqual(code, 1, output)

    def test_the_counts_never_merge(self):
        for system in SYSTEMS:
            other = other_than(system)
            with self.subTest(system=system):
                project = Project(
                    f"counts-{system.lower()}",
                    [
                        fault("real", [swap("a + b", "a - b")]),
                        fault(
                            "away",
                            [swap("a + b", "a - b")],
                            targets=["tiny_elsewhere"],
                            system=other,
                        ),
                        fault("same", [swap("a + b", "b + a")]),
                    ],
                ).committed()
                code, output = self.run_as(system, project)
                self.assertIn(
                    f"scope: all 3 faults; 1 marked for {other}, not run on {system}\n", output
                )
                self.assertIn(
                    "summary: caught=1 not-caught=1 not-applied=0 baseline-failed=0 "
                    "false-system-mark=0 other-system=1\n",
                    output,
                )
                self.assertEqual(code, 1, output)
                code, output = self.run_as(system, project, "--only", "real,away")
                self.assertIn(
                    f"scope: subset, 2 of 3 faults, leaving out same; 1 marked for {other}, "
                    f"not run on {system}\n",
                    output,
                )
                self.assertIn(
                    "summary: caught=1 not-caught=0 not-applied=0 baseline-failed=0 "
                    "false-system-mark=0 other-system=1\n",
                    output,
                )
                self.assertEqual(code, 0, output)

    def test_the_mark_is_checked_against_the_build_not_trusted(self):
        for system in SYSTEMS:
            other = other_than(system)
            with self.subTest(system=system):
                project = Project(
                    f"mark-{system.lower()}",
                    [
                        fault("built", [swap("a + b", "a - b")], system=other),
                        # all is in no codemodel, but every build has it.
                        fault("all", [swap("a + b", "a - b")], targets=["all"], system=other),
                        fault(
                            "no-target", [swap("a + b", "a - b")], system=other, **script("exit 0")
                        ),
                    ],
                ).committed()
                code, output = self.run_as(system, project)
                rows = project.rows(output)
                reason = f"marked for {other}, but no target of it is missing on {system}"
                for name in ("built", "all", "no-target"):
                    self.assertEqual(
                        rows[name][2:], ["-", "-", reason, "false-system-mark"], output
                    )
                self.assertIn("false-system-mark=3 other-system=0\n", output)
                self.assertEqual(code, 1, output)

    def test_a_system_must_be_linux_or_darwin(self):
        for value in ("Windows", "", "linux", None, ["Linux"]):
            with self.subTest(value=value):
                entry = fault("real", [swap("a + b", "a - b")], system=value)
                done = Project("system-value", [entry]).committed().run("--list")
                self.assertEqual(done.returncode, 2, done.stdout)
                self.assertIn("real: system must be one of Linux, Darwin", done.stdout)
        for value in SYSTEMS:
            entry = fault("real", [swap("a + b", "a - b")], system=value)
            done = Project("system-value", [entry]).committed().run("--list")
            self.assertEqual(done.returncode, 0, done.stdout)

    def test_the_static_check_judges_the_edits_of_every_system(self):
        project = Project(
            "system-static",
            [
                fault("linux", [swap("a * b", "a - b")], system="Linux"),
                fault("darwin", [swap("a * b", "a - b")], system="Darwin"),
                fault("fine", [swap("a + b", "a - b")], system=other_than(platform.system())),
            ],
        ).committed()
        done = project.run("--static")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("static: 3 faults, 3 edits: applies=1 not-applied=2 unjudged=0", done.stdout)


class CheckScript(unittest.TestCase):
    def test_the_fault_steps_line_gives_the_faults_for_another_system_apart(self):
        away = fault(
            "away",
            [swap("a + b", "a - b")],
            targets=["tiny_elsewhere"],
            system=other_than(platform.system()),
        )
        project = Project("check-line", [fault("real", [swap("a + b", "a - b")]), away])
        shutil.copy(REPO / "scripts" / "check.sh", project.root / "scripts" / "check.sh")
        project.commit()
        done = subprocess.run(
            ["bash", "scripts/check.sh", "--only", "fault-injection"], cwd=project.root,
            env=dict(os.environ, AADP_JOBS="2"), stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True,
        )  # fmt: skip
        self.assertEqual(done.returncode, 3, done.stdout)
        self.assertRegex(
            done.stdout,
            r"(?m)^PASS  fault-injection +\d+s  build/logs/check/check-fault-injection\.log  "
            r"caught=1 not-caught=0 not-applied=0 baseline-failed=0 false-system-mark=0 "
            r"other-system=1$",
        )

    def commit_ids_step(self, name, map_text, *arguments):
        """check.sh --only commit-ids, in a tree with no .git that holds the step's scripts and
        the given map."""
        root = SCRATCH / name
        if root.exists():
            shutil.rmtree(root)
        (root / "scripts").mkdir(parents=True)
        (root / "tests" / "bench").mkdir(parents=True)
        for script in ("check.sh", "check_commit_ids.py", "git_environment.py"):
            shutil.copy(REPO / "scripts" / script, root / "scripts" / script)
        shutil.copy(REPO / "tests" / "bench" / "failing_commits_command_test.py",
                    root / "tests" / "bench" / "failing_commits_command_test.py")
        (root / "scripts" / "commit_ids.csv").write_text(map_text)
        return subprocess.run(
            ["bash", "scripts/check.sh", "--only", "commit-ids", *arguments], cwd=root,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )  # fmt: skip

    def test_the_commit_ids_step_fails_on_a_malformed_map_whatever_is_allowed(self):
        rows = "".join(f"{c * 7},{c * 40},{c * 40}\n" for c in "ba")  # out of order by cited_id
        done = self.commit_ids_step("check-commit-ids-malformed", "cited_id,commit,tree\n" + rows,
                                    "--allow-skip-step", "commit-ids")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertRegex(done.stdout,
                         r"(?m)^FAIL  commit-ids +\d+s  \S+check-commit-ids\.log  exit 1:")

    def test_the_commit_ids_step_could_not_run_without_history_and_only_then(self):
        allowed = self.commit_ids_step("check-commit-ids-no-history", "cited_id,commit,tree\n",
                                       "--allow-skip-step", "commit-ids")
        self.assertEqual(allowed.returncode, 3, allowed.stdout)
        self.assertRegex(allowed.stdout, r"(?m)^SKIP  commit-ids .*could not run, allowed by "
                                         r"--allow-skip-step$")
        required = self.commit_ids_step("check-commit-ids-no-history", "cited_id,commit,tree\n")
        self.assertEqual(required.returncode, 1, required.stdout)
        self.assertRegex(required.stdout, r"(?m)^FAIL  commit-ids .*required step could not run$")


if __name__ == "__main__":
    SCRATCH.mkdir(parents=True, exist_ok=True)
    unittest.main()
