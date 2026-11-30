#!/usr/bin/env bash
# Checks of tools/count_branches (Linux only): its usage refusals, that it passes the wrapped
# binary's arguments and exit status through, that its section follows the binary's output
# unchanged with counts that can be true, and that scripts/run_bench.sh stamps a wrapped run
# with the section kept, against a stand-in measure.sh.
#   count_branches_test.sh <aadp_count_branches> <aadp_harness_selftest> <scratch dir>
# Where perf_event_open is refused (a CI runner's kernel setting), the counting checks cannot run:
# it prints a line starting "SKIP " and exits 0, which scripts/run_tests.py counts as skipped.
set -uo pipefail
helper=$(dirname -- "${BASH_SOURCE[0]}")/../../scripts/git_environment.sh
if ! . "$helper"; then
  printf 'count_branches_test: cannot clear git location variables: %s\n' "$helper" >&2
  exit 2
fi

# Absolute, since run_bench.sh runs its command from the source root.
mkdir -p -- "$3"
wrapper=$(realpath -- "$1")
selftest=$(realpath -- "$2")
scratch=$(realpath -- "$3")
fast=(--batches=100 --repetitions=2 --warmup-ms=1 --gb-warmup-s=0.001)
failures=0

check() {
  local what=$1
  shift
  if "$@"; then
    echo "ok: $what"
  else
    echo "FAILED: $what"
    failures=$((failures + 1))
  fi
}

mkdir -p "$scratch"
find "$scratch" -mindepth 1 -delete

"$wrapper" >/dev/null 2>&1
check "no --count-wrap is a usage error" test $? -eq 64
"$wrapper" --count-wrap="$selftest" --count-events=cycles,nonsense >/dev/null 2>&1
check "an unknown event is a usage error" test $? -eq 64
"$wrapper" --count-wrap="$selftest" --count-events=branches,branches >/dev/null 2>&1
check "an event named twice is a usage error" test $? -eq 64
"$wrapper" --count-wrap="$selftest" --count-bogus=1 >/dev/null 2>&1
check "an unknown --count- flag is a usage error" test $? -eq 64
"$wrapper" --count-wrap="$scratch/absent" >/dev/null 2>&1
check "a binary that cannot be read is a usage error" test $? -eq 64

out=$scratch/wrapped.txt
"$wrapper" --count-wrap="$selftest" "${fast[@]}" >"$out" 2>"$scratch/wrapped.err"
status=$?
if ((status == 3)) && grep -q '^aadp_count_branches: perf_event_open' "$scratch/wrapped.err"; then
  echo "SKIP count_branches_test: counters unavailable here: $(head -1 "$scratch/wrapped.err")"
  ((failures == 0)) || exit 1
  exit 0
fi
check "a wrapped run exits 0" test "$status" -eq 0
check "the binary's output comes first, unchanged in form" \
  test "$(head -1 "$out")" = "aadp-results 1"
check "the binary's own sections are all there" grep -q '^@section histogram_harness_selftest$' "$out"
check "the counters section is the last section" \
  test "$(grep '^@section ' "$out" | tail -1)" = "@section branch_counters"
section() { sed -n '/^@section branch_counters$/,$p' "$out"; }
value() { section | awk -v e="$1" '$1 == "event" && $2 == e { print $3 }'; }
section_has() { section | grep -qxF -- "$1"; }
check "it names the wrapped binary" section_has "wrapped $(basename "$selftest")"
check "it gives the wrapped binary's sha256" \
  section_has "wrapped_sha256 $(sha256sum "$selftest" | cut -d' ' -f1)"
check "it gives its own commit" bash -c "sed -n '/^@section branch_counters$/,\$p' '$out' | grep -q '^tool_commit '"
check "the default events are instructions, branches and branch misses, nothing else" \
  test "$(section | awk '$1 == "event" { printf "%s,", $2 }')" = "instructions,branches,branch-misses,"
instructions=$(value instructions)
branches=$(value branches)
misses=$(value branch-misses)
check "the counts are numbers" bash -c "[[ '$instructions$branches$misses' =~ ^[0-9]+$ ]]"
check "a run of 200 timed calls retires over a million instructions" \
  test "${instructions:-0}" -gt 1000000
check "branches are fewer than instructions and more than none" \
  bash -c "(( ${branches:-0} > 0 && ${branches:-0} < ${instructions:-0} ))"
check "misses are fewer than branches" bash -c "(( ${misses:-0} < ${branches:-0} ))"
check "nothing was multiplexed" section_has "multiplexed no"
check "each event ran for all the time it was enabled" bash -c \
  "sed -n '/^@section branch_counters\$/,\$p' '$out' | awk '\$1 == \"event\" { if (\$5 != \$4 || \$5 == 0) bad = 1 } END { exit bad }'"

# The counts follow the child's work, not the wrapper's: a loop of fixed length, not the harness,
# whose warm-up is set by time and so moves its own counts from run to run.
loop_instructions() {
  "$wrapper" --count-wrap="$(command -v bash)" -c "i=0; while ((i < $1)); do ((i++)); done" \
    >"$scratch/loop.txt" 2>/dev/null
  awk '$1 == "event" && $2 == "instructions" { print $3 }' "$scratch/loop.txt"
}
short=$(loop_instructions 1000)
long=$(loop_instructions 300000)
check "three hundred times the loop retires over ten times the instructions" \
  bash -c "(( ${short:-0} > 0 && ${long:-0} > 10 * ${short:-0} ))"

"$wrapper" --count-wrap="$selftest" --count-events=cycles "${fast[@]}" >"$scratch/cycles.txt" 2>/dev/null
check "--count-events picks the events" \
  test "$(awk '$1 == "event" { printf "%s,", $2 }' "$scratch/cycles.txt")" = "cycles,"

"$wrapper" --count-wrap="$selftest" --no-such-flag >"$scratch/bad.txt" 2>/dev/null
bad=$?
check "the binary's own failure is passed through" test "$bad" -ne 0 -a "$bad" -ne 3
check "a failed run gets no counters section" bash -c "! grep -q '^@section branch_counters' '$scratch/bad.txt'"

# Stopping the wrapper stops the binary: measure.sh stops the command it started with SIGTERM.
# The wrapped command says its pid on stderr (a fifo, so nothing here waits on a clock) and then
# blocks, following an empty file with its stdout away from the wrapper's pipe (tail -f ends on
# a broken stdout). SIGTERM is passed on; after a SIGKILL of the wrapper, the binary's
# parent-death signal ends it.
started() {
  local fifo=$scratch/started.fifo line
  rm -f -- "$fifo"
  mkfifo -- "$fifo"
  : >"$scratch/blocker"
  "$wrapper" --count-wrap="$(command -v bash)" \
    -c 'echo kept; echo "started $$" >&2; exec tail -f "$1" >/dev/null' blocked "$scratch/blocker" \
    >"$scratch/blocked.txt" 2>"$fifo" &
  wrapper_pid=$!
  if read -r -t 20 line <"$fifo"; then child_pid=${line#started }; else child_pid=; fi
}
started
kill -TERM "$wrapper_pid"
wait "$wrapper_pid"
check "SIGTERM to the wrapper ends it with the binary's 128 + 15" test $? -eq 143
check "SIGTERM to the wrapper ends the binary" bash -c "[[ -n '$child_pid' ]] && ! kill -0 '$child_pid' 2>/dev/null"
check "after SIGTERM the wrapper still writes the binary's output" test "$(cat "$scratch/blocked.txt")" = kept
[[ -z $child_pid ]] || kill -KILL "$child_pid" 2>/dev/null
started
kill -KILL "$wrapper_pid"
wait "$wrapper_pid" 2>/dev/null
check "a SIGKILL of the wrapper still ends the binary" bash -c "[[ -n '$child_pid' ]] && timeout 20 tail --pid='$child_pid' -f /dev/null"
[[ -z $child_pid ]] || kill -KILL "$child_pid" 2>/dev/null

# Through run_bench.sh and the stamp, as a registered run uses it: the stamped file keeps the
# section. A stand-in measure.sh, so nothing waits on the host's lock.
printf '%s\n' '#!/usr/bin/env bash' \
  'echo "measure.sh: start load1=0.25 at=$(date -u +%FT%TZ)" >&2' '"$@"' 'rc=$?' \
  'echo "measure.sh: end load1=0.30 exit=$rc at=$(date -u +%FT%TZ)" >&2' 'exit "$rc"' \
  >"$scratch/measure_ok.sh"
chmod +x "$scratch/measure_ok.sh"
mkdir -p "$scratch/source" "$scratch/results"
printf '0123456789abcdef0123456789abcdef01234567\n' >"$scratch/source/COMMIT"
stamped=$(AADP_RESULTS_DIR=$scratch/results AADP_SOURCE_ROOT=$scratch/source \
  AADP_NOT_REPORTABLE="test of the counter wrapper" AADP_MEASURE=$scratch/measure_ok.sh \
  scripts/run_bench.sh "$wrapper" count-branches-script --count-wrap="$selftest" "${fast[@]}" \
  2>"$scratch/script.err")
check "run_bench.sh stamps a wrapped run" test -f "$stamped"
check "the stamped file keeps the counters section" \
  grep -q '^@section branch_counters$' "${stamped:-$scratch/none}"
check "the stamped file's commit is the source root's" \
  grep -qx 'commit: 0123456789abcdef0123456789abcdef01234567' "${stamped:-$scratch/none}"

if ((failures > 0)); then
  echo "count_branches_test: $failures FAILED"
  exit 1
fi
echo "count_branches_test: all passed"
