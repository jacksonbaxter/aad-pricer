# Registered runs

A registration states, before a run, exactly what will be run, how its figures are computed, the
rule that turns them into a verdict, and what is predicted, so that nothing about the run can be
chosen after its numbers are seen. Each registration below was on the public `main` branch, with
its CI passed, before its run started; entries are only ever added, never changed.

## 1. The scalar math variants' indirect call (linux-zen1, iteration only)

What it asks. `aadp_bench_simd`'s `simd-math` workload times each scalar kernel by calling it
through a function pointer once per value, while the lane kernels run inlined in an array loop.
In the measured binary of the reported run at 8bb2116 (`build/release-avx2`, sha256
c9ef476e943efcbbbb3efcd543e2ea6df280a739d097b5cd9f25a7b48c60f023) the scalar loop is
`vmovsd (%rax,%r12,8),%xmm0; call *0x28(%rbx)`, then a reload of both arrays' pointers and of
the input's end from the closure on every value, since the call may change them. Does that cost
more than the run-to-run spread of the published scalar rows?

The program. `aadp_simd_call_diagnosis` (tests/simd/scalar_call_diagnosis.cpp) at fa7b9a1, built
with the `release-avx2` preset from an export of the commit of this registration. Nothing it
times has changed since 8bb2116: `git diff 8bb2116 fa7b9a1 -- src/math src/pricer src/simd
src/platform bench/harness.cpp bench/harness.hpp bench/simd_bench.cpp` is empty. For each kernel
(exp on [-5, 5], log on (0, 4], inverse normal on (0, 1), normal CDF on [-6, 6], the bench's own
inputs in the bench's order) it has three forms: `indirect`, the bench's loop as it is;
`direct`, an array loop calling the kernel directly, the compiler free to vectorise it; and
`scalar-inline`, the same loop with vectorising, interleaving and unrolling switched off. Before
timing, each run checks and records that both array forms give the indirect form's output bit for
bit.

The run. On linux-zen1, through `scripts/run_bench.sh` (measure.sh, pinned to cpu4, cpu5 meant
idle), not reportable, 5 rounds; in each round every kernel and form in turn, so that drift spreads
over the forms:

```sh
D=build/release-avx2/bin/aadp_simd_call_diagnosis
for round in 1 2 3 4 5; do
  for k in exp log inverse-normal normal-cdf; do
    for f in indirect direct scalar-inline; do
      AADP_NOT_REPORTABLE="iteration: a diagnosis of the scalar kernels' indirect call" \
        scripts/run_bench.sh "$D" "simd-call-$k-$f" --batches=50 --repetitions=5 \
        "--benchmark_filter=^simd-call\.$k-$f/"
    done
  done
done
```

The 60 stamped files are committed under `results/linux-zen1/iteration/`, which the results pages
do not read, with the summary `scripts/simd_call_verdict.py --write` makes of them there; a test
recomputes that summary from the committed files and fails on any difference.

The figures. C(k, f), cycles a value: the median over the 5 runs of each file's `perf_cycles` /
(5 x 50 x 2^20). Delta_k = (C(k, indirect) - C(k, scalar-inline)) / C(k, indirect). The spread
s_k = max(cv_k, r_k): cv_k is the Google Benchmark cv of the manual time over the 5 repetitions
of the published linux-zen1 scalar row (exp 0.686%, `simd-math-exp-scalar-20261117T103946Z`; log
0.115%, `simd-math-log-scalar-20261117T215619Z`; inverse normal 0.805%,
`simd-math-inverse-normal-scalar-20261117T104027Z`; normal CDF 0.213%,
`simd-math-normal-cdf-scalar-20261117T104104Z`), and r_k = (max - min) / median of the 5 runs'
cycles a value of the indirect form. The summary gives both terms for each kernel and names the
one that set s_k.

Validity, judged before any verdict. Every form's output matched the indirect form's in every run,
and C(k, indirect) is within 3% of the published row's cycles a value (44.74, 63.96, 55.66 and
127.26). If either fails, no verdict is drawn and the figures are reported as they are.

The rule. Kernel k's call is within the spread when |Delta_k| <= 2 s_k. If every kernel's is, the
results page states each Delta_k and the bench stays as it is. If any kernel's is not, the bench
is corrected and every `aadp_bench_simd` row is measured again on both hosts at one commit, with
its predictions registered first.

Prediction. The call and its loop cost 2 to 5 cycles a value on every kernel, about the same in
absolute terms: Delta about 4% to 11% on exp, 3% to 8% on log, 4% to 9% on the inverse normal and
1.5% to 4% on the normal CDF, so every kernel is outside 2 s_k and the bench is corrected. The
reasoning: the call, its return, the argument move, the reloads and the loop step add about 10
instructions a value to kernels of 64 to 160 instructions running at 1.5 to 1.8 instructions a
cycle, and the out-of-order core hides part of that behind each value's chain of dependent
operations. Also predicted: `direct` is not vectorised for log, the inverse normal and the normal
CDF (their branches), and may be for exp.

What it will not establish: what the bench's published ratios become after a correction (only a
new run of the bench says that); anything on mac-m4max, where this is not run; why the call costs
what it costs.

Window: about 15 minutes of timed window on linux-zen1.

## 2. Branch counts of the reported run's bench binaries (linux-zen1)

What it asks. How many branches, and how many mispredicted branches, do the scalar and lane
forms retire, per value or per path step, in the binaries the reported run at 8bb2116 timed: the
scalar inverse normal with its fast path against its lane form, the barrier treatments (the
smoothed indicator of aad1-barrier against the one-step survival of aad8-barrier, and the
simd-barrier-onestep workload scalar against lanes), and the reverse sweep?

The binaries. The very files of that run, in its export's build tree, not rebuilt:
`build/release-avx2/bin/aadp_bench_simd` (sha256
c9ef476e943efcbbbb3efcd543e2ea6df280a739d097b5cd9f25a7b48c60f023) and
`build/release/bin/aadp_bench_aad` (sha256
6a22e74d067677a0e85ec538437ad4a6bf802b84616a181d0098524d192ff9e2). The runner computes each
binary's sha256 before and after every step and stops at a step whose hash differs.

The wrapper. `aadp_count_branches` (tools/count_branches) at b8557e5, built with the `release`
preset from an export of the commit of this registration, takes the bench's place on
`scripts/run_bench.sh`'s command line. It counts, with one `perf_event_open` group, user-space
retired instructions, branch instructions and mispredicted branch instructions of the whole bench
process, its threads and the child it starts for its memory probe, from exec to exit, and appends
them to the bench's output as a `branch_counters` section, with its own commit and the wrapped
binary's sha256. Cycles of the measured calls come from the bench's own counter, in the same
file. Zen 1 has six core counters; the kernel's watchdog holds one and the bench's harness two,
so the wrapper's three fit beside them, and a file whose counts were multiplexed is not used.
Each file's `commit` line is 8bb2116, the bench's: the run's source root is that export. The
wrapper is from the later commit named in the section's `tool_commit` line.

What the wrapper changes in the run. Nothing in what measure.sh records: its start and end lines
read the CPUs from the `taskset` arguments, which run_bench.sh puts before the wrapper as before
the bench, and the governor, frequency and counter setting, none of which depends on the command.
The process measure.sh starts, records and stops is the wrapper; the wrapper passes SIGTERM,
SIGINT and SIGHUP on to the bench and ends it if the wrapper itself is killed (both tested). With
a stand-in measure.sh on linux-zen1, untimed, the stamp made a wrapped run of the harness's
self-test reportable, pinned and exported exactly as it made the plain one, and kept the section.
Step 0 of the window repeats that with the real measure.sh, one plain and one wrapped self-test,
not reportable; if their measure.sh lines differ in anything but times, load and frequency, the
run stops there.

The run. Each variant runs twice, at the published file's batches per repetition and at 1 and at
the published repetitions, with the same filter, so that everything but the extra calls is the
same work in both runs; one plain twin per group gives the wrapper's cost. On linux-zen1, through
`scripts/run_bench.sh` of the 8bb2116 export (measure.sh, pinned to cpu4, cpu5 meant idle):

```sh
X=<the 8bb2116 export the reported run used>
W=<an export of this registration's commit>/build/release/bin/aadp_count_branches
run() {  # preset, file name, bench, then the bench's arguments
  AADP_SOURCE_ROOT=$X AADP_STAMP=$X/build/$1/bin/aadp_results_stamp \
    "$X/scripts/run_bench.sh" "$W" "$2" --count-wrap="$X/build/$1/bin/$3" "${@:4}"
}
math() {  # variant, repetitions
  run release-avx2 "br-$1-r$2" aadp_bench_simd --aadp-workload=simd-math --aadp-require-valid \
    --batches=50 --repetitions="$2" "--benchmark_filter=^simd-math\.$1/"
}
lanes() {  # workload, variant, batches, repetitions
  run release-avx2 "br-$1-$2-r$4" aadp_bench_simd --aadp-workload="$1" --aadp-require-valid \
    --batches="$3" --repetitions="$4" "--benchmark_filter=^$1\.$2/"
}
aad() {  # workload, variant, batches, repetitions
  run release "br-$1-$2-r$4" aadp_bench_aad --aadp-workload="$1" --aadp-require-valid \
    --batches="$3" --repetitions="$4" "--benchmark_filter=^$1\.$2/"
}
for r in 1 5; do math inverse-normal-scalar $r; math inverse-normal-lanes-4 $r; done
for r in 1 5; do lanes simd-european scalar 20 $r; lanes simd-european lanes-4 20 $r; done
for r in 1 5; do
  lanes simd-barrier-onestep scalar 10 $r; lanes simd-barrier-onestep lanes-4 10 $r
done
for r in 1 3; do
  for v in price tape-record tape; do aad aad1-barrier $v 5 $r; done
  aad aad8-barrier price 5 $r
  for v in price tape-record tape hand; do aad aad4-asian12 $v 20 $r; done
done
```

Then the plain twins, the same commands with the bench in the wrapper's place and the file names
`br-plain-...`: `simd-math.inverse-normal-scalar` (repetitions 5), `simd-barrier-onestep.scalar`
(5), `aad4-asian12.tape` (3) and `aad1-barrier.tape` (3). The stamped files go to
`results/linux-zen1/`, reportable, each with its `branch_counters` section.

The figures. For each variant and counter, per call = (count at the higher repetitions - count at
1) / (difference in calls), the calls being repetitions x batches per repetition; per value =
per call / 2^20 for simd-math; per path step = per call / (paths a call x steps), both read from
the file. The miss rate is misses / branches; IPC is the harness's instructions over its cycles of
the higher run. Cross-check that the difference isolates the calls: the wrapper's instructions
per call against the harness's `perf_instructions` / (repetitions x batches) of the higher run.
The wrapper's cost: the twin's mean manual time and `perf_cycles` against the wrapped run's,
with both files' cv.

Predictions (per path step unless said), from the development profiles in docs/NOTES.md, which
are iteration only:
- the inverse normal, scalar: 0.25 to 0.40 misses a value; lanes-4: below 0.01 a value;
- simd-european: scalar 0.25 to 0.45 misses a path step; lanes-4 below 0.02;
- simd-barrier-onestep: scalar 0.3 to 0.8; lanes-4 below 0.02;
- aad1-barrier.price (smoothed) and aad8-barrier.price (one-step), scalar SSE2: each 0.3 to 0.9,
  and neither more than 1.5 times the other;
- the sweep (tape minus tape-record): aad1-barrier 0.01 to 0.06 misses a path step, aad4-asian12
  0.04 to 0.15;
- aad4-asian12 IPC: price 0.8 to 1.3, hand 0.8 to 1.3, tape-record and tape 1.0 to 2.0;
- the cross-check within 0.5% on every variant, and the wrapper's cost under 1% of the bench's
  mean time on all four twins.
A prediction missed is reported as missed, with its figure.

What it will not establish: which branch in the source mispredicts (these are counts, not
samples); that the misses cause any part of a time difference (there is no binary without them);
the hard indicator's branches (no bench workload prices it); the sweep before its straight-line
change (no binary of it is among the reported run's); anything on mac-m4max, whose counters
cannot be read without privileges.

Window: about 70 minutes of timed window on linux-zen1, most of it the aad bench's checks and the
warm-up and sizing of every variant before the filtered one runs.

## 3. The barrier treatments' bias under exact GBM steps (linux-zen1)

What it asks. For BGK's down-and-out call (S0 = K = 100, H = 95, sigma 0.3, r 0.1, q 0, T 0.2,
50 dates), how far is each barrier treatment's value and pathwise delta from the reference for
the contract it prices, in standard errors? docs/NOTES.md holds a development table of this
(5036729, seed 20261109, iteration only); this is the run a published table rests on.

The program. `aadp_barrier_bias_report` (tools/barrier_bias_report) at 56fb6d2, built with the
`release` preset from an export of the commit of this registration. None of the pricer, the
tape, the math kernels or the random number generator has changed since 8bb2116:
`git diff 8bb2116 56fb6d2 -- src/pricer src/ad src/math src/rng src/mc` is empty. It has the development tool's nine rows,
references (`references/oracle_values.csv` O5, O6, O7, CB095.delta and DB095.naive), expectations
and judgement, with one difference: value and delta come from `ad::PriceWithGradient`, the
production pricer and its tape. The development table used a test-side forward-mode type for the
delta; the published one uses the tape so that it rests on the code a reader runs, and the value
is `Price()`'s, bit for bit.

The run. On linux-zen1, through `scripts/run_bench.sh` (measure.sh, pinned to cpus 4 and 6),
reportable, once:

```sh
AADP_PIN_CPUS=4,6 scripts/run_bench.sh build/release/bin/aadp_barrier_bias_report barrier-bias \
  --paths 4194304 --seed 271828 --threads 2
```

N = 4,194,304 paths in 64 batches, seed 271828, which has never been run on this table. The
figures are the same bits for any thread count. Output: one stamped report file
`results/linux-zen1/barrier-bias-<UTC stamp>.txt`, with the table `report_barrier_bias` (per row:
value, SE, reference, bias, bias over SE, expectation and whether it holds, then the same for the
delta) and the verdict table `report_barrier_bias_verdict`.

The rule. Each expectation is judged by |bias| <= t SE, with t the Bonferroni critical value over
the 9 expectations at a family-wise alpha of 0.01 and 64 batches. Unbiased (must hold): the
bridge's value and delta against the continuous closed form (O7, CB095.delta), the sampled
crossing's value against O7, one-step survival's value and delta against the discrete values (O5,
O6), the hard indicator's value against O5, and its delta against the naive limit (DB095.naive).
Biased (|bias| > t SE must hold): the bridge priced on the continuous contract against the
discrete value O5, and the hard indicator's delta against O6. Measured, nothing asserted: the
sampled crossing's delta, the bridge-on-discrete delta, and the smoothed indicator at half-widths
0.005, 0.01 and 0.02 of S0. The verdict cell says whether every expectation holds.

Predictions. Every expectation holds, so the verdict is "every-expectation-holds". From the
development table (bias over SE at the same N, another seed), allowing for this seed's noise of
about one SE in each bias and about 9% in each SE: the smoothed value at 0.005, 0.01 and 0.02 of
S0 between -7.6 and -1.4, -22.9 and -10.5, and -79.4 and -44.4, and about quadratic in the width,
bias(0.02) / bias(0.01) between 3.0 and 4.5; the bridge on the discrete contract between -135
and -80; the hard indicator's delta against O6 between -2,100 and -1,100. The smoke test's table
at 2^16 paths on seed 20261130 has been seen; scaled to this N its hard-indicator delta is about
-1,840 SE, and the last range was widened from -1,830 to -1,100 to take it in.

What it will not establish: anything under Euler steps or local volatility (the published
`lv-bias` covers that), any other contract or barrier distance; and a pass of an unbiased row is
a failure to detect a bias at this N, not a proof that there is none.

Window: not timed, about 3 minutes of work on two threads; as a reported run on the host it goes
in a window of this project's own, about 10 minutes.
