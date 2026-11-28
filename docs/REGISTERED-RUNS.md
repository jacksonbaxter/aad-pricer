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
