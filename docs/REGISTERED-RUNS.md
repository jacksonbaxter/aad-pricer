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

Added after the run: (2026-12-02) the run and its result. It ran on linux-zen1 on 2026-12-01,
from 20:07:13Z to 20:19:32Z, in one window of this project's own that ran from 20:07:09Z to
22:27:49Z. The window began with step 0 of registration 2, the harness's self-test, plain from
20:07:09Z to 20:07:10Z and wrapped from 20:07:11Z to 20:07:12Z; then came this run, the rest of
run 2, run 4 and run 3, in that order; every step exited 0. Every step's start and end, beside
the file it wrote, and the logins below, are listed
in `docs/window-linux-zen1-20261201.txt`; every time in these additions is from it, but where a
time is said to be a file's own. The diagnosis is the one built from the export of b61e52b named
above, and every file's `commit` line is b61e52b. Its 79 stamped files, the 75 timing runs and
the 4 counted runs, are in `results/linux-zen1/iteration/`, with the summary
`results/linux-zen1/iteration/simd-call-summary.txt`, whose tables give every figure below.

Validity. Every bit check passed in all 79 files: each array form against the indirect form, the
sorted form's output against the scrambled form's as a multiset, the C library's `exp` within its
2 ULP bound (the largest difference 1 ULP), and the reference loop's price within 4 combined
standard errors of the bench's. C(k, indirect) against the published row's cycles a value: exp
44.61 against 44.74 (-0.29%), log 62.80 against 63.96 (-1.82%), the inverse normal 56.30 against
55.66 (+1.15%), the normal CDF 126.98 against 127.26 (-0.22%), each within 3%. The run is valid.

The figures, cycles a value (the median of 5 runs), and the rule's terms:

| kernel | indirect | scalar-inline | direct | indirect less scalar-inline | Delta | cv | r | s | 2 s | within 2 s |
|---|---|---|---|---|---|---|---|---|---|---|
| exp | 44.61 | 42.28 | 19.15 | 2.33 | 5.22% | 0.686% | 0.890% | 0.890% (r) | 1.78% | no |
| log | 62.80 | 52.03 | 24.08 | 10.76 | 17.14% | 0.115% | 0.252% | 0.252% (r) | 0.50% | no |
| inverse normal | 56.30 | 50.78 | 50.66 | 5.52 | 9.80% | 0.805% | 3.027% | 3.027% (r) | 6.05% | no |
| normal CDF | 126.98 | 123.68 | 123.47 | 3.30 | 2.60% | 0.213% | 2.332% | 2.332% (r) | 4.66% | yes |

The verdict, by the rule. Three kernels are outside the spread: exp, log and the inverse normal.
So, as the rule says, "the bench is corrected and every `aadp_bench_simd` row is measured again
on both hosts at one commit, with its predictions registered first". That correction is under
way, under
[registration 5](#5-the-corrected-simd-bench-three-scalar-forms-of-each-math-kernel-linux-zen1-and-mac-m4max)
below. Until its rows are in, no page computes from these figures what a published ratio of the
bench would be: only the new run says that.

The normal CDF. Its Delta is 2.60%. Its spread s is 2.332%, the larger of its two terms: r,
2.332%, against the published row's cv, 0.213%. r is set by one indirect run, 129.420 cycles a
value, from 20:18:08Z to 20:18:21Z by the file's own times
(`results/linux-zen1/iteration/simd-call-normal-cdf-indirect-20261201T201807Z.txt`), and a login
to the host at 20:18:14Z fell inside that run (see below). With |Delta| at 2.60% and 2 s at
4.66%, the rule's letter puts the normal CDF's call within the spread.

Each prediction against its figure, in the order written above:
- "The call and its loop cost 2 to 5 cycles a value on every kernel, about the same in absolute
  terms": indirect less scalar-inline is 2.33 on exp, 10.76 on log, 5.52 on the inverse normal
  and 3.30 on the normal CDF. Missed: log and the inverse normal are above 5, and the four are
  not about the same.
- Delta on exp, 4% to 11%: 5.22%. Held.
- Delta on log, 3% to 8%: 17.14%. Missed.
- Delta on the inverse normal, 4% to 9%: 9.80%. Missed.
- Delta on the normal CDF, 1.5% to 4%: 2.60%. Held.
- "every kernel is outside 2 s_k": missed. The normal CDF is within by the rule's letter.
- "and the bench is corrected": held.
- "`direct` is not vectorised for log, the inverse normal and the normal CDF ..., and may be for
  exp": missed for log, as the addition on the diagnosis's binary said before the run (log's
  `direct` is 24.08 cycles a value against 52.03 for `scalar-inline`); held for the inverse
  normal (50.66 against 50.78) and the normal CDF (123.47 against 123.68), by that disassembly;
  exp's `direct` is vectorised too (19.15 against 42.28).
- The sorted form: M between 0.10 and 0.40 a value: 0.0573. Missed. The sorted form's misses
  below 0.005 a value: -0.00003706 (a difference of two counts). Held. S between 1.5 and 8 cycles
  a value: 3.18 (50.78 scrambled against 47.60 sorted). Held. S / M between 8 and 25 cycles, given
  since M is above 0.05: 55.4. Missed.
- C(exp, libm) between 16 and 24 cycles a value: 18.47. Held. C(exp, scalar-inline) between 1.8
  and 2.7 times it: 2.29. Held.
- The reference loop between 20 and 28 cycles a path step: 23.26. Held. Its price check passed:
  5.3633 (SE 0.0607) on 16,384 paths.

10 held, 7 missed. The second expectation for the normal CDF's Delta, 0.5% to 2.5%, withdrawn as
a prediction above because a dry figure was known when it was written: 2.60%, outside it.

What happened during the run. During the window a status check from another machine logged in
to the host: once a minute from 20:08:12Z to 20:35:19Z (28 logins), then every ten minutes from
20:45:55Z to 22:35:58Z (12 more), 40 in all (`docs/window-linux-zen1-20261201.txt`, table B).
Each time was written when the check returned, so each login began a second or two before it.
The registration did not forbid logins, and no step was voided for one. Twelve fell in this
entry's timing: 20:08:12Z, between the inverse normal's indirect and direct runs of round 1;
20:09:12Z in round 1's normal-CDF scalar-inline run; 20:10:12Z in round 2's log direct; 20:11:12Z
at the end of round 2's normal-CDF indirect; 20:12:13Z in round 3's exp scalar-inline; 20:13:13Z
at the start of round 3's inverse-normal sorted run; 20:14:13Z in round 3's reference loop;
20:15:13Z in round 4's inverse-normal indirect; 20:16:14Z at the start of round 4's normal-CDF
scalar-inline; 20:17:14Z in round 5's log indirect; 20:18:14Z in round 5's normal-CDF indirect;
20:19:14Z in the first counted run of the sorted form. How many of the 79 runs had a login inside
is a range, 9 to 14, because of the second or two before each time: counted strictly by each
file's own start and end, 9; by the step times of `docs/window-linux-zen1-20261201.txt`, 11;
allowing up to two seconds before each time, 12 by the files' own times and 14 by the step
times. Of the 8 runs more than 1% over their form's median, one had a login inside: the normal
CDF's indirect run of 129.420 above. For the three kernels outside, no indirect run reaches any
scalar-inline run: exp 44.46 to 44.86 against 42.14 to 42.51, log 62.73 to 62.88 against 51.97
to 52.21, the inverse normal 55.88 to 57.58 against 50.61 to 50.87.

What it did not establish: what the bench's published ratios become after the correction (only
the corrected run says that); anything on mac-m4max, where this was not run; why the call costs
what it costs; why the sorted form's figures are what they are for the pricer's own draws or for
any other kernel; the other author's figure on their hardware. And, from the logins: the normal
CDF's spread is set by the one run with a login inside it, and this run does not establish what
that spread is without it.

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

Added after the run: (2026-12-02) the run and its result. It ran on linux-zen1 on 2026-12-01 in
the window of entry 1's addition: step 0 from 20:07:09Z to 20:07:12Z, then its 41 runs from
20:19:33Z to 22:24:56Z; every step exited 0. Step 0's two self-tests gave measure.sh lines that
agree but for times, load and frequency, by the runner's log, which is not in the repository (the
self-tests wrote no committed file), so the run went on. The benches are the reported run's own
binaries in its 8bb2116 export, and every file's `commit` line is 8bb2116; the wrapper is from
the export of b61e52b, as each file's `tool_commit` line says. Each binary's sha256 was the
registered one before and after every step, by the runner's log, which is not in the repository;
in the repository, each of the 36 wrapped files' own `wrapped_sha256` line gives the registered
hash of its binary. None of the 36 wrapped files' counts was multiplexed. The 41 files, 36
wrapped and 5 plain twins, are in `results/linux-zen1/counters/`, with the summary
`results/linux-zen1/counters/branch-counts-summary.txt`, whose tables give every figure below.

Each prediction against its figure, in the order written above, as the summary's predictions
table judges it:
- The inverse normal, scalar, 0.25 to 0.40 misses a value: 0.164. Missed. Lanes-4, below 0.01:
  0.000116. Held. The scalar counts were taken on the bench's form with the pointer call, one
  call a value, so they describe the earlier `simd-math` rows timed in that form and not the
  rows of registration 5.
- simd-european, scalar, 0.25 to 0.45 misses a path step: 0.304. Held. Lanes-4, below 0.02:
  0.00112. Held.
- simd-barrier-onestep, scalar, 0.3 to 0.8: 0.334. Held. Lanes-4, below 0.02: 0.00331. Held.
- aad1-barrier.price (smoothed), 0.3 to 0.9: 0.317. Held. aad8-barrier.price (one-step), 0.3 to
  0.9: 0.328. Held. Neither more than 1.5 times the other: 1.037. Held.
- The sweep, as tape minus tape-record: on aad1-barrier, 0.01 to 0.06 misses a path step: -0.0591
  (0.361 in tape against 0.420 in tape-record). Missed. The difference was negative, so tape minus
  tape-record does not isolate the sweep on that workload. On aad4-asian12, 0.04 to 0.15: 0.0781.
  Held; the same subtraction gives it, and on aad1-barrier that subtraction does not isolate the
  sweep.
- aad4-asian12 IPC: price 0.8 to 1.3: 1.247, held; hand 0.8 to 1.3: 1.241, held; tape-record 1.0
  to 2.0: 1.770, held; tape 1.0 to 2.0: 2.058, missed.
- The cross-check within 0.5% on every variant: held on all 18, the largest difference 0.283%
  (the inverse normal, scalar).
- The wrapper's cost under 1% of the bench's mean time "on all four twins": held, as the
  registered script judges it, signed (the wrapped run's mean time less its plain twin's, over
  the twin's). On the scalar inverse normal the wrapped run's mean time was 3.39% below its plain
  twin's, and its cycles 1.135% below; the plain twin's cv was 4.40%, its first repetition taking
  18.011 ms against 16.33 to 16.49 ms for the other four. So this test does not bound the
  wrapper's cost to 1% on that kernel. Why the two differ is not established. The others, wrapped
  against plain in mean time: simd-barrier-onestep, scalar, -0.03%; aad4-asian12 tape -0.81%;
  aad1-barrier tape +0.16%; the AVX2 build's aad4-asian12 price +0.03%. Five twins were judged
  where the entry says "all four twins": the addition on the AVX2 build's `aad4-asian12` adds one
  plain twin, `br-plain-aad4-asian12-avx2-price-r3`, and says that the figures above apply to its
  four variants as to the others and that none of it changes a figure or a prediction above.
- The AVX2 build's aad4-asian12 IPC: price 0.7 to 1.2: 1.015, held; hand 0.7 to 1.2: 1.002, held;
  tape-record 0.9 to 1.8: 1.640, held; tape 0.9 to 1.8: 2.003, missed.
- R between 30 and 90 cycles a path step: 59.40. Held, as registered; two of its terms, I (55.66)
  and E (44.74), are the published rows timed through the per-value pointer call, so R rests on
  that call as those rows include it (with c_I 5.52 and c_E 2.33, entry 1's measure of it; P
  170.20). Its term G, 18.2462 (18.25 to two places), is the figure of the published
  `simd-math.philox-scalar` row over its five repetitions together, whose cv is 93.1% and which
  `RESULTS.md` says is not a scalar row (the compiler vectorised its loop 4 values wide); with G at
  that row's fastest repetition, 6.5778, R is 71.068, and at its slowest, 47.6428, R is 30.003, so
  the registered range of 30 to 90 holds across them, at the slowest by 0.003 cycles. The file's
  `perf_cycles` counts the whole run and has no value for one repetition: G at a repetition is G
  scaled by that repetition's manual time over the mean of the five.

The summary's table: 43 rows, 39 held, 4 missed. The four missed: the scalar inverse normal's
misses, 0.164 a value (0.25 to 0.40); the aad1-barrier sweep, -0.0591 a path step (0.01 to 0.06);
aad4-asian12 tape's IPC, 2.058 (1.0 to 2.0); the AVX2 build's tape IPC, 2.003 (0.9 to 1.8). The
wrapper's cost is among the 39 held only as the script judges it, signed.

The counts a call, per value or path step (misses, branches, instructions, miss rate, IPC and
cycles of every variant) are the summary's first table; this page does not repeat them.

What happened during the run. The logins described in entry 1's addition
(`docs/window-linux-zen1-20261201.txt`) fell in this entry's steps as follows, 26 in all, none in
step 0: the scalar simd-european run at 5 repetitions (20:20:12Z to 20:20:23Z), one, at
20:20:15Z; the scalar simd-barrier-onestep run at 1 repetition (20:20:32Z to 20:24:48Z), four,
20:21:15Z to 20:24:16Z; its lanes-4 run at 1 (20:24:50Z to 20:27:38Z), three, 20:25:16Z to
20:27:17Z; its scalar run at 5 (20:27:40Z to 20:37:24Z), eight, 20:28:17Z to 20:35:19Z;
aad1-barrier price at 1 (20:42:47Z to 20:50:18Z), one, 20:45:55Z; tape-record at 1 (20:50:19Z to
20:58:22Z), 20:55:56Z; tape at 1 (20:58:23Z to 21:06:39Z), 21:05:56Z; aad8-barrier price at 1
(21:06:41Z to 21:16:18Z), 21:15:56Z; aad1-barrier price at 3 (21:18:28Z to 21:26:36Z), 21:25:56Z;
tape at 3 (21:35:52Z to 21:45:28Z), 21:35:57Z; aad8-barrier price at 3 (21:45:30Z to 21:56:34Z),
two, 21:45:57Z and 21:55:57Z; the plain twin of the scalar simd-barrier-onestep (22:04:11Z to
22:13:55Z), 22:05:57Z; the plain twin of aad1-barrier tape (22:14:44Z to 22:24:21Z), 22:15:58Z.
So 13 of the entry's 41 steps had a login inside them, and of the 26 logins that fell in the
entry's steps, 8 fell in the wrapped scalar simd-barrier-onestep run at 5 repetitions. Each
count's scope is the bench's own process and those it starts, user space only (each file's
`branch_counters` section), so by the entry's terms no outcome changes.

What it did not establish: the registration's list above (which branch mispredicts; that the
misses cause any part of a time difference; the hard indicator's branches; the sweep before its
straight-line change; anything on mac-m4max, whose counters cannot be read without privileges);
how R divides among its parts, and anything of the `release` build's R. And, from the logins:
whether a login touched the times or cycles of the steps it fell in, the two plain twins among
them.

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

Added after the run: (2026-12-02) a correction to this entry's sentence above that says seed 271828
"has never been run on this table". That is true of the tool: `aadp_barrier_bias_report` had not
run on that seed. It is not true of the table's figures. Measured run 1,
`references/measured_results.csv` (committed on 2026-10-31 (UTC) at 32dd5e1 and on `main` of this
repository on the hosting service from 2026-11-11, in the push that started CI run 43062491881;
either date is before this entry's registration), holds at this seed in 64 batches the
rows CB095.value, CB095.delta, DB095.value and DB095.delta, and this entry's run reproduces them
to every printed digit, value and SE: they are the bridge's value and delta and one-step
survival's value and delta. So 4 of the entry's 7 unbiased legs were already known when it was
registered, and the bridge on the discrete contract, -121.19 SE, follows from those rows by
arithmetic (CB095.value's estimate and SE against O5). New at this seed were the sampled
crossing's rows, the hard indicator's rows and the smoothed rows. The committed sentence above is
not edited.

Added after the run: (2026-12-02) the run and its result. It ran on linux-zen1 on 2026-12-01
from 22:25:57Z to 22:27:49Z, the last of the window of entry 1's addition, and exited 0. The
report is the one built from the export of b61e52b, and the file's `commit` line is b61e52b.
4,194,304 paths in 64 batches, seed 271828, 2 threads pinned to cpus 4 and 6. The file is
`results/linux-zen1/barrier-bias-20261201T222557Z.txt`.

The verdict, by the rule: 9 expectations, 0 failed, critical t 3.4178 (Bonferroni over 9 at a
family-wise alpha of 0.01, 64 batches): every-expectation-holds. 4 of its 7 unbiased legs were
already known: the bridge's value and delta and one-step survival's value and delta are, to every
printed digit, the rows CB095.value, CB095.delta, DB095.value and DB095.delta of
`references/measured_results.csv`, committed at this seed in 64 batches on 2026-10-31 (UTC) at
32dd5e1 and on `main` of this repository on the hosting service from 2026-11-11 (CI run
43062491881), either date before this entry's registration;
the biased leg of the bridge on the discrete contract follows from those rows by arithmetic (see
the correction above). New at this seed: the sampled crossing's value (unbiased) and
delta (measured), the hard indicator's value (unbiased), its delta against the naive limit
(unbiased) and against O6 (biased), and the smoothed rows (measured).

Bias over SE, value and delta, as the file's table gives them:

| treatment | against | value | delta |
|---|---|---|---|
| bridge, continuous contract | O7, CB095.delta | -0.74 (unbiased, holds; published row) | -0.55 (unbiased, holds; published row) |
| sampled crossing, hard | O7, CB095.delta | -0.71 (unbiased, holds) | -1,824.13 (measured) |
| one-step survival | O5, O6 | -0.64 (unbiased, holds; published row) | -1.09 (unbiased, holds; published row) |
| hard indicator | O5, O6 | -0.64 (unbiased, holds) | -1,421.21 (biased, holds) |
| hard indicator, delta against the naive limit | O5, DB095.naive | -0.64 (measured) | -1.23 (unbiased, holds) |
| bridge on the discrete contract | O5, O6 | -121.19 (biased, holds; from published rows) | 51.19 (measured; from published rows) |
| smoothed, half-width 0.005 S0 | O5, O6 | -5.25 (measured) | 1.07 (measured) |
| smoothed, half-width 0.01 S0 | O5, O6 | -19.01 (measured) | 8.45 (measured) |
| smoothed, half-width 0.02 S0 | O5, O6 | -70.80 (measured) | 41.01 (measured) |

Every row is priced on the same paths, so the four unbiased value legs (-0.74, -0.71, -0.64 and
-0.64) are one draw, not four confirmations.

Each prediction against its figure, in the order written above. 4 of its 7 unbiased legs were
already known (above), so the verdict was in part foreseeable from published rows:
- The verdict "every-expectation-holds": every-expectation-holds. Held.
- The smoothed value at 0.005 S0, -7.6 to -1.4: -5.25. Held.
- At 0.01 S0, -22.9 to -10.5: -19.01. Held.
- At 0.02 S0, -79.4 to -44.4: -70.80. Held.
- "About quadratic in the width", bias(0.02) / bias(0.01) between 3.0 and 4.5: 3.61 as a ratio of
  the biases, 3.72 as a ratio of the biases over SE; inside the band. Held, as the band only: a
  quadratic law gives 4, and this run does not establish it.
- The bridge on the discrete contract, -135 to -80: -121.19, inside. Not counted as a prediction:
  its figure follows by arithmetic from rows published before the registration.
- The hard indicator's delta against O6, -2,100 to -1,100: -1,421.21. Held: inside the range both
  as first written (-1,830 to -1,100) and as widened.

6 held, none missed, of the predictions counted; 4 of its 7 unbiased legs were already known, and
the range for the bridge on the discrete contract is not counted.

What happened during the run. Of the logins described in entry 1's addition
(`docs/window-linux-zen1-20261201.txt`), one fell in this run, at 22:25:58Z, a second after it
began. The report is not timed: its tables are `timing no`.

What it did not establish: the registration's list above (anything under Euler steps or local
volatility, any other contract or barrier distance; and a pass of an unbiased row is a failure to
detect a bias at this N, not a proof that there is none). At this N a pass rules out only a bias
larger than about 0.0145 in value (t times the bridge value's SE, 3.4178 x 0.00423). And that the
smoothed bias is quadratic in the width.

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

Added after the run: (2026-12-02) a correction to the paragraph of 2026-11-28 above that begins
"what was run and seen before this page was public", which says "Entry 3 never ran on its seed".
That is true of the tool, which had not run on seed 271828. It is not true of the figures: 4 of
entry 3's 7 unbiased legs, the bridge's value and delta and one-step survival's value and delta,
were already in this repository at that seed before entry 3 was registered
(`references/measured_results.csv`, committed on 2026-10-31 (UTC) at 32dd5e1 and on `main` on the
hosting service from 2026-11-11, CI run 43062491881; either date is before that registration),
and the bridge on the discrete contract follows from them, as the correction under entry 3 says. The committed sentence is not edited.

Added after the run: (2026-12-02) when this page became public. The registrations of entries 1 to
4 first reached the public repository in the push of 2026-12-01T17:22:52Z, which started CI run
46702470231 (created at 17:22:56Z), 2 h 42 min before the window began at 20:05:07Z by pausing
the host's scheduled timers (`docs/window-linux-zen1-20261201.txt`); the times given with each
commit above are commit times, not times of publication.

Added after the run: (2026-12-02) the run and its result. It ran once on linux-zen1 on
2026-12-01, from 22:24:58Z to 22:25:55Z, in the window of entry 1's addition, and exited 0. The
binary is the reported run's own `aadp_bench_aad` of its 8bb2116 export, whose sha256 was the
registered one before and after the step, by the runner's log, which is not in the repository;
the file's `commit` line is 8bb2116, and the file records no hash of its binary. The file is
`results/linux-zen1/lw-worst-20261201T222458Z.txt`, beside the first.

Validity, applied to both files alike. The rerun: the cv of every variant's manual time over its
3 repetitions is under 1% (price 0.36%, tape 0.32%, tape-skip 0.15%, tape-record 0.18%, hand
0.57%, central bumps 0.08%, forward bumps 0.17%); the price's mean is 0.1291 ms; the central
bumps' mean, 26.61 ms, is 206.0 times it, 2.51% over 201 times, and the forward bumps', 13.40 ms,
103.8 times, 2.74% over 101 times. Both bump terms are outside 2%: the rerun is not sound. The
first file: its price's cv is 22.82%, and its bumps take 56.9 and 28.5 times its price: it is not
sound.

Each prediction against its figure, in the order written above. The ranges for the price, tape
over price and hand over price were derived from the first file's figures, which had been read
when they were written (below):
- The rerun is sound: missed (the two bump terms).
- The price's mean between 0.120 and 0.145 ms a call with its cv under 1%: 0.1291 ms, cv 0.36%.
  Held.
- Both bumps within 2% of their pricings: 2.51% and 2.74%. Missed.
- Tape over price between 80 and 100, near 91, well outside 32 to 33: 93.1. Held. The file
  fails the rule on the bump term alone (2.51% and 2.74% against 2%), and the price and the tape
  variants were steady (cv 0.36% and 0.32%): the multiple it measures is well outside 32 to 33.
- Hand over price between 2.0 and 2.5: 2.38. Held.

3 held, 2 missed. The first prediction, that the rerun is sound, is one of the two missed, on
the bump term. The three that held are ranges, for the price, for tape over price and for hand
over price, and each was derived from the first file's figures, as the registration's own
arithmetic shows (the first file's tape against a pricing inside its bumps gives 91): the first
file had been read when they were written.

A pricing inside the bumps, mean over 201 and over 101 pricings: in the first file 0.1324 and
0.1317 ms, in the rerun 0.1324 and 0.1327 ms, against the rerun's price alone at 0.1291 ms. Why a
pricing inside the bumps takes longer than the price alone is not established.

The rule, applied by its terms. The rerun is not sound, so both files are published, no ratio
of either is read beside Hogan's 32 to 33 as a sound comparison, and there is no third run; the
generated tables read the rerun as the latest `lw-worst` file of linux-zen1, and the first stays
in the repository and in the Files table. The rule's text for an unsound rerun named a slow
price: "the pages say that the slow price reproduces". The price was not slow: the rerun's price
took 0.1291 ms a call with a cv of 0.36%, inside the range registered for it, which was derived
from the first file's figures, and the rerun fails on its bumps alone. So no page says that the
slow price reproduces, and the rule is applied by its terms. Why the first file's price was slow
is not established.

What happened during the run. No login described in entry 1's addition
(`docs/window-linux-zen1-20261201.txt`) fell in this step; the nearest were at 22:15:58Z and
22:25:58Z.

What it did not establish: the registration's list above (why the first run's price was slow;
anything on mac-m4max); and why the rerun's bumps exceed 201 and 101 pricings by more than 2%.

## 5. The corrected SIMD bench: three scalar forms of each math kernel (linux-zen1 and mac-m4max)

Of this entry's 22 predictions and expectations, 11 are blind and 11 are not ("What was already
known", below). Their outcomes are reported in those two groups, never as one total. A prediction
is counted once, though it may be judged on several rows, and the unchanged rows and the measured
build's record count once each, though each host's summary reports them.

What it asks. Registration 1 found that `aadp_bench_simd` at 8bb2116 times each math kernel's
scalar side through a function pointer, one call a value (`bench/simd_bench.cpp` at 8bb2116,
lines 432 to 443), and that removing the call moves exp, log and the inverse normal by more than
twice their spread (`results/linux-zen1/iteration/simd-call-summary.txt`, table
`report_simd_call_verdict`); the normal CDF is within it by the rule's letter, with its spread
set by one run during which a login took place. Under that entry's rule the bench is corrected
and every `aadp_bench_simd` row is measured again on both hosts at one commit. This entry says
how.

The change. `bench/simd_bench.cpp` alone, in the commit that makes it (named below as the bench
commit); nothing else that a reported figure times changes, which
`scripts/check_measured_sources.py` holds from the bench commit on: its table lists
`bench/simd_bench.cpp` as changed under this entry (class `remeasure-pending`, the hosts that
wait named) and every other measured file as at its measured commit. For each of exp, log, the inverse normal and the normal CDF, the scalar side becomes three
rows over the same inputs in the same order:
- `simd-math.<kernel>-novec`: an array loop calling the kernel directly, with vectorising,
  interleaving and unrolling switched off by loop pragmas; the diagnosis's `scalar-inline` form.
  What `novec` means, exactly: one value at a time with the loop transformations off (the loop
  is not vectorised, interleaved or unrolled across values); the compiler's packing inside one
  value's arithmetic is as the build makes it, and the record below says where it is (in the
  record made before this entry, the normal CDF on both hosts, and on linux-zen1 the copy of
  each Philox block's four words in `philox-novec`).
- `simd-math.<kernel>-plain`: the same loop with no pragma, as the compiler makes it, vectorised
  or not; the diagnosis's `direct` form.
- `simd-math.<kernel>-indirect`: the loop of the rows published until now, one call a value
  through a function pointer, kept so that the call is measured on both hosts at one commit. No
  verdict rests on it.
The name `simd-math.<kernel>-scalar` is not used again for these four kernels. Before timing,
each run checks and records that the output of `novec` and of `plain` is the scalar kernel's, bit
for bit, over all 2^20 values (`check <kernel>-novec-bits`, `check <kernel>-plain-bits`), beside
the lane checks as before; with `--aadp-require-valid` a failed check exits 9 and the step's file
is not a result. Philox's scalar side gets the same treatment. The row published as
`philox-scalar` times `PhiloxScalar`, whose block loop the compiler vectorised 4 wide on
linux-zen1 (see "Seen before this entry"), so a row of that loop cannot be named scalar. It
becomes `simd-math.philox-plain`, the same code with no pragma, and `simd-math.philox-novec` is
added: the same block loop with the three pragmas, checked bit for bit against `PhiloxScalar`'s
output before timing (`check philox-novec-bits`). Its call of the generator carries Clang's
statement attribute `[[clang::always_inline]]`, because Clang, left alone, inlines the generator
into `PhiloxScalar`'s loop and not into this one, and the two rows must differ in vectorising
alone. The name `philox-scalar` is retired with the
four kernels' names. The lane rows, the pricing rows, `PhiloxScalar` and xoshiro256++ are the
same code as at 8bb2116.

The builds. One commit for both hosts. The commit the linux-zen1 window exports is the run's
commit, and the mac-m4max night runs that same commit, from an export of it; it is the commit in
every file's `commit` line. If `bench/simd_bench.cpp` changes after the window, both hosts run
again. On linux-zen1 the `release-avx2` preset (AVX2, 4
lanes); on mac-m4max the `release` preset (NEON, 2 lanes); the same compiler and flags as the
published files' headers give. The flags are those of the presets at 8bb2116: the record below is
made by a second compile, never by a flag of the measured build. A second build of the same
commit and preset, with two flags added on the configure line, gives three rows of its own
("The second build", below).

The vectorisation record. From each host's measured build, `scripts/simd_vectorisation_record.py`
compiles `bench/simd_bench.cpp` once more with the build's own command (from its
`compile_commands.json`) and these arguments added, which ask the compiler's front end for its
optimisation record: `-Xclang -opt-record-file -Xclang <file> -Xclang -opt-record-format -Xclang
yaml`. It refuses unless the object it makes is the measured object byte for byte. With these
arguments the object was the same byte for byte on both hosts' compilers before this entry, for
the file before the bench commit and for the changed file (see "Seen before this entry"). The
driver's flag `-fsave-optimization-record` is not used: on mac-m4max it adds debug sections to the
object, and the object differs. The script reads the record for every timed scalar loop: each
kernel's `novec`, `plain` and indirect loop, `philox-novec`, `philox-plain` and the xoshiro256++
loop. For each it gives whether the loop was vectorised, at what width, and whether the calls in
its function were inlined. It compiles `src/pricer/pricer.cpp`, the scalar pricer that the
pricing rows named scalar run, in the same way, and refuses unless that object too is the
measured one byte for byte. From that unit it lists only the loops the record reports
vectorised, by function, line and width, or the one line that there are none. It reads both of
the compiler's vectorisers: beside each loop's line, and for the pricer's unit, it lists by
function and source line every place where the straight-line vectoriser packed operations into
vector ones, in the loop's functions and in the calls of the project's code the loop leaves out
of line, or the one line that there is none. It writes one file
a host, `results/<host>/records/simd-vectorisation-<stamp>.txt`, naming the commit, the host,
and the sha256 of the bench binary and of both objects. The binary's sha256 must equal the one in
that host's step record, `results/<host>/records/simd-rerun-steps-<stamp>.txt`, where the runner
writes the bench binary's sha256 taken before the first step and after the last. Every row of
this run named `novec`, `plain`, `indirect` or `scalar` is published with its loop's line of that
record, and every pricing row named scalar with the pricer table's line. If a second compile does
not reproduce the measured object on a host, that host has no record. Its `novec` and `plain`
rows, Philox's included, are not published; on linux-zen1 the figures seen for them are not
judged against them, and no prediction that reads one of them is judged. RNG-4's and RNG-1's
verdicts and SIMD-1's kernel ratios over `novec` and over `plain` on that host are not judged,
and each says why. What reads no `novec` or `plain` row is given as before: the ratio over one
lane, the `indirect` rows against the figures seen and the predictions of `indirect` against the
published rows. A record that says a `novec` loop is vectorised, or whose binary sha256 is not
the step record's, is refused, with the same consequences. If the measured build's record shows
`aadp::Philox4x32_10` not inlined into `philox-novec`'s loop all the same, the row is published
with that line, and RNG-1's sentence says so. Records of the same kind, made from the 8bb2116 builds of both hosts, are committed
before this entry, so that the rows published until now can be read with what the compiler did
with each of their loops.

The run, on each host, in this order, from the export's root, through its `scripts/run_bench.sh`
(on linux-zen1 measure.sh pinned to cpu4, cpu5 meant idle; on mac-m4max measure.sh under the hold,
with the system's media-analysis daemons held stopped and the project sessions frozen, and the
rule below), reportable, with the batches and repetitions of the published files:

```sh
S=build/<preset>/bin/aadp_bench_simd
scripts/run_bench.sh $S simd-european --aadp-workload=simd-european --aadp-require-valid --batches=20 --repetitions=5
scripts/run_bench.sh $S simd-asian252 --aadp-workload=simd-asian252 --aadp-require-valid --batches=5 --repetitions=5
scripts/run_bench.sh $S simd-barrier-onestep --aadp-workload=simd-barrier-onestep --aadp-require-valid --batches=10 --repetitions=5
scripts/run_bench.sh $S simd-math --aadp-workload=simd-math --aadp-require-valid --batches=50 --repetitions=5
for k in exp log inverse-normal normal-cdf; do
  for v in novec plain indirect lanes-1 lanes-<max>; do
    scripts/run_bench.sh $S simd-math-$k-$v --aadp-workload=simd-math --aadp-require-valid --batches=50 --repetitions=5 "--benchmark_filter=^simd-math\.$k-$v/"
  done
done
for k in philox-novec philox-plain philox-lanes-1 philox-lanes-<max> xoshiro256pp-scalar; do
  scripts/run_bench.sh $S simd-math-$k --aadp-workload=simd-math --aadp-require-valid --batches=50 --repetitions=5 "--benchmark_filter=^simd-math\.$k/"
done
```

`<preset>` is `release-avx2` and `<max>` 4 on linux-zen1, `release` and 2 on mac-m4max: 29 steps
a host from this build, then the three steps of the second build below: 32 steps a host. Then
the record above, from the same build, and the second build's record.

The second build. On each host, a second build of the run's commit and preset, from the same
export, with the compiler's two vectorisers switched off on the configure line and no file
changed (`<j>` is 2 on linux-zen1 and 4 on mac-m4max):

```sh
cmake --preset <preset> -B build/<preset>-vectorisers-off "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG -fno-vectorize -fno-slp-vectorize" "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -fno-vectorize -fno-slp-vectorize"
cmake --build build/<preset>-vectorisers-off -j <j>
```

`-O3 -DNDEBUG` are the presets' own release flags; the two flags follow them. On mac-m4max each
configure, the first build's and this one, also gives `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` and
a `-DFETCHCONTENT_SOURCE_DIR_<NAME>` for each of the five pinned dependency sources, as the builds
of 2026-11-18 did, so that nothing is downloaded in the night: those arguments name local copies
of the pinned sources and change no flag, and each step's file is held to its stamped `cxx_flags`
line. The header key
`cxx_flags` of this build's files reads the first build's followed by `-fno-vectorize
-fno-slp-vectorize`: on linux-zen1 `-ffp-contract=off -DHWY_COMPILE_ONLY_STATIC -march=x86-64-v3
-maes -mpclmul -O3 -DNDEBUG -fno-vectorize -fno-slp-vectorize`, on mac-m4max `-ffp-contract=off
-DHWY_COMPILE_ONLY_STATIC -O3 -DNDEBUG -fno-vectorize -fno-slp-vectorize`. Every other key of the
build (`compiler_id`, `compiler_version`, `build_type`, `simd_cmake_target`, `simd_target`,
`commit`) reads as the first build's: `cxx_flags` is the one key that tells the two builds'
files apart. From it, after the 29 steps, the scalar row of each pricing workload, by filter:

```sh
V=build/<preset>-vectorisers-off/bin/aadp_bench_simd
scripts/run_bench.sh $V simd-european-scalar-vectorisers-off --aadp-workload=simd-european --aadp-require-valid --batches=20 --repetitions=5 "--benchmark_filter=^simd-european\.scalar/"
scripts/run_bench.sh $V simd-asian252-scalar-vectorisers-off --aadp-workload=simd-asian252 --aadp-require-valid --batches=5 --repetitions=5 "--benchmark_filter=^simd-asian252\.scalar/"
scripts/run_bench.sh $V simd-barrier-onestep-scalar-vectorisers-off --aadp-workload=simd-barrier-onestep --aadp-require-valid --batches=10 --repetitions=5 "--benchmark_filter=^simd-barrier-onestep\.scalar/"
```

The step record names this binary too, with its sha256 before the first of the three steps and
after the last. After the run, the record script compiles the pricer's unit of this build in the
same way (`--unit src/pricer/pricer.cpp --unit-object
CMakeFiles/aadp_pricer.dir/src/pricer/pricer.cpp.o --build build/<preset>-vectorisers-off
--binary bin/aadp_bench_simd --binary-sha256 <its sha256 in the step record> --commit <the run's
commit> --host <host>`), refuses unless that object is this build's byte for byte, and writes
`results/<host>/records/unit-vectorisation-pricer-<stamp>.txt`. The three rows are published only
if that record shows no vectorised loop and no straight-line packing in the pricer's unit, each
with that record's line; if
not, they are absent from the pages, which say why. On every page they are named
`<workload>.scalar, vectorisers off`, from their file's `cxx_flags`, and the first build's
pricing rows named scalar `<workload>.scalar, as built`; no page gives either without its words.
No verdict rests on them. They time the same scalar pricer with neither vectoriser at work: a
pricing baseline with no vectorised loop, beside the one as built.

Two hosts, two dates. The linux-zen1 steps run in a window of their own; the mac-m4max steps run
on a later night, with other owed steps of that host. The linux-zen1 rows of this binary are
replaced when that window's files are committed, and the mac-m4max rows when the night's files
are; until then each host's published rows of this binary carry the results pages' note that
they wait for this run, and `scripts/measured_sources.csv` names the hosts that wait. Every row
of this binary that a page shows for a host then comes from this run on that host, none from
8bb2116 beside or in place of it. The files of 8bb2116 stay in the repository, moved to
`results/<host>/replaced/` when that host's new files are placed; the results pages say once that
those rows were replaced, why, and where the earlier files are.

The figures. For every per-kernel file, cycles a value (or a byte, for Philox and xoshiro256++)
as the published files have them: `perf_cycles` / (5 x 50 x the values or bytes a call); for
every row, the manual time a call (the mean over 5 repetitions) and its cv. Every SIMD-1 ratio is
computed as the published ratios were, which `BENCHMARKS.md` gives by hand: the mean manual time
a call of the scalar side over that of the widest lanes (or of one lane over the widest, for the
one-lane ratio), for a kernel from the unfiltered `simd-math` file, for a pricing workload from
that workload's own file. The one ratio that cannot come from one file is the pricing ratio over
the second build's scalar row (below), which takes the widest lanes from the first build's file.
The summary computes each ratio so, and a page takes it from the summary, so that the two cannot
show two different speedups.

Steadiness. A row of this run whose cv is 5% or more is named unsteady in the run's summary
(below) and is published with its cv beside every figure a page takes from it. No row is run
again for being unsteady. A verdict that reads cycles from such a file is judged as registered,
and its sentence gives the cv. 5% is the line the results pages use for every timing row of
every binary. It was set after the published rows were seen: among the published rows of this
binary, none has a cv between 2.6% and 13.8%. On linux-zen1 eight published timing rows have a cv
of 5% or more, and six of them are of this binary: the five per-kernel rows named under the
unchanged rows below, and `exp-scalar` in the unfiltered `simd-math` file. On mac-m4max none has.

Figures already seen, on linux-zen1. The diagnosis of registration 1, another binary built from
the same loop sources, measured all three forms on this host, five runs each; its medians, in
cycles a value (`results/linux-zen1/iteration/simd-call-summary.txt`, table
`report_simd_call_kernels`): `indirect` 44.61, 62.80, 56.30, 126.98; `direct` 19.15, 24.08,
50.66, 123.47; `scalar-inline` 42.28, 52.03, 50.78, 123.68 (exp, log, inverse normal, normal
CDF). Those figures are not predictions: they were seen. This run's `<kernel>-indirect`,
`-plain` and `-novec` per-kernel rows should reproduce them within 5%. The band: in the
diagnosis the five runs of a form spread by up to 3.03% of their median (`indirect_range`, the
inverse normal), and its `indirect` medians lay within 1.82% of the published rows of two weeks
earlier (`drift`, log); their sum, rounded up, allows for this binary's other layout of the same
loops. A row outside is reported as outside. Also seen there, from the diagnosis binary's code:
its `direct` loop was vectorised for exp and log and not for the inverse normal and the normal
CDF, and both its array forms called the normal CDF out of line, one direct call a value. The
record of a build of the changed file said the same of this binary's loops on both
hosts before this entry (see "Seen before this entry"). The measured build's record is reported
as it reads, and where it differs from that, it is reported as differing.

Predictions: on mac-m4max, where none of the three forms has been timed, and for Philox and the
second build on both hosts. Two rows of this run on
one host count as equal when they differ by less than their band: 3% of the larger figure, or
twice the larger of their two cvs, whichever is wider. A direction is predicted only where there
is a reason for it.
- `<kernel>-indirect` reproduces the published scalar row of the same kernel (the same loop, one
  call a value) within 3%, for exp, the inverse normal and the normal CDF, whose per-kernel files
  are published. Log has no published per-kernel scalar file on this host, so no figure is
  predicted for it.
- `novec` takes fewer cycles a value than `indirect`, by more than their band, for exp, log and
  the inverse normal: the call through the pointer and the reloads around it are removed, and the
  kernel is inlined into the loop (for the inverse normal, all but one helper, which the record
  shows left out of line).
- For the normal CDF no direction is predicted between `novec` and `indirect`. Both loops keep an
  out-of-line call of the kernel for each value (in `novec` a direct one), and on linux-zen1 the
  diagnosis's two forms differed by 2.6%, inside that host's spread.
- `plain` takes fewer cycles a value than `novec`, by more than their band, for each kernel whose
  `plain` loop the record shows vectorised (exp and log in the record made before this entry);
  for the others, the inverse normal and the normal CDF, `plain` equals `novec`, since the two
  loops do the same scalar work for each value. A `plain` loop that the record shows vectorised in some of its
  copies and not in others (`in_part`) counts as neither: no prediction is judged for it, and no
  ratio over it is given.
- Philox, on both hosts, with the same pair band. On linux-zen1 `philox-novec` takes more cycles
  a byte than `philox-plain`, by more than their band, since `plain`'s loop is vectorised 4 wide
  there. On mac-m4max the two are equal within it if the record shows `plain` not vectorised
  there, as the record made before this entry did, and the generator inlined into both loops:
  the two loops then do the same work one block at a time. Otherwise no direction is predicted there.
- The second build's three rows, each against the first build's row `<workload>.scalar` of the
  same workload in this run, with the same pair band. On mac-m4max, `simd-european` and
  `simd-asian252` are equal: the compiler's record of the first build's pricer unit shows its
  vectorised loops only in `Price`'s batch statistics after the paths (`runner.hpp` lines 103 and
  105, `tolerance.hpp` line 47), run once a call, and the other vectoriser only outside the path
  loop, so their path loops are the same code in both builds. A row outside the band is reported
  as a finding. For `simd-barrier-onestep` on mac-m4max no direction is predicted, and the path
  loop's code is not the same in the two builds: the second build also turns off the
  straight-line packing, which the first build's normal CDF uses, and the barrier's path calls
  the normal CDF at every one of its 156 steps. On linux-zen1 the
  vectorised loop is the per-step draw loop (`draws.hpp` line 39, 4 wide), which draws a path's
  uniforms four steps at a time, one Philox block a step. A path of one step never enters its
  4-wide part: `simd-european`, one step, is equal; what else the second build loses in its
  path loop is the other vectoriser's work in Philox's rounds (`philox.hpp` line 52), a few
  operations of one block a path. A path of 252 steps draws all 252 in 63 passes
  of 4: `simd-asian252` takes longer in the second build, by more than the band; the size
  expected is about 5% to 20%, since a step's draw is a minority of its work beside an inverse
  normal and an exp (50.78 and 42.28 cycles a value in the diagnosis's `scalar-inline` form).
  `simd-barrier-onestep`, 156 steps in 39 passes of 4, takes longer by more than the band, by an
  expected 3% to 20%: each step also takes a normal CDF (123.68 cycles a value there), which
  dilutes the draws, and whose combined straight-line code the second build loses as well. The
  direction is judged; a figure outside the expected size is reported as outside it.
A miss is a prediction on the wrong side, or two rows predicted equal that differ by more than
their band; it is reported as missed.

The rows whose code does not change: every pricing row, every lane row, `philox-plain` (published
as `philox-scalar`, its predecessor) and `xoshiro256pp-scalar`. On each host the new figure should reproduce the published one within 3% when the published
row's cv is under 1%, and otherwise within twice its cv or 3%, whichever is wider; each figure the
pages read from the row (manual time a call; cycles a value or byte for a per-kernel file) is
held to its row's band. The reasons: registration 1's validity rule allowed 3% between a new run
and a published row, and its `drift` came out between -1.82% and +1.15%; on mac-m4max the
withdrawn first runs of 2026-11-18 and their reruns of 2026-11-26 differ by 0.4% or less in
cycles a value (`docs/NOTES.md`, the table of the Mac rerun, where `log-lanes-2` reads 11.01
in both). Five published linux-zen1 per-kernel
rows have a cv of 5% or more (`philox-scalar`, `philox-lanes-1`, `philox-lanes-4`,
`log-lanes-4`, `inverse-normal-lanes-4`). Their repetitions differ too much for a figure to be
reproduced, so no band is set for them, and their new figures are reported beside their new cv.
On mac-m4max two unchanged rows have no published per-kernel file, because those steps did not
run at 8bb2116 (`exp-lanes-2` and `inverse-normal-lanes-1`), so no band is set for their
per-kernel figures. A row outside its band is reported as outside, and the new figure is the one
published.

How they are judged. By `scripts/simd_rerun_verdict.py`, committed before the run. Like the two
summary scripts it takes `--write` and `--check`; `--check` exits 1 if the committed summary
differs from a recomputation in any byte. For each host it writes
`results/<host>/records/simd-rerun-summary.txt`, committed with that host's files of this run.
Its tables give:
- every unchanged row: the published figure, the new figure, their difference, the band, and
  inside or outside;
- the three forms of each kernel against the figures seen (linux-zen1) or predicted
  (mac-m4max), with each prediction's result;
- each row's cv, and the word unsteady at 5% or more;
- the record's line for each loop;
- the second build's three rows against the first build's, with each prediction's result, the
  second build's record line, and SIMD-1's two pricing ratios.
No figure of this run reaches a page by hand arithmetic.

The verdicts.
- RNG-4, "47 cycles scalar": judged against `inverse-normal-novec`'s cycles a value on each host,
  met when at or below 47.
  The target's word "scalar" means one value at a time, not vectorised. The sentence says what
  `novec` is in the words above: one value at a time with the loop transformations off, the
  compiler's packing inside one value's arithmetic as the build makes it; and it gives the
  record's lines for the loop, its straight-line sites among them, or that there are none. The
  verdict is
  given with `inverse-normal-plain` and its record in the same sentence. If the two fall on opposite
  sides of 47, the verdict is `novec`'s and the sentence gives both. The class stays `CONTEXT`.
  The sentence also says that the scalar figure published before this run was timed through one
  indirect call a value. The stretch, "9 cycles vector", is judged on the widest lane row, as
  before.
- SIMD-1: each kernel's speedup over scalar is the ratio over `novec`; the ratio over `plain`
  stands in the same sentence or cell on any host where the record shows `plain` vectorised; the
  ratio over one lane stays as before. No efficiency percentage is claimed.
- RNG-1: judged on `philox-novec`'s cycles a byte on each host, since the target's figure is a
  scalar implementation's, met when at or below the target's 3.6 cycles a byte. The sentence
  says what `novec` is in the same words, one value at a time with the loop transformations off,
  the compiler's packing inside one value's arithmetic as the build makes it; and it gives the
  record's straight-line sites for the loop, or that there are none, and whether the generator
  was inlined into it. `philox-plain` and its record line stand in the same sentence. If the
  two fall on opposite sides of the target, the verdict is `novec`'s and the sentence gives both.
- MC-4, RNG-2 and SIMD-2 are judged as before, on this run's rows.
- The pricing rows named scalar run the library's scalar pricer, `src/pricer/pricer.cpp`. The
  first build's are published with the line of the record's pricer table. MC-4's scalar
  verdicts read them, as built; if that table shows a vectorised loop on a host, MC-4's sentence
  on that host says so. SIMD-1's pricing speedups are given over both scalar baselines in one
  sentence or cell, each named: over the scalar as built (the first build's scalar row over its
  widest lanes, from the same file, as the published ratios are computed) and over the scalar
  with the vectorisers off (the second build's scalar row over the first build's widest lanes:
  two binaries of one commit, which the sentence says). A headline or summary that quotes one
  quotes the ratio over the scalar as built. Where the second build's rows are not published, the
  sentence says why and gives the ratio as built alone.
- No page explains a row of this run with counts taken from the pointer form (registration 2's
  counted runs of `inverse-normal-scalar`); a count of `novec` would be a registered run of its
  own.

What voids a step. A step that fails a check, is cut off or fails is withdrawn with its reason,
never resumed part-way, and counts as this registration's run. On linux-zen1 the withdrawal rule
of `BENCHMARKS.md` applies to every timed step as it stands, since these rows replace rows that
were held to it: a step in which cpu5, the measured core's SMT sibling, was more than 2% busy is
withdrawn. It is read from the per-CPU record the runner makes for each step, as the run of
2026-11-17 made it: every CPU's counters in `/proc/stat` before and after the step, and each
CPU's busy share between them (all time less idle and iowait, over all time). On mac-m4max the
rule for the night applies to every step as it stands. A withdrawn step's rows are absent from
the pages, and no row of 8bb2116 stands in their place. A verdict that needs one of them is not
judged and says why. The step waits for a window, or a night, asked for separately. No step is
run again within the window or the night.

Why a step is withdrawn: for these reasons and no other, each written in the step record. On
linux-zen1 a step is withdrawn, and not run again, when it exits other than 0; when it writes no
results file, or one whose stamp falls outside the step's start and end; when its file does not
say `reportable: yes`, or does not name the run's commit, the host's label, the pinned CPU
(cpu4), or the `cxx_flags` of the build it ran from (the first build's, or the second build's for
its three steps); when either per-CPU record of the step, before or after it, cannot be read, or
when cpu5 was more than 2% busy between them; when a tracked file of the export (either bench
binary, either build's `aadp_results_stamp`, `scripts/run_bench.sh`, measure.sh or the runner)
differs after the step from the run's start, which covers a bench binary whose sha256 changed;
when its file changes as the runner moves it from where `aadp_results_stamp` wrote it; and when
it is cut off. The run goes on to the next step after a withdrawn one. It stops only when a
tracked file of the export changed during a step, or when a check before a step fails: the window
no longer this run's, another process of this project at work, or a tracked file not as at the
run's start. That step is then withdrawn with the check's reason, and the steps not reached are
recorded `not-run` and stay owed. If either bench binary's sha256 before its first step and after
its last differ, the whole run is withdrawn. On mac-m4max a step is withdrawn, and not run again,
when it exits other than 0; when it writes no results file, or one whose stamp falls outside the
step's start and end; when its file does not say `reportable: yes`, or does not name the run's
commit, the host's label or the `cxx_flags` of the build it ran from; when the rule for the
night, the host's rule in `BENCHMARKS.md`, withdraws it; when it ends after the end of the
night's hold; when, between its start and its end, a daemon held stopped for the night was
resumed or a frozen session thawed, which is read after the night from the hold's logs and not by
the runner; when it is cut off; and when its bench binary's sha256 differs from that binary's
before its first step, and then every step of that binary is withdrawn and its later steps are
not run. The first build's steps are withdrawn and not run when that build fails; the second
build's, when it fails or fails its checks (its `cxx_flags` not the first build's followed by the
two flags, or its binary the same as the first build's). After a step no file of the export is
checked there but its bench binary, and no file's move. The night ends, and the steps not
started stay owed, when the time left until 3 minutes before the end of the night's hold does not
cover the next build's or step's estimate (under "Window", below), when the hold on the machine
is gone, when the machine does not settle before the first step, or when the night is cut off in
a step.

What it will not establish. Why the call costs what it costs; anything across hosts; how the
source of RNG-4's 47 was compiled; what the pricer's own call sites cost (each loop times a kernel
alone); that the rows of 8bb2116 were wrong by any stated amount (nothing here is computed from
them); which of the second build's differences from the first comes from which vectoriser, or
from which loop; anything of the second build but its three pricing rows.

Window: on linux-zen1 the 32 steps take about 64 to 74 minutes with settle, and no other step
runs in the window; both builds are made before the window. The run does not span 10:17Z, when a
nightly job of the host that is not this project's starts, and does not start within 90 minutes
after it: a launch is refused from 08:42:00Z to 11:46:59Z, so that 74 minutes and 21 of margin
end before 10:17Z. On mac-m4max both builds are made in the night, under the hold, before the
steps; the 32 steps take about 32 minutes, and the second build about 2 more, of a night whose
hold is given with its other steps. A build or step starts there only if the time left until 3
minutes before the end of the night's hold covers the estimate the runner uses for it: 40, 275,
1,500 and 80 s for the four workloads; 35 s for each per-kernel step; 5, 57 and 452 s for the
second build's three rows; 960 s for each of the two builds.

Seen before this entry. The published rows, and registration 1's committed figures above. Before
this entry was committed:
- the test suite was run on mac-m4max with the changed file; it runs `aadp_bench_simd` at 1/500
  of each workload, with 1 batch and 1 repetition, and only its check lines were read;
- on both hosts, the second compile with the record's arguments was made of the file before the
  bench commit, and `scripts/simd_vectorisation_record.py` was run on a build of the changed file
  made before its commit (the record made before this entry): each object, of the bench file
  and of the pricer's unit, was the same byte for byte with and without the record's arguments;
- that record was read for the loops named above. On both hosts it showed `plain`
  vectorised for exp and log only, 4 values wide on linux-zen1 and 2 on mac-m4max; `novec`
  vectorised for no kernel; the normal CDF, `aadp::pricer::NormalCdf`, not inlined into either
  loop; one helper of the inverse normal, `aadp::math::inverse_normal_detail::SelectForm`, left
  out of line in both; and `aadp::Philox4x32_10` left out of line in `philox-novec`'s loop and
  inlined in `philox-plain`'s. With the statement attribute on `philox-novec`'s call, the record
  made before this entry, made again with the script that reads both vectorisers, showed the
  generator inlined in both Philox loops on both hosts, and `philox-novec` not vectorised. Its straight-line sites:
  in the normal CDF (`common.hpp` line 40, `exp.hpp` line 99, and on linux-zen1 also
  `normal_cdf.hpp` line 76) for both its loops, on both hosts; on linux-zen1, the copy of each
  Philox block's four words in `philox-novec` (`constexpr_c_functions.h` line 227), and three
  sites in `philox-plain`; no other loop has one. GCC 14.2 built the changed file on linux-zen1
  without a warning; its report marks each `novec` loop and `philox-novec`'s as one it must not
  vectorise, and it vectorised no loop of the file. It showed `philox-plain`'s loop, `PhiloxScalar`'s in the closure
  published as `philox-scalar`, vectorised 4 values wide on linux-zen1 and not vectorised on
  mac-m4max; that code is unchanged since 8bb2116. Its pricer table read as the 8bb2116 builds'
  records do: on linux-zen1 the draw loop (`draws.hpp` line 39) in the path loop and two loops
  outside it vectorised 4 wide, on mac-m4max four loops outside the path loop 2 wide;
- for the second build, on both hosts: the configure line above, in a scratch folder, not built,
  whose `cxx_flags` read as given above; and the pricer's unit compiled once more with the
  record's arguments, with and without the two flags. Without them, the compiler's record also
  showed its other vectoriser at work in the normal CDF on both hosts and, on linux-zen1, in
  Philox's rounds in the path loop (`philox.hpp` line 52); with them, it held no remark of either
  vectoriser but that vectorising was not forced.
- after this entry's first commit and before the entry was published, five lines of the changed file
  were altered for the project's lint step, none of them in a timed loop or in a function that a
  timed loop calls: the function that words the scalar forms' line returns a view of its text, its
  two callers make a string of it, and one character is appended as a character. The binary's
  `bench_instruction_set` and `simd_scalar_forms` header lines and its section's `novec:` line were
  the same byte for byte before and after, from a run at the suite's size of which every other line
  was discarded. With the file as the bench commit has it, what this list names was made again on
  2026-12-02, before the entry was published: the suite on mac-m4max, of which only the check lines
  were read; on both hosts the compile with the record's arguments, each object the same byte for
  byte with and without them, and the record, made with the script as committed, which reads line
  for line as the record made before this entry, made again with the script that reads both
  vectorisers, but for the four lines that identify the commit, the source, the object and the
  binary; and on linux-zen1 GCC 14.2's build, without a warning, whose report reads as before for
  every loop of the file. The pricer's objects are byte for byte the same with and without the bench
  change on mac-m4max, as is the pricer's unit's on linux-zen1, so nothing of the second build was
  made again.
No timing figure of the changed binary was read before this entry was committed, and the second
build has not been built or run.

What was already known. Before this entry was committed, each of its predictions and
expectations was checked against every committed file at 9014aef and its history, and against
the files of the window of 2026-12-01 committed after it. The table of that search (sha256
`ebee36f96acddcc519f1c6b6ddbd14e9f088127b5de7e57693958126e47ba8c1`) and the figures computed from
earlier rows for it (sha256 `983f85566752b82bfc08a2528338cf59765c32a253e207fb2422bfc2ff11b734`)
are kept outside the repository until the run's addition prints those figures. Among the rows
they read, the linux-zen1 rows `philox-scalar`, `philox-lanes-1`, `log-lanes-4` and
`inverse-normal-lanes-4` are unsteady (cv 5% or more). Eleven are not blind:
- The three forms on linux-zen1 against the figures seen, and the diagnosis binary's loops: given
  above under "Figures already seen, on linux-zen1", from
  `results/linux-zen1/iteration/simd-call-summary.txt` and entry 1. The operation is each new
  per-kernel row over the diagnosis's median of the same form. Not blind, and the 5% was written
  with those medians in sight.
- `<kernel>-indirect` on mac-m4max: it is predicted to reproduce the published scalar per-kernel
  rows of the same loop (`results/mac-m4max/simd-math-exp-scalar-20261126T080028Z.txt`,
  `simd-math-inverse-normal-scalar-20261126T080049Z.txt`,
  `simd-math-normal-cdf-scalar-20261118T053256Z.txt`). The operation is the new row over the
  published one. Not blind, and the 3% was written with those rows in sight.
- The unchanged rows: they are predicted to reproduce the published rows, by construction. The
  operation is the new figure over the published one. Not blind, and the bands were written with
  the published rows and their cvs in sight. Among them the linux-zen1 rows `philox-scalar` (now `philox-plain`), `philox-lanes-1`,
  `philox-lanes-4`, `log-lanes-4`, `inverse-normal-lanes-4` and the unfiltered file's
  `exp-scalar` are unsteady, and five of them have no band, as said above.
- The record of the measured build: it is expected to read as the record made before this entry,
  which is given under "Seen before this entry". Not blind. Part of it was committed earlier:
  `docs/NOTES.md`, "Stage 5c", B17, and `docs/TASKS.md`, B17, record at 1078a20 that the
  straight-line vectoriser packed Horner pairs at `common.hpp:40` and the scale pair at
  `exp.hpp:99`, the normal CDF's sites in that record. The same lines say that no loop in
  `src/pricer` or `src/math` was vectorised on NEON or AVX2. The committed records of the 8bb2116
  builds (`results/<host>/records/simd-vectorisation-<stamp>.txt`) show loops of the scalar
  pricer's unit vectorised on both hosts. A dated correction stands below that note and below
  the line of `docs/TASKS.md`. The second build's predictions rest on the
  pricer table of these records.
- RNG-4 on linux-zen1: it reads `inverse-normal-novec`, expected above to reproduce the
  diagnosis's `scalar-inline` figure. That figure, 50.78 cycles a value, is above 47, and within
  the 5% registered above `novec` stays above 47: RNG-4 is expected missed on linux-zen1. Not
  blind.
- RNG-4 on mac-m4max: if `inverse-normal-novec` takes fewer cycles than `inverse-normal-indirect`,
  as predicted, the published row `results/mac-m4max/simd-math-inverse-normal-scalar-20261126T080049Z.txt`,
  whose verdict is met, decides it: met. Not blind.
- RNG-1 on mac-m4max: if `philox-plain` reproduces the published `philox-scalar` and
  `philox-novec` equals it, as predicted, the published row
  `results/mac-m4max/simd-math-philox-scalar-20261126T080107Z.txt`, whose verdict is met, decides
  it: met. Not blind.
- SIMD-1's kernel ratios on linux-zen1 over `novec` and over `plain`: estimated in cycles as the
  published 4-lane per-kernel rows (`results/linux-zen1/simd-math-<kernel>-lanes-4-*.txt`, of
  which `log-lanes-4` and `inverse-normal-lanes-4` are unsteady) under the diagnosis's
  `scalar-inline` and `direct` figures, each figure seen over its kernel's published lane row.
  Not blind. No range is registered for them.

Eleven are blind: on mac-m4max, `novec` against `indirect` for exp, log and the inverse normal,
`plain` against `novec` for exp and log, and `plain` equal to `novec` for the inverse normal and
the normal CDF (no form but the pointer loop has been timed there; the same directions on
linux-zen1 are seen); `philox-novec` against `philox-plain` on each host; the second build's
`simd-european` and `simd-asian252` on mac-m4max and its three rows on linux-zen1; and RNG-1 on
linux-zen1. No build with either vectoriser off has been timed on a pricing workload; the one
committed figure of such a build is a Lax-Wendroff kernel's (`docs/NOTES.md`, "Profile on the
Linux host"). The second build's directions on linux-zen1 are blind, but their sizes can be
estimated from committed rows: the published Philox block one at a time
(`results/linux-zen1/simd-math-philox-lanes-1-20261117T104153Z.txt`, unsteady) less the
published vectorised block (`results/linux-zen1/simd-math-philox-scalar-20261117T104150Z.txt`,
unsteady), over the published scalar path step of each workload
(`results/linux-zen1/simd-asian252-20261117T095540Z.txt`,
`results/linux-zen1/simd-barrier-onestep-20261117T100553Z.txt`), on the assumption that an
unvectorised block costs what one lane costs. The ranges of 5% to 20% and 3% to 20% were written
before that estimate, as a judgement from the record made before this entry (the draw loop
vectorised 4 wide, straight-line packing in Philox's rounds), the workloads' step counts and the
diagnosis's `scalar-inline` figures; nothing was computed for them. The estimate was made
afterwards, before this entry was committed, and the ranges were not changed.

Added before the mac-m4max steps: (2026-12-08) the run's commit, after this repository's history was
rewritten. I rewrote the history, changing nothing but the address each commit records for its
author and committer, and published the rewritten history on 2026-12-05; every commit id changed
with it and no tree did. `8425f76`, the commit the linux-zen1 window exported and the id that host's
files carry in their `commit` line, is of the history before;
[`scripts/commit_ids.csv`](../scripts/commit_ids.csv) gives the commit of this history with the same
tree, `6791f36`. The mac-m4max night runs from the export of `8425f76` made on 2026-12-02, so its
files carry that id as the linux-zen1 files do, and "One commit for both hosts" above stands as
written. When the night's script starts, and again when its hold begins, before any step, every file
of that export is compared with the tree of `6791f36`: computed from the files, not read from the
export's own record of its commit. If one differs, nothing runs. That script is not in the
repository, so a reader cannot rerun the comparison; the map's row (the commit and its tree) can be
checked in any clone. No step, prediction, threshold or estimate of this entry changes.

Added before the window for the two withdrawn linux-zen1 steps: (2026-12-09) how those two steps are
run, with one control step after them. In the linux-zen1 window of 2026-12-02, 30 of the 32 steps
ran and two were withdrawn under "What voids a step", each because cpu5 was more than 2% busy during
it: `simd-math-philox-plain` and `simd-math-xoshiro256pp-scalar`, both of the first build. No file
of that window is in the repository yet. Each of the two steps waits for a window asked for
separately, as "What voids a step" says; this is written before that window and names no day for it.
- What runs. Those two steps and no other of the 32, each once, `philox-plain` first, each with the
  command "The run" gives for it, from the export of `8425f76` that the window of 2026-12-02 ran
  from, and with that window's first-build bench binary, which is not built again. The export has
  been kept on the host: on 2026-12-09 each bench binary had the sha256 the step record of
  2026-12-02 gives for it, and each build's `aadp_results_stamp`, `scripts/run_bench.sh` and
  measure.sh had the sha256 that window's runner recorded at its start, in a file of that run that
  is not in the repository. Before the first step the same comparison is made again; if one differs,
  nothing runs, the control included, and both steps stay owed.
- The control. After the two, and last so that it cannot touch them, one step that ran on 2026-12-02
  is run once more: `simd-math-philox-novec`. It is taken for its place and for no figure: it is the
  step that ran just before `philox-plain` that day, and it times the same block loop as
  `philox-plain`, with the three pragmas. Its row of record stays the one of 2026-12-02, and no
  prediction or verdict is judged with its new figure. Its two figures are given side by side, each
  from its own file, as what the two windows measured for one step, and nothing is computed from the
  pair; "The judging script and the pages", below, says where. The control is held to every rule by
  which a step is withdrawn or stops the window, and it is never owed: if it is withdrawn or not
  reached, it is not run again in the window, and the pages say that the difference between the two
  windows is not measured.
- The rules. "The run", "What voids a step", "Why a step is withdrawn" and "Window" apply to each of
  the three steps: measure.sh pinned to cpu4, the per-CPU record before and after the step, cpu5 at
  most 2% busy, the checks before and after each step, no other step in the window, no launch from
  08:42:00Z to 11:46:59Z. Where those sections speak of the run and of what its runner checks, the
  run is this window: its start is this window's start, and a bench binary whose sha256 differs
  between this window's start and its end withdraws this window's three steps and no step of
  2026-12-02. The launch ban stands as written, though it was set for the 32 steps' 64 to 74 minutes
  and this window runs three per-kernel steps. One of the two that is withdrawn again is withdrawn
  with its reason, is not run again within the window, and waits as before; a further window runs
  only the step or steps still owed, in this same way, with the same control after them. The window
  writes a step record of its own, of a kind of its own (its `record` line reads
  `simd-rerun-steps-named 1`): the columns of the first with one added that marks the control, its
  rows the three steps in the order run, its header giving both bench binaries' sha256 at this
  window's start and end and, at both, the host's kernel, the version of its libc6 package and its
  microcode revision. The record of 2026-12-02 and every other file of that window stay as they are.
- What differs from 2026-12-02. The date, and the host, which is known to have changed. It has
  restarted since, on 2026-12-08 and on 2026-12-09, and its own unattended upgrades replaced two
  things the bench binary runs on. The kernel went from 6.12.118+deb13-amd64, which each results
  file that ran on 2026-12-02 records in the `kernel` line of its header, to 6.12.121+deb13-amd64,
  installed on 2026-12-08. The C library, the system's package libc6, went from 2.41-12+deb13u5 to
  2.41-12+deb13u6 on 2026-12-09; no file of 2026-12-02 records it, and both versions are from the
  host's package log, which is not in the repository. The binary is dynamically linked. Besides
  libc6's libraries it names as needed libgcc_s, of the package libgcc-s1 14.2.0-19, which that log
  shows not upgraded since, and libc++, libc++abi and libunwind, which it takes from the LLVM
  toolchain the project's builds use on that host, whose files are dated 2026-10-20; none of these
  was recorded on 2026-12-02. The CPU's microcode revision was not recorded on 2026-12-02 either; it
  is 0x810100b now, and the log shows no change of the microcode package since. The compiler is the
  same, since the binary is. This is the host on 2026-12-09, and it may be upgraded again before the
  window: the window's step record gives the kernel, the libc6 version and the microcode revision at
  its start and at its end, and each of its results files the kernel; the sha256 of each library the
  binary names as needed is taken at both and kept with the window's own files, outside the step
  record and outside the repository. So the two rows are measured on a host that differs from the
  one that measured the other 30, and the control shows what the two windows measured for one step
  and for no other. Each of the two rows is published with its own file's stamp, so the pages show
  that it is of a later window than the other 30. Wherever the summary or a page gives a comparison,
  a ratio or a verdict that reads one of the two rows beside a row of 2026-12-02 (on linux-zen1 the
  prediction of `philox-novec` against `philox-plain` and RNG-1's sentence among them), it is judged
  as written, and the summary and the page say that the rows are of different windows, with both
  dates.
- What has been read. Of the window of 2026-12-02: its log and its step record, for each step's
  state and reason, its start and end times and the runner's lines for its checks, and with them
  cpu5's busy share of the two withdrawn steps and of at least one that ran; every file's name and
  sha256; and, for this addition, header lines of the files that ran: those that name the kernel,
  the system and the compiler from all 30, and the CPU's from one, by a command that scanned the
  headers and printed those lines alone. No results file of that window has been opened but by the
  runner, which read the header lines it checks and hashed each file, and by that command; no figure
  that a results file holds, of any step, ran or withdrawn, has been printed by either or read. The
  two withdrawn steps' files of that day are kept, hashed and unread, and no one reads them before
  this window's steps have ended and its files are hashed; as "What voids a step" says, their rows
  are absent from the pages. What this entry says of the two rows, under "The rows whose code does
  not change" and wherever else it reads them, stands as written before any step ran. No prediction,
  threshold or estimate of this entry changes, and no step of the 32 but these two is run for a row.
- The judging script and the pages. `scripts/simd_rerun_verdict.py` takes one step record of the
  run's commit a host, holding the 32 steps, and refuses a second; the program that writes the pages
  refuses two such records where it reads the second build's rows, and refuses a file of a step that
  any record names withdrawn. Both are changed, with tests that use made-up files, in a commit made
  before a file of this window is committed. The rules of the change, which alter no band,
  prediction, threshold or rule of a verdict: (1) A later window's step record says in its `record`
  line that it is one and gives its own count of steps. It may name only steps that the host's first
  record (on linux-zen1, that of 2026-12-02) gives as withdrawn and no later record gives as ran,
  and one control, marked as such, that the first record gives as ran. A record that names anything
  else is refused by both, and so is a second record of the first kind. (2) A step takes its state,
  reason and file from the record with the latest start that names it other than as a control: on
  linux-zen1, every step but these two from the record of 2026-12-02. A results file of a step is
  refused only when that record gives the step as withdrawn, and the page's sentence on a record
  says, for each step the record gives as withdrawn, whether a later record gives it as ran. (3) All
  records must give the same sha256 for each bench binary, and each file's stamp must fall within
  its step in the record it is taken from. No compiler record is made in a later window: the
  compiler records made on 2026-12-02 from those builds, after that window's steps, name each
  binary's sha256 and serve every window of that binary. (4) A control's results file is committed
  in `results/linux-zen1/records/`, beside the step records and never among the run's files, and the
  line of `results/folders.csv` that describes that folder is changed to say so. It is read for one
  new table of the summary and for nothing else. That table, of the windows, names each step taken
  from a later record with the dates of both windows, and gives for each control its figures of both
  windows (manual time a call with its cv, and cycles a byte), each from its own file with its date,
  and no figure computed from the two; for a control withdrawn or not reached it says that the
  difference between the two windows is not measured. The pages give each of its lines, copied from
  the summary as written, beside the rows it names. (5) Each line of the summary and each sentence
  or cell of a page that gives a comparison, a ratio or a verdict reading a step taken from a later
  record beside a step of 2026-12-02 says that the rows are of different windows, with both dates,
  and names that table.
- The runner. The scripts that ran the window of 2026-12-02 run all 32 steps and refuse a second run
  of its commit. For this window a copy of them is given the two steps' names and the control's and
  runs those alone, after the checks above. Being a new file, the runner cannot be held to the first
  runner's sha256: it is held to its own from this window's start, as the first was to its own. Like
  the night's script these are not in the repository, so a reader cannot rerun them; the step
  records, when they are committed, give what each window ran and each binary's sha256.

Added before the windows for the steps still owed on both hosts: (2026-12-23) what has changed on
each host since the additions above, and how the two windows are taken. Neither has started.
- What is owed. On linux-zen1, `simd-math-philox-plain` and `simd-math-xoshiro256pp-scalar`, with
  the control `simd-math-philox-novec` after them, as the addition of 2026-12-09 registers them. On
  mac-m4max, all 32 steps of this entry, and four steps that are not this entry's and are run in the
  same window under the rules they already have: `lw-worst`, `ql-speed-default`,
  `ql-speed-tuned-nolto` and `metal-timing`, each withdrawn from the batch of 2026-11-18 and again
  on 2026-11-26.
- One attempt that ran no step. On 2026-12-10 the linux-zen1 window was taken at 12:00:09Z and given
  up before its first step, because the host's load did not stay under 0.5 for 120 s within 600 s.
  No bench binary was started, so both steps and the control stay as they were.
- The export was not kept on the host. The addition of 2026-12-09 says it was, and that held until
  2026-12-10, when the project's folder there was deleted. On 2026-12-23 the run's folder, with the
  export, its builds and the first window's files, was put back from an archive made before the
  deletion, and each of its 28,958 files has the sha256 listed for it on the host before then.
  Nothing was built again. The comparison that addition asks for was made after that, of both bench
  binaries, both `aadp_results_stamp`, `scripts/run_bench.sh` and measure.sh, and each is equal; it
  is made again before the first step. libc++, libc++abi and libunwind were deleted too. They were
  taken again from the LLVM 23.1.4 release the project pins, and each has the sha256 recorded on
  2026-12-09.
- Commit ids. This repository's history was rewritten after the export was made, as the addition of
  2026-12-08 says. `scripts/commit_ids.csv` gives the commit of this history for each earlier id:
  `8425f76`, which the files of both windows of this entry carry, is `6791f36`; `8bb2116` and
  `c5f3473`, whose exports the four other mac-m4max steps are run from, are `c704789` and `0a7ab3c`.
  The two commits of each pair have the same tree.
- linux-zen1's software. The kernel is now 6.12.122+deb13-amd64; it was 6.12.121 on 2026-12-09 and
  6.12.118 on 2026-12-02. libc6 (2.41-12+deb13u6), libgcc-s1 (14.2.0-19) and the microcode revision
  (0x810100b) are as they were on 2026-12-09.
- linux-zen1's other services. On 2026-12-02 they ran during the steps. In this window the host's
  containers are paused and one user service is frozen before the launch, and all are resumed when
  the runner ends, or after 25 minutes if it has not; the runner is then ended too, and a step it
  was running is withdrawn. The host's timers are paused while the window is held. So the three
  steps are measured on a quieter host than the other 30 were, which is one more difference between
  the two windows; the control shows it together with the others and does not separate them.
- A check before the launch. With the services paused, cpu5 must be at most 1% busy over 60 s, in
  one of at most five tries. If it is not, nothing is launched, no step has run, and both stay owed.
  This is asked before any step and reads no result. The rule on cpu5 during a step stays at 2%.
- mac-m4max's software. macOS is now 27.3.1 and the SDK 27.3; the published files of that host name
  macOS 27.2 or 27.2.1. The builds of this entry's steps are made there in the window, as
  registered, so they are built and run on the newer system, and a comparison with a published row
  is also one between two versions of it.
- mac-m4max's other programs. Nothing that is open on that machine is closed for the window. The
  rule that withdraws a step for another process's share of a core, or for the load, stands as
  written, so steps may be withdrawn for it; each is reported with its reason and stays owed.
- What has been read. No figure of any step, ran or withdrawn, was read for this addition, and the
  two withdrawn files of 2026-12-02 are still unread. No prediction, threshold, estimate or rule for
  withdrawing a step changes. The changes to `scripts/simd_rerun_verdict.py` and to the program that
  writes the pages, registered on 2026-12-09, are still to be made, before a file of the linux-zen1
  window is committed.

Added before a second later window on linux-zen1: (2026-12-23) the window of this date ran none of
its three steps to a results file, and the same three are run in a further window, which has not
started.
- What went wrong. I started the window's script as a background job of the host's login shell, zsh,
  which runs such jobs at nice 5. The runner and the bench binary inherited that.
  `aadp_results_stamp` refuses a run at any nice value but 0, so each of `simd-math-philox-plain`,
  `simd-math-xoshiro256pp-scalar` and the control `simd-math-philox-novec` exited 1 with "ran at
  nice 5" and is withdrawn for its exit status, between 22:49:01Z and 22:49:13Z. It was a mistake in
  how the window was started, not in the host, the kit or the code.
- That it was the only cause found. The refusal is the only error each step gives. The stamp stops
  at its first refusal, so the header lines its later checks of the pinning read were looked at in
  the three raw outputs: each says pinned to cpu4, with cpu5 meant idle. In each step cpu5 was
  within the 2% rule, and no tracked file changed.
- What exists and has not been read. The bench binary did run in each step, for a few seconds, and
  its raw output, which holds figures, is on the host. Of those three files only header lines were
  printed (host, build type, tree state, pinning, idle CPU and nice value); no figure was printed or
  read. They are kept and hashed, are not results files, are never published or stamped, and are not
  read before the further window's steps have ended and its files are hashed.
- What runs. "What voids a step" and the addition of 2026-12-09 already allow this: a step withdrawn
  again waits for a further window, which runs only the steps still owed, in the same way and with
  the same control after them. So the two steps run once each, then the control, from the same
  export and binaries, with the services paused and the check before the launch as in the addition
  above.
- What is added. The window's script refuses to start, before it pauses anything, unless its own
  nice value is 0, and it is started in a way that a stand-in run on the host showed to give the
  bench binary nice 0.
- The record. The step record of this date's window is kept as written and is committed with the
  further window's. The summary's table of the windows gives a line for the control of each: for
  this date's, that it was withdrawn and measures nothing. No prediction, threshold, estimate or
  rule for withdrawing a step changes.

Added before the mac-m4max night: (2026-12-23) what runs in it, how its start is chosen, and two
corrections to the first addition of this date. It has not started, and no day is named for it.
- What runs. The 32 steps of this entry, each once, with the two builds before them, and no other
  step. The four steps that addition put in the same window, `lw-worst`, `ql-speed-default`,
  `ql-speed-tuned-nolto` and `metal-timing`, are left out of this night. Correction: it said that a
  step withdrawn that night stays owed, which holds for this entry's 32 steps and not for those
  four. Each of them has been withdrawn twice, and under that host's rule in `BENCHMARKS.md`,
  "Reruns", it has one more run, in a later quiet hour, after which its figure is published with its
  mark and no verdict resting on it is counted. A night in which other programs stay open is not the
  hour to spend that run in, so the four stay owed, each with its one run left.
- What differs from "The run" on that host. The media-analysis daemons are held stopped for the
  steps, as it says, and are resumed after. It also says that the project sessions are frozen. In
  this night none is: no session and no other program is frozen, closed or slowed, and what is open
  stays open and running. The night's script checked before that one named browser was not running;
  it no longer does, since the rule judges a process by its share of a core and not by its name.
  Every rule that withdraws a step stands as written.
- How the start is chosen. The night's script looks for a quiet stretch before it takes the machine:
  20 snapshots in a row, 15 s apart, each with no process at 10% of a core or more among the five
  busiest and the 1-minute load under 2, with no keyboard or pointer input in the last 10 minutes,
  on mains power and with the lid open. The hold is then set 13 minutes later. If someone returns
  before it, or a check of the script says no, nothing has been built or run, and the script looks
  again, until a last start that leaves the night time to end. Once the first build has started
  there is no other try in that night. The choice is made from load and process records, before any
  step, and reads no result.
- What that choice does. It makes it likelier that the steps meet the rule. It does not change the
  rule, and a step that fails it is withdrawn, is not run again in the night, and waits for a night
  asked for separately, as "What voids a step" says. If later steps are run in another night, they
  run from this night's two builds, which are kept.
- What has been read. No figure of any step. No prediction, threshold, estimate or rule for
  withdrawing a step changes.

Added after the run: (2026-12-24) the run and its result, on both hosts, with six mac-m4max steps
not measured. The figures are those of the run's two summaries,
`results/linux-zen1/records/simd-rerun-summary.txt` and
`results/mac-m4max/records/simd-rerun-summary.txt`, as they print them (four significant digits);
the shares of a core are the step records'. An unsteady row's cv stands beside its figure.

What ran, window by window:
- linux-zen1, 2026-12-02, 11:49:24Z to 12:51:38Z: the 32 steps once each, 30 ran. Withdrawn:
  `simd-math-philox-plain` (cpu5 2.8% busy) and `simd-math-xoshiro256pp-scalar` (2.7%).
- linux-zen1, 2026-12-10: given up before its first step, as the first addition of 2026-12-23 says.
  Nothing ran and there is no step record.
- linux-zen1, 2026-12-23, 22:49:00Z to 22:49:13Z: the two steps owed and the control, none to a
  results file, each withdrawn for its exit status, as the second addition of 2026-12-23 says.
- linux-zen1, 2026-12-23, 22:57:26Z to 22:57:39Z: the same three, and all three ran.
- mac-m4max, 2026-12-24, 10:52:04Z to 11:26:26Z: the two builds, then the 32 steps once each, 26 ran.
  Every step ended before the night's hold was released, and no daemon held stopped was resumed in a
  step. Withdrawn, each under the host's rule for a process that is not this project's at 10% of a
  core or more: `simd-asian252` (a browser's helper, 19.8%, during it), `simd-math-log-plain` (the
  system's service manager, 37.6%, before it), `simd-math-log-lanes-1` (the browser's helper, 12.3%,
  after it), `simd-math-inverse-normal-novec` (the system's login process, 10.9%, after it),
  `simd-asian252-scalar-vectorisers-off` (the system indexer, 154.1%, after it) and
  `simd-barrier-onestep-scalar-vectorisers-off` (the indexer, 164.0%, before it). The largest such
  share in a step that ran is 9.6%, by the night's process records, which are not in the repository.
  The night's script had looked for a start on 2026-12-03,
  2026-12-04 and 2026-12-08 and refused each before anything was built or run.
The six stay owed and wait for a night asked for separately, from that night's two builds. No figure
of a withdrawn step is given here or on a page, and none of its files is in this repository.

The control. `simd-math-philox-novec` took 4.085e+06 ns a call (unsteady, cv 51.4%) and 2.399 cycles
a byte on 2026-12-02, and 2.807e+06 ns (cv 0.2%) and 2.398 cycles a byte on 2026-12-23. Nothing is
computed from the two. For the window of 22:49:00Z the difference between the two windows is not
measured.

The verdicts:
- RNG-4, 47 cycles scalar. linux-zen1: missed, `novec` 50.73 cycles a value and `plain` 50.76, neither
  loop vectorised and neither with a straight-line site. mac-m4max: not judged, because the `novec`
  step was withdrawn. The verdict published there before, met at 25.3, was read from a row timed
  through one indirect call a value.
- RNG-4, the stretch, 9 cycles vector: missed on both, 59.25 at 4 lanes on linux-zen1 (unsteady, cv
  8.2%) and 47.98 at 2 lanes on mac-m4max.
- RNG-1, 3.6 cycles a byte: met on both. linux-zen1: `novec` 2.399 (unsteady, cv 51.4%) and `plain`
  1.143 (unsteady, cv 5.1%), rows of different windows, of 2026-12-02 and 2026-12-23 (the summary's
  table of the windows, `rerun_windows`). mac-m4max: 1.376 and 1.367.
- RNG-2: missed on both, in cycles (0.4927 a byte on linux-zen1 and 0.3574 on mac-m4max, against
  0.33) and in time.
- MC-4: the lanes met on both; the scalar pricer as built missed on linux-zen1 and met on mac-m4max.
- SIMD-2: met on both, every lane check of the files that stand.
- SIMD-1 has no verdict. Its ratios are on `BENCHMARKS.md`; mac-m4max has none for the Asian, and for
  the barrier only the one over the scalar as built.
One verdict differs from the one published before: RNG-4's 47 cycles on mac-m4max, met before, is
not judged now.

The predictions, in their two groups, each counted by row as the summary counts it.

Blind, linux-zen1, five rows: three met, two missed.
- `philox-novec` above `philox-plain` by more than the band: missed. 2.399 against 1.143 is a
  difference of 0.5238 of the larger, and the band, twice the larger cv, is 1.027, because the
  `novec` row's repetitions spread by 51.4%. The rows are rows of different windows, of 2026-12-02 and
  2026-12-23 (the summary's table of the windows, `rerun_windows`).
- The second build's `simd-european` equal to the first's: missed. It was shorter, by 0.06695 of the
  first, outside the band of 0.03.
- The second build's `simd-asian252` longer by about 5% to 20%: met, longer by 0.09935.
- The second build's `simd-barrier-onestep` longer by about 3% to 20%: met, longer by 0.05683.
- RNG-1's verdict, not known beforehand: met.
Blind, mac-m4max, ten rows: five met, one missed, four not judged.
- `novec` below `indirect`: met for exp (14.58 against 19.19) and log (18.04 against 21.79); not judged
  for the inverse normal, its `novec` withdrawn.
- `plain` below `novec`: met for exp (8.837 against 14.58); not judged for log, its `plain` withdrawn.
- `plain` equal to `novec`: met for the normal CDF (72.93 and 72.94) and for Philox (1.367 and 1.376);
  not judged for the inverse normal.
- The second build's `simd-european` equal to the first's: missed. It was longer, by 0.03539 of the
  first; the gap over the larger, 0.03418, is outside the band of 0.03.
- The second build's `simd-asian252` equal to the first's: not judged, both steps withdrawn.
Not blind, linux-zen1:
- The three forms of each kernel against the figures seen: all twelve rows inside 5%.
- The unchanged rows: 33 inside their band, 5 outside, 10 with no band. Outside: the unfiltered
  file's `inverse-normal-lanes-4` (0.03148, unsteady, cv 7.5%) and `philox-plain` (0.2927, unsteady,
  cv 8.9%), the time of `exp-lanes-4` (0.1496, unsteady, cv 16.4%), whose cycles are inside, and the
  time (-0.5299) and the cycles (0.05247) of `xoshiro256pp-scalar`, whose cv is 0.6%. Its clock,
  3.583 GHz against 1.6, and its cycles together give that time: 1.05247 x 1.6 / 3.583 = 0.470 of the
  one before, which is arithmetic and no cause for the cycles.
- RNG-4 missed, as expected, and the compiler's record reads as registered on each of the ten loops
  whose reading the entry states.
- The kernel ratios, for which no range was registered, are among those of `BENCHMARKS.md`, SIMD-1.
Not blind, mac-m4max:
- `indirect` against the three published rows: all three inside 3%.
- The unchanged rows: 30 inside, 6 outside, 9 with no figure to compare (withdrawn, or none published
  before). Outside, all of them times: `simd-european.scalar` (-0.04848), and the per-kernel files'
  `log-lanes-2` (0.03899), `philox-plain` (0.05585), `philox-lanes-1` (0.08292), `philox-lanes-2`
  (0.05412) and `xoshiro256pp-scalar` (0.08235); the cycles of those five per-kernel rows are inside.
- The compiler's record reads as registered on each of the ten loops whose reading the entry states.
  RNG-1 met, as expected. RNG-4, expected met, not judged.

What is not established. Why `xoshiro256pp-scalar` took 5.2% more cycles than the published row on
linux-zen1: it is a row of the later window, whose kernel, C library, load and clock differ, and no step
separates them. Why the scalar European is faster with the vectorisers off on linux-zen1 and slower on
mac-m4max. Why the Philox rows of 2026-12-02 spread as they do in time while their cycles do not move.
What the six withdrawn mac-m4max steps would have given. And the list above, under "What it will not
establish".

Two tables of the summaries were added after the run, on 2026-12-24, with the figures known. They
change no rule, band, prediction or verdict of this entry. `rerun_margins` puts each figure that a
target of `BENCHMARKS.md` is read against beside its bar in the bar's own unit, with the difference
and the larger over the smaller, because MC-4's bar is in paths a second and RNG-2's in ns per 64
bits where the bench gives the time of a call. `rerun_clocks` gives, for each per-kernel row whose
code did not change, its cycles over the time of its measured calls in the published file and in the
run's. A figure outside its band is also marked wherever a page reads it, whichever way it fell.

The figures of the search made before this entry was committed, as "What was already known" promises.
The table with sha256 `ebee36f9...` compares each prediction with what was already committed, and the one
with sha256 `983f8556...` holds what was computed from earlier rows for it. Every row they read is
8bb2116's, whose files of this bench are now in `results/<host>/replaced/`, or the diagnosis's
(`results/linux-zen1/iteration/simd-call-summary.txt`). Cycles are a value, or a byte for Philox.

| host | what was computed | from | figure |
|---|---|---|---|
| linux-zen1 | exp over `novec` | 42.2849 over 18.8599 | 2.242 |
| linux-zen1 | log over `novec` | 52.0331 over 23.3783 (unsteady, cv 14.4%) | 2.226 |
| linux-zen1 | inverse normal over `novec` | 50.7798 over 59.2450 (unsteady, cv 14.6%) | 0.857 |
| linux-zen1 | normal CDF over `novec` | 123.6771 over 78.9174 | 1.567 |
| linux-zen1 | exp over `plain` | 19.1543 over 18.8599 | 1.016 |
| linux-zen1 | log over `plain` | 24.0800 over 23.3783 (unsteady, cv 14.4%) | 1.030 |
| linux-zen1 | `simd-asian252`, a scalar path step | 3.41800e9 ns, 300,000 x 252 steps, 3,555,257 kHz | 160.7 cycles |
| linux-zen1 | `simd-barrier-onestep`, a scalar path step | 8.17899e9 ns, 500,000 x 156 steps, 3,538,757 kHz | 371.1 cycles |
| linux-zen1 | a Philox block as vectorised | 1.1404 (unsteady, cv 93%) x 16 bytes | 18.25 cycles |
| linux-zen1 | a Philox block one at a time | 2.6573 (unsteady, cv 34%) x 16 bytes | 42.52 cycles |
| linux-zen1 | the draw's added cost a path step, if an unvectorised block costs what one lane costs | the two above | 24.27 cycles |
| linux-zen1 | the second build's `simd-asian252`, longer by | 24.27 over 160.7 | 15.1% |
| linux-zen1 | the second build's `simd-barrier-onestep`, longer by | 24.27 over 371.1 | 6.5% |
| linux-zen1 | RNG-4's `novec`, 5% either way | 50.7798 | 48.24 to 53.32 |
| linux-zen1 | the inverse normal's indirect call | 56.2984 less 50.7798 | 5.52 |
| linux-zen1 | the normal CDF's two forms | 126.9791 less 123.6771, over the first | 2.60% |
| mac-m4max | RNG-1, under the target by | 3.6 less 1.3745 | 2.23 |

The search also read, at 8bb2116: on linux-zen1 the scalar rows 44.74 (exp), 63.96 (log), 55.66
(inverse normal) and 127.26 (normal CDF); on mac-m4max the scalar rows
18.92 (exp), 25.31 (inverse normal) and 73.22 (normal CDF), and `exp-lanes-1` 16.13, `log-lanes-1`
19.93, `philox-scalar` 1.375 and `philox-lanes-1` 1.545; and a figure of `docs/NOTES.md`, the batched
Philox fill's 18.4 of 206 cycles a path step.

Added before a second mac-m4max night: (2026-12-24) how the six steps withdrawn on 2026-12-24 are
run again, with one control step after them, and when the four other steps owed on that host may
follow. The night has not started and no day is named for it.
- Why the six are run again. For one reason: in each, a process that is not this project's had 10%
  of a core or more in a snapshot of the step, which is what the host's rule in `BENCHMARKS.md`
  withdraws a step for. The step record of 2026-12-24 names the process and its share. Their results
  are no part of the reason: the six files of that night are kept, and no figure in them has been
  read by me or by a script of this repository, and none is before this night's steps have ended and
  its files are hashed. No step that ran on 2026-12-24 is run again for a row.
- What runs, each once and in this order: `simd-asian252`, `simd-math-log-plain`,
  `simd-math-log-lanes-1`, `simd-math-inverse-normal-novec`, `simd-asian252-scalar-vectorisers-off`,
  `simd-barrier-onestep-scalar-vectorisers-off`, and then the control, `simd-math-philox-novec`. Each
  has the command "The run" or "The builds" gives for it.
- From what. The two builds of 2026-12-24, as the addition of 2026-12-23 says. Nothing is built. The
  sha256 of each bench binary is compared with the one in the step record of 2026-12-24, and that of
  each build's `aadp_results_stamp` with the one it has today, when the night's script starts and
  again when the hold begins, before any step. If one differs, nothing runs and the six stay owed.
- The control. It is the control of the linux-zen1 windows, taken for the same purpose and held to
  what the addition of 2026-12-09 says of it: it ran on 2026-12-24, its row of record stays that
  night's, no prediction or verdict is judged with its new figure, its two figures are given side by
  side with nothing computed from them, and it is never owed. That addition's rules (1) to (5) for a
  later window's record, files and pages hold for this night too. This night's record gives no
  kernel, C library or microcode line, which were asked of linux-zen1 alone; each results file names
  the system it ran on.
- How many tries. This is each step's second run. The host's rule ("Reruns") gives a withdrawn step
  one rerun and, if that fails too, one more in a later quiet hour. So a step withdrawn in this night
  has one run left, in a night asked for separately, and none after that: it is then reported as not
  measured, with the reason of each withdrawal, its rows absent from the pages and the verdicts that
  need it not judged, as "What voids a step" says. That is stricter than the host's general rule,
  which would publish such a figure with its mark, and this entry's rule is the one followed, being
  specific to this run. A step that is not started is not a run.
- The wait before a step. The system indexer is not paused, stopped or slowed, in this night as in the
  last. Its work comes in bursts, so each step waits for a quiet stretch: the night's script takes a
  record of the load and the busiest processes every 15 s, in the form of the step's own record, and
  the step starts when 8 in a row would each pass the host's rule for a record before a step (no
  process at 10% of a core or more, the kernel's own included, and the 1-minute load under 2), with
  no keyboard or pointer input meanwhile. The last of the 8 is the step's record before it, and the
  step starts at once. Every record of the wait is kept. This is the load gate the rule already has,
  asked of the processes as well and for longer. It is asked before the step, from load and process
  records alone. What withdraws a step once it has started does not change: one process at 10% in a
  record during it or after it withdraws it, the indexer's too. A step whose wait does not end in
  time is not started and stays owed, with the steps after it.
- The start of the night is chosen as the addition of 2026-12-23 says, 20 snapshots in a row included,
  with one difference: there is no other try in that night once the first step has started, there
  being no build. The media-analysis daemons are held stopped for the steps and resumed after.
  Nothing else is paused, frozen, closed or slowed.
- The four other steps. `lw-worst`, `ql-speed-default`, `ql-speed-tuned-nolto` and `metal-timing` are
  not this entry's. Each has one run left, after which its figure is published with its mark and no
  verdict resting on it is counted. The addition of 2026-12-23 says that a night in which other
  programs stay open is not the hour to spend it in. So they are not part of this night unless I ask
  for them when it is set up, having closed those programs myself, and then each is started, in that
  order, only if all of this holds, asked before its wait and again after it:
  - the six, the control and those of the four before it have all run in this night, and none was
    withdrawn, for any reason;
  - no web browser is running, and no heavy job is on the machine's list of running ones (one that is
    not on it shows as a busy process in the stretch below);
  - there has been no keyboard or pointer input since the hold was taken, the machine is on mains
    power and its lid is open;
  - its quiet stretch, by the test above, has lasted as long as its own estimate and at least 5
    minutes: 5 minutes for `lw-worst` (estimate 60 s) and `ql-speed-tuned-nolto` (190 s), 6 for
    `ql-speed-default` (360 s) and 64 min 15 s for `metal-timing` (3,850 s);
  - the time left covers its estimate, as for every step.
  If one of these fails, the step is not started and keeps its run. `metal-timing` is asked for the
  longest stretch because it has a record a minute for most of an hour, and one bad record in any of
  them withdraws it: on 2026-11-26 it had 45, and 12 were bad. Once started, each of the four is held
  to the host's rule as it stands, and that was its last run.
- What the pages say afterwards. Each line, cell or sentence that reads a step of this night beside one
  of 2026-12-24 says that the rows are of different windows, with both dates. On this host those are
  the predictions that read log's `plain` or the inverse normal's `novec`, the kernel ratios of
  `log-plain`, `log-lanes-1` and the inverse normal's `novec`, and the barrier's vectorisers-off row
  over the first build's. The two Asian rows are both of this night if both run. RNG-4's 47 cycles
  is judged on the `novec` row, with `plain`'s of 2026-12-24 beside it. No row of 8bb2116 comes back
  in place of a step withdrawn again. What the pages do for the other rows of this entry they do for
  these: a figure outside its band says so where it is read, and a met or missed row gives its figure,
  its bar and the size of the difference in one unit. The judging script reads such a record of this
  host without a change, and the program that writes the pages then asks only for the hand-kept rows
  that change, as a trial with a made-up record showed.
- What has been read. The step record and the process records of 2026-12-24; the summaries of both
  hosts, and with them every figure of the 26 steps that ran there, which are published above. So
  this addition is written knowing those results, and it changes no prediction, band, threshold,
  estimate or rule for withdrawing a step. The predictions the six steps decide stand as written
  before any step ran.

Added after the second mac-m4max night: (2026-12-29) the night and its result. The figures are those
of the host's summary, `results/mac-m4max/records/simd-rerun-summary.txt`, as it prints them (four
significant digits). The night's files were hashed after its last step and before any figure in them
was read.

What ran. mac-m4max, 2026-12-29, 06:32:51Z to 06:57:28Z: the six steps and then the control, each
once, in the order given above, from the two builds of 2026-12-24, whose sha256 is the one of that
night's step record before and after. All seven ran and none was withdrawn. The largest share of a
process that is not this project's in a snapshot of a step is 9.1% of a core, by the night's process
records, which are not in the repository.

The waits. Two of the seven were interrupted by the browser that was open, by two of its processes.
Before `simd-math-log-plain` one of them had 18.9% of a core in one record and, a minute later, the
other had 13.2% in another, in which the system's service manager had 22.9%; 14 records were taken
there. Before `simd-asian252-scalar-vectorisers-off` that second process had 15.9% in one record, and
10 were taken. Each time the count began again. The other five waits were 8 records long. So every step started after its 8 clean
records in a row.

The four other steps, `lw-worst`, `ql-speed-default`, `ql-speed-tuned-nolto` and `metal-timing`, had
been asked for in this night. None was started: a web browser was running when the control ended,
which stops `lw-worst`, and each of the others needs the ones before it to have run. Each keeps its one
run. They ask for no browser running at all, and the six do not, which is why the six ran.

The control. `simd-math-philox-novec` took 1.357e+06 ns a call (cv 1.4%) and 1.376 cycles a byte on
2026-12-24, and 1.292e+06 ns (cv 2.1%) and 1.377 cycles a byte on 2026-12-29. Nothing is computed from
the two.

The verdicts. One changes, RNG-4's 47 cycles scalar on mac-m4max: met, not judged before. `novec`
takes 17.38 cycles a value, under the target by 29.62, 2.704 times. Its loop is not vectorised and has
no straight-line site. `plain` takes 17.39, and the two are rows of different windows, of 2026-12-24
and 2026-12-29 (the summary's table of the windows, `rerun_windows`). SIMD-2 stays met, now with the
Asian's lane checks. SIMD-1 has no verdict; its Asian ratios and the barrier's with the vectorisers
off are now on `BENCHMARKS.md`.

The predictions the six decide, each as it was written before any step ran. The first three read
rows of different windows, of 2026-12-24 and 2026-12-29 (the summary's table of the windows,
`rerun_windows`).
- Blind. The inverse normal's `novec` below `indirect`: met, 17.38 against 25.35.
- Blind. log's `plain` below `novec`: met, 10.70 against 18.04.
- Blind. The inverse normal's `plain` equal to `novec`: met, 0.0005526 apart against a band of 0.03.
- Blind. The second build's `simd-asian252` equal to the first's: met, 1.153e+09 ns against 1.151e+09,
  0.001523 apart against a band of 0.03. Both rows are of this night.
- Not blind. RNG-4's 47 cycles, expected met: met.
- Not blind. The unchanged rows: five figures, all inside their band of 0.03. `simd-asian252` at 1
  lane -0.01766, at 2 lanes -0.01664 and scalar -0.02819; `simd-math-log-lanes-1` 0.0003454 in cycles
  and -0.0007246 in time.
- No prediction was registered for the second build's `simd-barrier-onestep` on this host. It took
  5.189e+09 ns against 5.334e+09 as built, 0.02716 less, rows of different windows, of 2026-12-24 and
  2026-12-29 (the summary's table of the windows, `rerun_windows`).
So the ten blind rows of mac-m4max are nine met and one missed, the second build's `simd-european`,
and its unchanged rows are 35 inside and 6 outside, with 4 that have nothing to compare. No row of this
night is outside its band and none is unsteady. No prediction, band, threshold, estimate or rule
changed.

What is still not established. Why the scalar barrier is a little faster with the vectorisers off on
this host. Whether anything but chance separates the two nights: the machine was restarted between
them, on 2026-12-25, its system is the same version, and the control speaks for its own step and for
no other.

Added before a mac-m4max night of the four other steps alone: (2026-12-29) `lw-worst`,
`ql-speed-default`, `ql-speed-tuned-nolto` and `metal-timing` may run in a night with no step of this
entry in it. This was written before any of the four has had its last run. The night has not started
and no day is named for it.
- Why it is needed. The addition of 2026-12-24 starts the four only in the night that runs the six
  withdrawn steps and the control, after them. That was the night of 2026-12-29. The seven ran and
  stand, and none of the four started, because a web browser was running. The six are not run again,
  so by that text the four could never start.
- What changes is two things. First, one condition of a step. That addition asks that "the six, the
  control and those of the four before it have all run in this night, and none was withdrawn, for
  any reason". For this night it reads: those of the four before it have all run in this night, and
  none was withdrawn, for any reason. The six and the control have run, on 2026-12-29, and none was
  withdrawn. Second, one check is added before the first step: the machine is not taken while a web
  browser is running (the start of the night, below). It takes the place of none of the conditions
  asked at each step.
- What runs. The four, each once, in the order `lw-worst`, `ql-speed-default`, `ql-speed-tuned-nolto`,
  `metal-timing`, and nothing else. They run only if I ask for them when the night is set up, having
  closed the other programs myself. Each has its documented command and its kept binary, `lw-worst`
  from the export of 8bb2116 and the other three from that of c5f3473. Nothing is built, and each
  binary's sha256 is compared with the kept one when the night's script starts and again when the hold
  begins, before any step. If one differs, nothing runs.
- What stays as the addition of 2026-12-24 has it. Each step is started only if all of this holds,
  asked before its wait and again after it:
  - the condition above;
  - no web browser is running, and no heavy job is on the machine's list of running ones;
  - there has been no keyboard or pointer input since the hold was taken, the machine is on mains
    power and its lid is open;
  - its quiet stretch, by that addition's test, has lasted as long as its own estimate and at least 5
    minutes: 5 minutes for `lw-worst` and `ql-speed-tuned-nolto`, 6 for `ql-speed-default` and 64 min
    15 s for `metal-timing`;
  - the time left covers its estimate.
  If one of these fails, the step is not started and keeps its run. Once started, it is held to the
  host's rule in `BENCHMARKS.md` as it stands, and that was its last run: if it is withdrawn again, its
  figure is published with its mark and no verdict resting on it is counted.
- The start of the night is chosen as before, 20 snapshots in a row included, with the check added
  here: each of the 20 also asks that no web browser is running, and the script goes on asking until
  the hold is due. If one is, the machine is not taken and the script looks again, because none of
  the four could start. There is no other try in that night once the first step has started. The
  media-analysis daemons are held stopped for the steps and resumed after. Nothing else is paused,
  frozen, closed or slowed, and the system indexer is left alone.
- What it does not settle. If some of the four are left after such a night, this text does not say
  how they run. That needs an addition of its own. No figure of this night's runs of the four is read
  before the night's steps have ended and its files are hashed. If some are left, the addition for
  them says which figures of the others had been read when it was written.
- What has been read. The status and process records of the night of 2026-12-29 and the results of its
  seven steps, which are published above. No figure of any run of the four was looked at for this
  addition. It changes no target, prediction, band, estimate or rule for withdrawing a step.
