#!/usr/bin/env bash
# Runs every local check, one after another, and says what happened to each.
#
#   scripts/check.sh [--only <step,...>] [--allow-skip-step <step,...>]
#                    [--allow-skipped-tests <regex>]
#   scripts/check.sh --fast
#   scripts/check.sh --list
#
# Every step runs, whatever happened to the ones before it. Each prints one PASS, FAIL or SKIP
# line and writes build/logs/check/check-<step>.log. Steps run strictly in sequence, so only
# one sanitizer build or tidy run exists at a time.
#
# The second step, fault-edits, checks with no build that every fault in faults/manifest.json still
# applies to the tree on disk: each edit's file is there and each find text matches exactly once,
# so a fault that a code change left stale fails in seconds, by name, and not hours later. The
# third, fault-count, fails unless README.md's sentence of fault counts states the manifest's
# total and its count of each kind. The docs tool writes that sentence from the manifest
# (aadp_results_table --docs . --write), so a fault added without the README written again fails
# here.
#
# The last step, fault-injection, runs every fault in faults/manifest.json against the committed
# HEAD, in a copy under build/fault, so uncommitted edits have no effect on it. Faults that test
# this script run it in that copy with --only, so the step never runs itself. A fault marked for
# another system (its system field) whose target the build here lacks is not run: the runner
# reports it as other-system, never as caught, and the step's PASS or FAIL line ends with the
# runner's summary, so the faults caught here and those for another system are two numbers.
#
# A required step that could not run, because a tool or file is missing, is a FAIL. So is any
# test that ctest did not run. Two named flags relax that, and whatever they allow is printed
# and counted in the total:
#   --allow-skip-step <step,...>    these steps may report SKIP when they cannot run
#   --allow-skipped-tests <regex>   skipped tests with a matching name do not fail their step
#
# --only is for development. It runs the named steps and always exits non-zero, so a partial
# run can never read as a pass.
#
# --fast is the everyday check, about two minutes from a clean build, and what CI's fast-check job
# runs. Its steps are FAST_STEPS below: the static checks, the whole release build, the generated
# docs, and every release test but the slow ones and those that need the market data, a Metal
# device or a known host (FAST_LEAVE_OUT_*, printed on every run). It needs neither data/ nor,
# once the tools and dependencies are fetched, the network. Without data/ it still scans the
# tree, but for raw rows of the data. No test may skip, every step runs, the last lines name what
# failed, and it exits 0 only if every step passed. It takes no other flag, and it does not
# replace the full run. Where the environment names no compiler or has no Ninja, it uses those
# that scripts/fetch_tools.sh --llvm --ninja put in build/tools.
#
# Environment:
#   AADP_JOBS          build, test and tidy jobs, default 6. More than 6 is refused.
#   AADP_FUZZ_SECONDS  seconds per fuzz target, default 60.
#   CC, CXX, SDKROOT, PATH  the toolchain. This script sets none of them, but for --fast above.
#
# Exit codes: 0 every step passed, 1 a step failed, 2 usage error, 3 partial run with no failure.
#
# Runs on the bash 3.2 that macOS ships.
set -uo pipefail

readonly MAX_JOBS=6
readonly COULD_NOT_RUN=77
readonly ALL_STEPS='nice fault-edits fault-count format tidy repo-scan commit-ids release debug
  asan-ubsan tsan fuzz measured-plan results-docs data-verify actionlint fault-injection'

# --fast. fast-build and fast-tests are its own; the others are the full run's.
readonly FAST_STEPS='nice fault-edits fault-count format repo-scan actionlint fast-build
  results-docs fast-tests'
# The tests it leaves out, all of which the full run has. By label, those on the captured data. By
# name: one more that reads the data; those that need a Metal device, a known host or its
# counters; and those that take 10 s or more.
readonly FAST_LEAVE_OUT_LABEL='^realdata$'
readonly FAST_LEAVE_OUT_DATA='^Run2Fingerprint\.'
readonly FAST_LEAVE_OUT_HOST='^Gpu\.|^PerfCounters\.EachRegion|^aadp_count_branches_script$|^aadp_run_bench_(report_)?script$'
readonly FAST_LEAVE_OUT_SLOW='^aadp_oracle_plan_measured$|^data_run_tests_script$|^data_fault_injection_script$|^SecondOrderOracle\.Gamma|^QuoteSensitivity(Failed)?CheckReport\.|^QuoteSensitivityReportTool\.ShortCheck|^SviRows\.Surface'
readonly FAST_LEAVE_OUT="$FAST_LEAVE_OUT_DATA|$FAST_LEAVE_OUT_HOST|$FAST_LEAVE_OUT_SLOW"
# The acceptance tests, by name. --fast fails if one of them does not run, or if tests/acceptance/
# holds others.
readonly FAST_MUST_RUN='AcceptanceGreeks.TheTapeAgreesWithBumpedPricesOnTheSamePaths
  AcceptanceGreeks.TheTapeAgreesWithTheClosedForms
  AcceptancePrices.AgreeWithClosedFormsAndNumericalIntegration
  AcceptancePrices.LocalVolatilityGivesTheSmileBack
  AcceptanceQuotes.SensitivitiesAgreeWithBumpingAQuoteAndCalibratingAgain
  AcceptanceSameBits.ForEveryThreadCountAndSimdWidth'

usage() {
  printf 'usage: check.sh [--only <step,...>] [--allow-skip-step <step,...>]\n' >&2
  printf '                [--allow-skipped-tests <regex>] | --fast | --list\n' >&2
  exit 2
}

repo_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
cd -- "$repo_root" || exit 2

is_step() {
  local step
  for step in $ALL_STEPS; do
    [[ $step == "$1" ]] && return 0
  done
  return 1
}

# Prints the comma list one per line, after checking each name.
split_steps() {
  local item
  [[ -n $1 ]] || usage
  for item in ${1//,/ }; do
    if ! is_step "$item"; then
      printf 'check: unknown step %s. Steps: %s\n' "$item" "$(printf '%s ' $ALL_STEPS)" >&2
      return 1
    fi
    printf '%s\n' "$item"
  done
}

only=
allow_steps=
allow_tests=
partial=0
fast=0
if (($# == 1)) && [[ $1 == --fast ]]; then
  fast=1
  shift
fi
while (($# > 0)); do
  case $1 in
    --only)
      (($# >= 2)) || usage
      only=$(split_steps "$2") || exit 2
      partial=1
      shift 2
      ;;
    --allow-skip-step)
      (($# >= 2)) || usage
      allow_steps=$(split_steps "$2") || exit 2
      shift 2
      ;;
    --allow-skipped-tests)
      (($# >= 2)) || usage
      [[ -n $2 ]] || usage
      allow_tests=$2
      shift 2
      ;;
    --list)
      printf '%s\n' $ALL_STEPS
      exit 0
      ;;
    *) usage ;;
  esac
done

jobs=${AADP_JOBS:-6}
if [[ ! $jobs =~ ^[1-9][0-9]*$ ]] || ((jobs > MAX_JOBS)); then
  printf 'check: AADP_JOBS must be a whole number from 1 to %d, not %s\n' "$MAX_JOBS" "$jobs" >&2
  exit 2
fi
fuzz_seconds=${AADP_FUZZ_SECONDS:-60}
if [[ ! $fuzz_seconds =~ ^[1-9][0-9]*$ ]]; then
  printf 'check: AADP_FUZZ_SECONDS must be a positive whole number, not %s\n' "$fuzz_seconds" >&2
  exit 2
fi

log_dir=build/logs/check
mkdir -p -- "$log_dir" || exit 2

# A tool's exit 2 means it could not run. The caller of a step tells that from a failure.
tool() {
  "$@"
  local code=$?
  if ((code == 2)); then
    return "$COULD_NOT_RUN"
  fi
  return "$code"
}

# --fast's fallbacks for a machine with no toolchain in its environment.
use_fetched_tools() {
  local llvm=$repo_root/build/tools/llvm/bin
  if [[ -z ${CC:-} && -z ${CXX:-} && -x $llvm/clang++ ]]; then
    export CC=$llvm/clang CXX=$llvm/clang++
  fi
  if [[ -z ${CLANG_FORMAT:-} && -x $llvm/clang-format ]]; then
    export CLANG_FORMAT=$llvm/clang-format
  fi
  if ! command -v ninja >/dev/null 2>&1; then
    export PATH=$PATH:$repo_root/build/tools
  fi
  if ! command -v ninja >/dev/null 2>&1 || ! command -v "${CLANG_FORMAT:-clang-format}" >/dev/null 2>&1; then
    printf 'check: Ninja or clang-format is missing: run scripts/fetch_tools.sh --llvm --ninja\n'
  fi
}

# One --fast at a time in a clone, since two would build in the same tree. The verdict is this
# process's own count of failed steps and its own test results file, so no other run can change it.
take_fast_lock() {
  local holder told=0
  until (set -o noclobber && printf '%s\n' "$$" >"$fast_lock") 2>/dev/null; do
    holder=$(cat -- "$fast_lock" 2>/dev/null)
    if [[ -n $holder ]] && ! kill -0 "$holder" 2>/dev/null; then
      rm -f -- "$fast_lock"
      continue
    fi
    ((told != 0)) || printf 'check: waiting for the --fast run of process %s\n' "$holder"
    told=1
    sleep 1
  done
  trap 'rm -f -- "$fast_lock"' EXIT
}

step_fast_build() {
  command -v cmake >/dev/null 2>&1 || return "$COULD_NOT_RUN"
  # CMake remembers options given by hand. An area switched off would take its tests with it.
  cmake --preset release -U 'AADP_AREA_*' -U 'AADP_BUILD_*' -U AADP_SIMD_TARGET \
    -U 'AAD_PRICER_*' || return 1
  cmake --build --preset release --parallel "$jobs"
}

# The verdict is run_tests.py's, as for every other test step, so a skipped test fails.
step_fast_tests() {
  local junit=$repo_root/$log_dir/check-fast-tests-junit-$$.xml code=0 name written
  ctest --test-dir build/release --label-exclude "$FAST_LEAVE_OUT_LABEL" \
    --exclude-regex "$FAST_LEAVE_OUT" --no-tests=error --output-on-failure --parallel "$jobs" \
    --output-junit "$junit" --test-output-size-passed 10000000 || code=1
  python3 -I scripts/run_tests.py verdict "$junit" || code=1
  for name in $FAST_MUST_RUN; do
    if ! grep -F "<testcase name=\"$name\"" -- "$junit" | grep -qE 'status="(run|fail)"'; then
      printf 'run_tests: failed: %s did not run\n' "$name"
      code=1
    fi
  done
  written=$(cat tests/acceptance/*.cpp | tr -d ' \n' | grep -oE 'TEST[_FP]*\([^)]*\)' |
    sed -E 's/^[^(]*\((.*),(.*)\)$/\1.\2/' | sort)
  if [[ $written != "$(printf '%s\n' $FAST_MUST_RUN | sort)" ]]; then
    printf 'tests/acceptance/ and FAST_MUST_RUN in scripts/check.sh name different tests\n'
    code=1
  fi
  rm -f -- "$junit"
  return "$code"
}

step_nice() {
  local level
  level=$(ps -o ni= -p $$) || return "$COULD_NOT_RUN"
  level=${level//[[:space:]]/}
  if [[ -z $level ]]; then
    printf 'cannot read the nice level\n'
    return "$COULD_NOT_RUN"
  fi
  if [[ $level != 0 ]]; then
    printf 'nice level is %s and must be 0: the stamp tool refuses anything else, and tests of it\n' \
      "$level"
    printf 'fail. A bare & in zsh does this through BG_NICE. Run check.sh in the foreground.\n'
    return 1
  fi
  printf 'nice level 0\n'
}

step_preset() {
  local preset=$1 allow=()
  if [[ -n $allow_tests ]]; then
    allow=(--allow-skipped "$allow_tests")
  fi
  command -v cmake >/dev/null 2>&1 || return "$COULD_NOT_RUN"
  cmake --preset "$preset" || return 1
  cmake --build --preset "$preset" --parallel "$jobs" || return 1
  tool python3 -I scripts/run_tests.py ctest "$preset" --jobs "$jobs" \
    --junit "$log_dir/check-$preset-junit.xml" ${allow[@]+"${allow[@]}"}
}

step_fuzz() {
  command -v cmake >/dev/null 2>&1 || return "$COULD_NOT_RUN"
  cmake --preset fuzz || return 1
  cmake --build --preset fuzz --parallel "$jobs" || return 1
  tool python3 -I scripts/run_tests.py fuzz --seconds "$fuzz_seconds"
}

# The map of commit ids, scripts/commit_ids.csv. Its check mode needs no history; its history
# mode and the command docs/FAILING_COMMITS.md gives its reader need this checkout's history, and
# where there is none (an export, a shallow clone) they say so and exit 77, so the step could not
# run. Only exit 77 means that: any other exit but 0 (1, or 2 for a map not of its form) from any
# of the three fails the step, and no --allow-skip-step turns it into a skip.
step_commit_ids() {
  local codes=() code
  python3 -I scripts/check_commit_ids.py check
  codes+=($?)
  python3 -I scripts/check_commit_ids.py history
  codes+=($?)
  python3 -I tests/bench/failing_commits_command_test.py .
  codes+=($?)
  for code in "${codes[@]}"; do
    ((code == 0 || code == COULD_NOT_RUN)) || return 1
  done
  for code in "${codes[@]}"; do
    ((code == 0)) || return "$COULD_NOT_RUN"
  done
}

# The committed rows must come back byte for byte. aadp_thread_invariance_test shows that the
# thread count changes no bit of a result, so this can honour the job cap.
step_measured_plan() {
  local output=$log_dir/check-measured-plan-output.txt
  command -v cmake >/dev/null 2>&1 || return "$COULD_NOT_RUN"
  rm -f -- "$output"
  cmake --preset release || return 1
  cmake --build --preset release --parallel "$jobs" --target aadp_run_oracles || return 1
  build/release/bin/aadp_run_oracles run --plan references/comparison_plan.csv \
    --references references/oracle_values.csv --threads "$jobs" >"$output" || return 1
  tool python3 -I scripts/compare_measured.py "$output" references/measured_results.csv
}

# README.md's headline block and RESULTS.md must be what aadp_results_table generates from the
# committed results files today, byte for byte, so neither can be edited by hand or go stale.
step_results_docs() {
  command -v cmake >/dev/null 2>&1 || return "$COULD_NOT_RUN"
  cmake --preset release || return 1
  cmake --build --preset release --parallel "$jobs" --target aadp_results_table || return 1
  build/release/bin/aadp_results_table --docs . --check
}

step_data_verify() {
  scripts/fetch_data.sh --verify
  local code=$?
  if ((code == 4)); then
    return "$COULD_NOT_RUN"
  fi
  return "$code"
}

step_actionlint() {
  scripts/fetch_tools.sh || return "$COULD_NOT_RUN"
  build/tools/actionlint -no-color -shellcheck build/tools/shellcheck .github/workflows/ci.yml
  local code=$?
  if ((code == 0)); then
    printf 'actionlint: no findings\n'
  fi
  return "$code"
}

step_fault_injection() {
  local output=$log_dir/check-fault-injection-results.txt
  rm -f -- "$output"
  tool python3 -I scripts/fault_injection.py --jobs "$jobs" --output "$output"
}

run_body() {
  if ((fast != 0)); then
    case $1 in
      fault-edits)
        tool python3 -I scripts/fault_injection.py --static --allow-missing-data
        return
        ;;
      repo-scan)
        tool python3 -I scripts/scan_repo.py --allow-missing-data
        return
        ;;
    esac
  fi
  case $1 in
    nice) step_nice ;;
    fault-edits) tool python3 -I scripts/fault_injection.py --static ;;
    fault-count) tool python3 -I scripts/check_fault_counts.py ;;
    format) tool scripts/check_format.sh ;;
    tidy) tool scripts/run_clang_tidy.sh --jobs "$jobs" release fuzz ;;
    repo-scan) tool python3 -I scripts/scan_repo.py ;;
    commit-ids) step_commit_ids ;;
    release | debug | asan-ubsan | tsan) step_preset "$1" ;;
    fuzz) step_fuzz ;;
    measured-plan) step_measured_plan ;;
    results-docs) step_results_docs ;;
    data-verify) step_data_verify ;;
    actionlint) step_actionlint ;;
    fault-injection) step_fault_injection ;;
    fast-build) step_fast_build ;;
    fast-tests) step_fast_tests ;;
    *)
      printf 'no body for step %s\n' "$1"
      return 1
      ;;
  esac
}

listed() {
  printf '%s\n' "$2" | grep -qxF -- "$1"
}

report() {
  printf '%-4s  %-15s %5ss  %s\n' "$1" "$2" "$3" "$4" | tee -a "$summary"
}

fast_lock=$log_dir/fast.lock
((fast == 0)) || take_fast_lock
summary=$log_dir/check-summary.txt
: >"$summary" || exit 2

printf 'check: jobs=%s fuzz_seconds=%s\n' "$jobs" "$fuzz_seconds" | tee -a "$summary"
if [[ -n $allow_steps ]]; then
  printf 'check: FLAG --allow-skip-step: %s\n' "$(printf '%s ' $allow_steps)" | tee -a "$summary"
fi
if [[ -n $allow_tests ]]; then
  printf 'check: FLAG --allow-skipped-tests: %s\n' "$allow_tests" | tee -a "$summary"
fi
if ((partial != 0)); then
  printf 'check: PARTIAL RUN: --only %s\n' "$(printf '%s ' $only)" | tee -a "$summary"
fi

steps=$ALL_STEPS
if ((fast != 0)); then
  steps=$FAST_STEPS
  use_fetched_tools
  printf 'check: FAST: not the full run. Tests left out: label %s, name %s\n' \
    "$FAST_LEAVE_OUT_LABEL" "$FAST_LEAVE_OUT" | tee -a "$summary"
fi

passed=0
failed=0
failed_steps=
skipped_steps=0
skipped_tests=0
total=0
for step in $steps; do
  total=$((total + 1))
  log=$log_dir/check-$step.log
  if ((partial != 0)) && ! listed "$step" "$only"; then
    skipped_steps=$((skipped_steps + 1))
    report SKIP "$step" 0 'not selected by --only'
    continue
  fi

  started=$SECONDS
  (run_body "$step") >"$log" 2>&1
  code=$?
  elapsed=$((SECONDS - started))

  # The counts line from run_tests.py, for steps that ran ctest.
  counts=$(grep -E '^run_tests: [a-z0-9-]+ total=[0-9]+ passed=' -- "$log" | tail -n 1)
  note=$log
  if [[ -n $counts ]]; then
    note="$log  ${counts#run_tests: }"
    step_skips=${counts##* skipped=}
    step_skips=${step_skips%% *}
    skipped_tests=$((skipped_tests + step_skips))
  fi
  # The fault runner's counts, caught apart from other-system.
  faults=$(grep -E '^summary: caught=[0-9]+ ' -- "$log" | tail -n 1)
  if [[ $step == fault-injection && -n $faults ]]; then
    note="$note  ${faults#summary: }"
  fi

  if ((code == 0)); then
    passed=$((passed + 1))
    report PASS "$step" "$elapsed" "$note"
  elif ((code == COULD_NOT_RUN)) && listed "$step" "$allow_steps"; then
    skipped_steps=$((skipped_steps + 1))
    report SKIP "$step" "$elapsed" "$note  could not run, allowed by --allow-skip-step"
  elif ((code == COULD_NOT_RUN)); then
    failed=$((failed + 1))
    failed_steps="$failed_steps $step"
    report FAIL "$step" "$elapsed" "$note  required step could not run"
  else
    failed=$((failed + 1))
    failed_steps="$failed_steps $step"
    last_line=$(grep -v '^[[:space:]]*$' -- "$log" | tail -n 1)
    report FAIL "$step" "$elapsed" "$log  exit $code: $last_line"
  fi
done

printf 'check: %d steps: %d passed, %d failed, %d skipped. Total skipped: %d (%d steps, %d tests)\n' \
  "$total" "$passed" "$failed" "$skipped_steps" "$((skipped_steps + skipped_tests))" \
  "$skipped_steps" "$skipped_tests" | tee -a "$summary"

# What failed, by step, and the tests of a failed test step.
if ((fast != 0)); then
  for step in $failed_steps; do
    printf 'check: failed: %s, see %s\n' "$step" "$log_dir/check-$step.log"
    grep -E '^run_tests: (failed|skipped, not allowed): ' -- "$log_dir/check-$step.log" |
      sed 's/^run_tests: /check:   /'
  done | tee -a "$summary"
fi

if ((failed != 0)); then
  printf 'check: FAIL\n' | tee -a "$summary"
  exit 1
fi
if ((partial != 0)); then
  printf 'check: PARTIAL, NOT A PASS: only part of the checks ran\n' | tee -a "$summary"
  exit 3
fi
if ((skipped_steps != 0 || skipped_tests != 0)); then
  printf 'check: PASS, with the skips above allowed by the flags above\n' | tee -a "$summary"
  exit 0
fi
printf 'check: PASS\n' | tee -a "$summary"
