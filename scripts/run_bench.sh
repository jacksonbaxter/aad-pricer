#!/usr/bin/env bash
# Runs one benchmark binary or report emitter through measure.sh and stamps the output into a
# results file.
#
#   scripts/run_bench.sh <binary> <name> [args...]
#
# A report emitter, such as aadp_svi_fit --report, writes a report file (src/results/report.hpp)
# with the same run header as a benchmark binary and takes the same run flags, read by the same
# code (src/results/run_header.hpp), so it runs here unchanged and the stamp applies the same rules.
#
# The measuring wrapper is the program $AADP_MEASURE names, and nothing else is looked for: a
# wrapper, measure.sh by name, that runs the command it is given with the machine to itself
# (it takes an exclusive lock and waits for the load to fall), prints a start and an end load
# line on stderr, and exits with the command's status, or 75 if it gave up waiting. Here it is
# checked only to be an executable file; the stamp checks its load lines. Without one the run
# is marked not reportable.
# Set AADP_NOT_REPORTABLE=<reason> to mark an iteration run the same way.
#
# On linux-zen1 the binary runs under taskset -c 4, or taskset -c $AADP_PIN_CPUS for a threaded
# row: one or two CPUs, such as 4,6. cpu5, the SMT sibling of cpu4, is meant to be idle, which
# nothing enforces; the header records it (meant_idle_cpus) and the stamp checks it is not pinned.
# Other hosts cannot pin, and AADP_PIN_CPUS there is refused, so their runs say they are unpinned.
#
# Raw output and the stderr capture stay in the build tree, under <build>/bench-runs/. The
# stamped file goes to <build>/results/<host>/, or $AADP_RESULTS_DIR. It only reaches results/
# when somebody copies it there, after looking at it.
#
# Exit status 75 from measure.sh means retry later. It is passed through, and nothing here
# works around it. This runs on /bin/bash 3.2 on macOS.
set -uo pipefail

if (($# < 2)); then
  echo "usage: run_bench.sh <binary> <name> [args...]" >&2
  exit 64
fi
binary=$1
name=$2
shift 2

case $name in
  *[!a-z0-9-]* | "")
    echo "run_bench.sh: name must be lower-case letters, digits and hyphens" >&2
    exit 64
    ;;
esac
if [[ ! -x $binary ]]; then
  echo "run_bench.sh: cannot execute the benchmark binary" >&2
  exit 66
fi

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
bin_dir=$(cd "$(dirname "$binary")" && pwd -P)
binary_path=$bin_dir/$(basename "$binary")
build_dir=$(dirname "$bin_dir")
stamp=${AADP_STAMP:-$bin_dir/aadp_results_stamp}
if [[ ! -x $stamp ]]; then
  echo "run_bench.sh: aadp_results_stamp is not next to the binary" >&2
  exit 66
fi

host=$("$stamp" --print-host-label) || exit 1

idle_cpu=5
pin=
if [[ $host == linux-zen1 ]]; then
  pin=${AADP_PIN_CPUS:-4}
  if [[ ! $pin =~ ^[0-9]+(,[0-9]+)?$ ]]; then
    echo "run_bench.sh: AADP_PIN_CPUS must name one or two CPUs, such as 4 or 4,6" >&2
    exit 64
  fi
  if [[ $pin == *,* && ${pin%,*} == "${pin#*,}" ]]; then
    echo "run_bench.sh: AADP_PIN_CPUS names the same CPU twice" >&2
    exit 64
  fi
  if [[ ${pin%,*} == "$idle_cpu" || ${pin#*,} == "$idle_cpu" ]]; then
    echo "run_bench.sh: cpu$idle_cpu is meant to be idle and cannot be pinned" >&2
    exit 64
  fi
elif [[ -n ${AADP_PIN_CPUS:-} ]]; then
  echo "run_bench.sh: AADP_PIN_CPUS is for linux-zen1; $host cannot pin" >&2
  exit 64
fi

# The header reads the commit from the source tree, and an exported tree says so itself.
source_root=${AADP_SOURCE_ROOT:-$repo}

measure=
if [[ -n ${AADP_MEASURE:-} && -x $AADP_MEASURE ]]; then
  measure=$AADP_MEASURE
fi

reason=
if [[ -n ${AADP_NOT_REPORTABLE:-} ]]; then
  reason=$AADP_NOT_REPORTABLE
elif [[ -z $measure ]]; then
  reason="measure.sh not found"
elif [[ $host == other ]]; then
  reason="host other is never reportable"
fi

when=$(date -u +%Y%m%dT%H%M%SZ)
run_dir=$build_dir/bench-runs/$name-$when
results_dir=${AADP_RESULTS_DIR:-$build_dir/results/$host}
mkdir -p "$run_dir" "$results_dir" || exit 1
raw=$run_dir/output.txt
captured=$run_dir/stderr.txt
out=$results_dir/$name-$when.txt

command=("$binary_path")
if [[ -n $pin ]]; then
  command=(taskset -c "$pin" "$binary_path")
fi
if [[ -n $measure ]]; then
  command=("$measure" "${command[@]}")
fi

# Run from the source root, so --source-root needs no path. Google Benchmark still sees the
# binary's full path in argv[0]; the stamp drops that. Every writer of a results file takes these
# run flags (src/results/run_header.hpp).
harness_args=(--source-root=.)
if [[ -n $pin ]]; then
  harness_args+=("--meant-idle-cpus=$idle_cpu")
fi
stamp_args=()
if [[ -z $reason ]]; then
  harness_args+=(--reportable)
  stamp_args+=(--reportable)
  echo "run_bench.sh: $name on $host, reportable" >&2
else
  stamp_args+=("--not-reportable=$reason")
  echo "run_bench.sh: $name on $host, not reportable: $reason" >&2
fi

(cd "$source_root" && "${command[@]}" "${harness_args[@]}" "$@") >"$raw" 2>"$captured"
status=$?
if ((status == 75)); then
  echo "run_bench.sh: measure.sh says retry later (exit 75); nothing was measured" >&2
  exit 75
fi
if ((status != 0)); then
  echo "run_bench.sh: the run failed with exit $status; capture is in $captured" >&2
  exit "$status"
fi

"$stamp" --raw="$raw" --stderr="$captured" --out="$out" "${stamp_args[@]}" || exit $?
echo "$out"
