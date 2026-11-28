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

Added before the run: (2026-11-28) the scrambled order. The program is `aadp_simd_call_diagnosis`
as at 7a612e5, built with the `release-avx2` preset from an export of the commit that adds this
paragraph; the code of the three forms above is unchanged (`git diff fa7b9a1 7a612e5 --
tests/simd/scalar_call_diagnosis.cpp` adds lines, and extends a comment and the output's
description line to name the new forms). The bench's inverse-normal inputs are
p = (j + 0.5) / 2^20 with j = 489,905 i mod 2^20 (bench/simd_bench.cpp's `MathInputs`;
2,654,435,761 mod 2^20), and the scalar kernel branches once, on
|p - 1/2| <= 0.425: 891,290 of the 1,048,576 values are central (85.0%), and in the scrambled
order each of the 157,286 tail values comes alone, between central runs of 1, 10 or 12 values, so
the branch changes direction 314,571 times a call (0.30 a value). One more form, for the inverse
normal only: `scalar-inline-sorted`, the same loop over the same values in ascending order, where
the branch changes direction twice a call. Before timing, each run checks that its inputs are
ascending and that its output is the scrambled form's as a multiset: both outputs sorted
ascending by value, then equal bit for bit (no output is zero, so a -0 and a +0 cannot trade
places). It is one of the bit checks every run records, so the validity rule above covers it. In
each of the five rounds it runs after the inverse normal's three forms, with their flags, the
filter `^simd-call\.inverse-normal-scalar-inline-sorted/` and the file name
`simd-call-inverse-normal-scalar-inline-sorted`. After the timing rounds, still iteration only and
not reportable, four runs under registration 2's wrapper W, in the diagnosis's place on
`scripts/run_bench.sh`'s command line (`"$W" <name> --count-wrap=<the diagnosis> ...`), with
`--batches=50` at `--repetitions=1` and at `--repetitions=5`, filtered to the inverse normal's
`scalar-inline` and to its `scalar-inline-sorted`, file names
`simd-call-count-inverse-normal-scalar-inline-r<R>` and
`simd-call-count-inverse-normal-scalar-inline-sorted-r<R>`, filed with the others under
`results/linux-zen1/iteration/`. Figures: S = C(inverse normal, scalar-inline) - C(inverse normal,
scalar-inline-sorted), cycles a value; M = the mispredicted branches a value of the scrambled form
less the sorted form's, each (count at 5 - count at 1) / 200 calls / 2^20; and S / M, cycles a
mispredicted branch, given only if M is above 0.05 a value, below which a difference of two counts
carries too little to divide by. None of them enters the verdict on the call. Predictions: M
between 0.10 and 0.40 a value, and the sorted form's misses below 0.005 a value, since a predictor
that missed every change of direction would miss 0.30 a value, any branch the compiler makes of
the tail code's choices between the lower and the upper tail (`SelectForm` in
src/math/inverse_normal.hpp) adds some, and the central runs' few lengths let part of the pattern
be learnt; S between 1.5 and 8 cycles a value; S / M between 8 and 25 cycles, since a
mispredicted branch costs Zen 1 the refill of its front end, of the order of 15 to 20 cycles,
part of which overlaps the independent values in flight. What this will not establish: the same
for the pricer's own draws, which come in another order, or for any other kernel.

Added before the run: (2026-11-28) two forms behind `MC-1`'s note. `BENCHMARKS.md` explains the
pricer's paths per second against the published 1.044 million for the 252-fixing Asian with an
iteration note of ae08e87 (`docs/NOTES.md`, "Profile on the Linux host"): the other author's loop
times one `std::exp` and one add a step over normals drawn before the timed calls, ours draws and
inverts inside the loop, and our `exp` cost about twice glibc's. Two more forms put figures behind
both statements; neither enters the verdict on the call. `exp-libm`: the C library's `std::exp` in
the `scalar-inline` loop over exp's inputs. It need not give `math::exp`'s bits: `math::exp`'s
stated target is below 1 ULP of the exact value and the C library's is taken to be as good, so
the two may differ by up to 2 ULP, the bound each run checks, and the largest difference is
recorded (an untimed full-size run of the program on linux-zen1 found 12,783 of the 1,048,576
values 1 ULP apart and none further). Figure: C(exp, libm) beside C(exp, scalar-inline).
`reference-loop`: that loop, rebuilt from the note's description, on `mc-asian252`'s contract
and market (S0 = K = 100, vol 20%, r 3%, q 0, T = 1, 252 fixings): per path,
price = price x exp(drift + vol sqrt(dt) z) and running = running + price at each of 252 steps,
and the payoff max(running / 252 - K, 0) at the end, the drift (r - vol^2 / 2) dt, which the
description leaves unstated; 16,384 paths a call, over 4,128,768 normals drawn before any timed
call (Philox4x32-10 at seed 20261128 through `math::inverse_normal`). It is a rebuild from a
description, not the other author's code, and its draws are of another generator than theirs
(`std::mt19937_64` and `std::normal_distribution`). Each run checks its discounted price against
the bench's own for `mc-asian252`, 5.2696 (SE 0.0138,
`results/linux-zen1/mc-asian252-20261117T075630Z.txt`, 300,000 paths), within 4 combined
standard errors; the untimed run gave 5.3633 (SE 0.0607), 1.5 of them. Figure: cycles a path
step, the median over the 5 runs of perf_cycles / (calls x 16,384 x 252). In each round
`exp-libm` runs after exp's three forms and `reference-loop` last, with the others' flags, filters
`^simd-call\.exp-libm/` and `^simd-call\.reference-loop/`, file names `simd-call-exp-libm` and
`simd-call-reference-loop`. Predictions, from the note's own figures (ae08e87, iteration only:
glibc's `exp` 18.9 cycles a value against our 43.9, and the rebuilt loop 23.4 cycles a path step):
C(exp, libm) between 16 and 24 cycles a value, and C(exp, scalar-inline) between 1.8 and 2.7 times
it; the reference loop between 20 and 28 cycles a path step. What these will not establish: the
other author's figure on their hardware; anything on mac-m4max.

Added before the run: (2026-11-28) window. With the three added forms, 75 timing runs and the 4
counted runs: about 22 minutes of timed window on linux-zen1.

Added before the run: (2026-11-28) what the diagnosis's own binary shows. Its disassembly
(`aadp_simd_call_diagnosis`, `release-avx2`, built from an export of 5423c35, whose sources and
build files for it are those of the commit that adds this paragraph): `direct` is vectorised for
exp and for log, in 256-bit packed double arithmetic with a scalar loop for the remainder, so the
sub-prediction above that it is not vectorised for log is known to be wrong before the run and
will be reported as missed. For the inverse normal and the normal CDF, `direct` is a scalar loop
like `scalar-inline`. The inverse normal's array forms call `SelectForm`
(src/math/inverse_normal.hpp) out of line for the tail values. For the normal CDF neither array
form inlines the kernel: both call `pricer::NormalCdf` on every value, as the indirect form's
wrapper does, by a jump. So the normal CDF's Delta measures the pointer call, the wrapper's jump
and the reloads against a direct call, not against no call, which is what a corrected bench loop
would have. The verdict's rule and the first prediction stand as written. A second expectation,
made after reading the assembly: the normal CDF's Delta between 0.5% and 2.5%, below the first
prediction's 1.5% to 4%, since a call and its return remain in both forms. The diagnosis's code
is not changed to force inlining.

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

Added before the run: (2026-11-28) the figures above, each prediction's judgement and the figures
of the additions below are computed by `scripts/branch_counts.py`, as at 7a612e5, from the
stamped files.

Added before the run: (2026-11-28) where the files go. Every `br-` file, wrapped or plain, those
of the addition below included, is filed under `results/linux-zen1/counters/` rather than in
`results/linux-zen1/`: each runs under the wrapper or is filtered to one variant, and the results
pages' tool neither renders such a file nor may take it as a workload's latest. The runner moves
each stamped file there after its step and logs the file's sha256 before and after the move.
`scripts/branch_counts.py` reads that folder, and its summary, `branch-counts-summary.txt`, is
there, as report sections in the results-file syntax; a test recomputes the summary from the
folder and fails on any difference, on a file it does not account for and on a registered run
that is missing.

Added before the run: (2026-11-28) the AVX2 build's `aad4-asian12`. The same four variants of
`aad4-asian12`, price, tape-record, tape and hand, also run in the reported run's
`build/release-avx2/bin/aadp_bench_aad` (sha256
1f1142acea10f59e31a2777b7567f35150c81b5f68cf68eeece830192e35c5d7), whose hash the runner checks
before and after every step as it does the two above, at 1 and at the published repetitions with
the published batches (3 and 20, as in `results/linux-zen1/aad4-asian12-avx2-20261117T114352Z.txt`),
with one plain twin, `br-plain-aad4-asian12-avx2-price-r3`:

```sh
avx2() {  # variant, repetitions
  run release-avx2 "br-aad4-asian12-avx2-$1-r$2" aadp_bench_aad --aadp-workload=aad4-asian12 \
    --aadp-require-valid --batches=20 --repetitions="$2" "--benchmark_filter=^aad4-asian12\.$1/"
}
for r in 1 3; do for v in price tape-record tape hand; do avx2 $v $r; done; done
```

Its purpose is the price variant's cycles a path step in the build whose scalar kernels were
timed alone, so that one build gives the remainder R = P - G - (I - c_I) - (E - c_E), cycles a
path step. P is the plain twin's `perf_cycles` over its calls x 300,000 paths x 12 steps. G, I and
E are that build's published scalar `simd-math` rows: 18.25 cycles a Philox4x32-10 block
(`simd-math-philox-scalar-20261117T104150Z`), 55.66 a value of the inverse normal and 44.74 of
exp; a path step of the price draws one block (src/pricer/draws.hpp), one inverse normal and one
exp. c_I and c_E are the call registration 1 measures in each published row, C(k, indirect) -
C(k, scalar-inline), read from its summary. The script computes R only if registration 1's
summary is present and its verdict table says valid, and its summary says which of absent,
unreadable, not valid or computed holds. R is what a path step costs beyond its three kernels:
the step's law and its multiply and add (src/pricer/kernels.hpp, `Advance`), the add of the
running sum, the path's payoff and sums, the loops and the batch's bookkeeping, less whatever the
core overlaps between one step's kernels and the next's. The figures above apply to the four
variants as to the others; none of this changes a figure or a prediction above.

Predictions. IPC: price and hand 0.7 to 1.2, tape-record and tape 0.9 to 1.8, each range below
the `release` build's, since the build's scalar code (`-march=x86-64-v3 -ffp-contract=off`, no
contraction into FMA) does the same work in fewer instructions, the three-operand VEX forms
sparing SSE2's register copies, in about the same cycles, which the kernels' chains of dependent
operations set. R positive, between 30 and 90 cycles a path step: the published file's price,
0.1717 s a call, is about 169 cycles a path step at its highest frequency reading (3.54 GHz), and
169 - 18.25 - 55.66 - 44.74 leaves about 50, to which the two calls of 2 to 5 cycles each are
added back; the range allows for that conversion of time to cycles and for overlap between steps.
What it will not establish: how R divides among its parts; anything of the `release` build.

Added before the run: (2026-11-28) on "(no bench workload prices it)" above: it is true of the two
timing benches only, bench/aad_workloads.cpp and bench/simd_bench.cpp, whose barrier workloads
price the smoothed indicator and one-step survival. The QuantLib comparison prices the hard
indicator (bench/quantlib/compare.cpp, lines 240 and 244, under GBM; bench/quantlib/
local_vol_rows.cpp, line 144, under local volatility), inside one program with QuantLib's engines
and its other rows, so a count around that program would isolate nothing about the indicator.

Added before the run: (2026-11-28) window. With the nine runs of the AVX2 build's `aad4-asian12`,
about 2.5 minutes each: about 92 minutes of timed window on linux-zen1.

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

## 4. A plain rerun of `lw-worst` (linux-zen1)

What it asks. Is the `price` variant of the reported run's `lw-worst` file at 8bb2116
(`results/linux-zen1/lw-worst-20261117T083521Z.txt`) a sound measurement? It took 0.4675 ms a
call, over repetitions of 0.356, 0.479 and 0.568 ms (cv 22.8%), while in the same process the
bumps, 201 and 101 pricings with the same primal, took 26.61 and 13.31 ms, 0.132 ms a pricing,
and every other variant's cv was under 0.5%.

The binary. The reported run's own `build/release/bin/aadp_bench_aad` in its 8bb2116 export, not
rebuilt (sha256 6a22e74d067677a0e85ec538437ad4a6bf802b84616a181d0098524d192ff9e2). The runner
computes its sha256 before and after the step and stops if either differs from this one.

The run. Once, on linux-zen1, from that export's root, through its `scripts/run_bench.sh`
(measure.sh, pinned to cpu4, cpu5 meant idle), reportable, with the published file's exact
command, and so its batches and repetitions:

```sh
scripts/run_bench.sh build/release/bin/aadp_bench_aad lw-worst --aadp-workload=lw-worst \
  --aadp-require-valid --batches=200 --repetitions=3
```

Its stamped file is committed in `results/linux-zen1/` beside the first. A run that is cut off or
fails is withdrawn with its reason, not resumed part-way, and is this registration's run.

Validity, applied to both files alike. A file is sound when the cv of every variant's manual time
over its 3 repetitions is under 1%, and the central bumps' mean time is within 2% of 201 times
the price's and the forward bumps' within 2% of 101 times. The first file's price cv is 22.8%,
and its bumps take 56.9 and 28.5 times its price: it is not sound.

The rule. If the rerun is sound, its ratios are the ones the hand-written lines of the results
pages read beside the other author's range, 32 to 33 (Hogan, ACM TOMS 40(4), 2014, Table I: Adept,
32 thread-unsafe and 33 thread-safe), and the first file stays published, described as unsound
by this rule. If the rerun is not sound, both files are published, no ratio is read beside the
range, and the pages say that the slow price reproduces. There is no third run. Under either
outcome the generated tables read the rerun as the latest `lw-worst` file of linux-zen1, and the
first stays in the repository and in the Files table; the rule decides only which ratio the
hand-written lines read and how each file is described.

Predictions. The rerun is sound: the price's mean between 0.120 and 0.145 ms a call with its cv
under 1%, and both bumps within 2% of their pricings; tape over price between 80 and 100, near
91, well outside 32 to 33; hand over price between 2.0 and 2.5. The reasoning: inside the bumps
the same primal took 0.132 ms a pricing in that very process, and the price variant took
0.1355 ms at d1596e0 on this host; against 0.132 ms the first file's tape, 12.10 ms, is 91 times,
and its hand adjoint, 0.294 ms, 2.2 times. Every other variant of the first file has a cv under
0.5%, so a disturbance, if that is what it was, touched the price variant's calls alone; against
that reading, its three repetitions rise steadily, from 0.356 to 0.568 ms.

What it will not establish: why the first run's price was slow; anything on mac-m4max.

Window: about 2 minutes of timed window on linux-zen1 (the published step ran 59 s). The four
registrations, with their additions, in one window of this project's own: about 125 minutes.

Added before the run: (2026-11-28) for entries 1, 2, 3 and 4: one export. Every program of these
runs that is not the reported run's own, that is the wrapper `aadp_count_branches`, the diagnosis
`aadp_simd_call_diagnosis`, the report `aadp_barrier_bias_report`, the stamp tool
`aadp_results_stamp` beside them and the harness's self-test `aadp_harness_selftest` of step 0,
is built from one export, of the commit that adds this paragraph: the wrapper, the report, the
self-test and a stamp tool with the `release` preset, the diagnosis and a stamp tool with
`release-avx2`. Where entries 1, 2 and 3 say "an export of the commit of this registration" and
entry 1's first addition "an export of the commit that adds this paragraph", this is that export.
What those programs compile from is unchanged since the commits the entries name: `git diff b8557e5
5423c35 -- tools/count_branches tools/results_stamp bench src` and `git diff 56fb6d2 5423c35 --
tools/barrier_bias_report src` are empty, and so is `git diff 7a612e5 5423c35 --
tests/simd/scalar_call_diagnosis.cpp bench src`; between those commits the build files gain other
targets and tests only, and the commit that adds this paragraph changes this page alone. The
reported run's own binaries, stamp tools and `scripts/run_bench.sh`, for entries 2 and 4, are
those of its 8bb2116 export, as written above.

Added before the run: (2026-11-28) what was run and seen before this page was public, for
entries 1 to 4. All times are UTC on 2026-11-28. From 00:33Z to 00:36Z I ran samples, untimed,
under a stand-in for measure.sh, with programs built with the `release` preset from my working
tree: the diagnosis's three original forms of each kernel, five rounds, at 1/500 of the values,
1 batch and 1 repetition each; `simd-math`'s scalar inverse normal under the wrapper and plain at
1/64 of the values, 2 batches and 2 repetitions; the same at full size, 2 batches and 2
repetitions; `aad4-asian12`'s tape under the wrapper and plain, 1 batch and 1 repetition; and the
barrier-bias report at 2^16 paths on seed 20261130, the smoke entry 3 declares. Of their figures
I read one set: the wrapped sample of the scalar inverse normal at 1/64 printed its whole-process
counts, 712,638,336 instructions, 58,847,952 branches and 507,488 mispredicted branches, taken
over its warm-up, its checks and its 4 timed calls of 16,384 values; one run, with no pair of
runs and so no per-call or per-value figure. The results pages' tool, run over these samples,
probably showed one sample row's time; the other samples' figures were not read. At 00:43Z I ran
the diagnosis once at full size, built with `release`, 1 batch and 1 repetition, only the
reference loop timed: I read its check lines, the two entry 1's additions quote, and not its
times. The ranges added at 01:07Z were written after both and before any dry run; the three
counts were in sight when the sorted form's ranges were written, and they do not bear on them,
since a whole-process count of one run cannot separate the timed calls from the rest, and M is a
difference between two forms each taken as a difference of two runs. From 01:20Z to 02:23Z I ran
the runner dry: step 0, then entry 1's every form at the registered sizes, on a host loaded by
another build and with a stand-in for measure.sh, so not a measurement, then 14 steps of entry 2
at the registered sizes, whose output was not read. At about 01:35Z I ran entry 1's summary
script over its dry files and read the tables: the cycles of every form, the Deltas, the sorted
form's two figures and the library `exp`'s. That was after every prediction of entry 1 and before
the paragraph of 02:22Z, so the "second expectation" there for the normal CDF's Delta is
withdrawn as a prediction: it will be reported only as an expectation formed with a dry figure
known. Entry 4's command was started once, at 01:19Z, in a test of the runner, and stopped within
seconds, before it printed any figure; nothing of it was read. Entry 3 never ran on its seed.
Besides these, each check of the code ran the test suite's small runs of the diagnosis (1/500 of
the values, 1 batch, 1 repetition) and of the bias report (2^16 paths, seed 20261130), and the
fault checks of 7a612e5 ran the diagnosis in the same small form and, for the reference loop, at
full size once more as at 00:43Z; their times were not read. The dry and sample files are kept,
unpublished, and are not results. Every rule and first prediction on this page was committed
before any of this could inform it: entry 1's at 00:20Z (4928fbf), entry 2's at 00:21Z
(537719e), entry 3's at 00:23Z (73c569a), and the additions and entry 4 at 01:07Z (5423c35).
From this paragraph on, no registered program is executed on registered inputs before the
window: the runner is tested against stand-ins. The commit that adds this paragraph changes this
page alone: `git diff --stat` from b61e52b to it shows one file, docs/REGISTERED-RUNS.md, with 40
lines added and none removed. The export of the window's programs stays that of b61e52b.

Added before the run: (2026-11-28) a correction to the paragraph above, which says "Every rule
and first prediction on this page was committed before any of this could inform it". That holds
for the rules and first predictions of entries 1, 2 and 3, committed at 00:20Z to 00:23Z, before
every run listed there but two: entry 3's declared smoke, run at 00:01Z and at 00:18Z, before
entry 3's commit at 00:23Z, whose table is the one entry 3 says was seen (it ran again at 00:33Z
among the samples and in later checks, after that commit); and the test suite's small run of the
diagnosis, run by the checks of 00:00Z and 00:16Z, of which only pass lines were read. The
additions to entries 1 and 2 and entry 4, committed at 01:07Z (5423c35), came after the samples of
00:33Z to 00:36Z and the full-size run of 00:43Z, in which the only figures read were the three
counts and the two check lines given above, and before the dry run of 01:20Z. The commit that
adds this paragraph changes this page alone: `git diff --stat` from 5729829 to it shows one file,
docs/REGISTERED-RUNS.md, with 14 lines added and none removed. The export of the window's
programs stays that of b61e52b.
