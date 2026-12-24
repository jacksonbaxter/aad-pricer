# aad-pricer: what a tape costs, and where the time goes

On linux-zen1, an AMD Ryzen Embedded V1605B (Zen 1 in the generated tables), the AAD tape gives the price and five Greeks in the time of 2.18 pricings of a barrier option, where central bumps take 11, and of 1.79 pricings of a 12-fixing Asian, inside Savine's 3.0 and Capriotti's 2.8; each pricing draws and inverts every normal, work the tape does not record. Against the hand-written adjoint of that Asian the tape costs 1.72 times, past Hogan's 1.25 for Adept, and recording every operation alone costs 1.43. On one thread a published tape outruns the project's 4.0 times on linux-zen1 and 1.99 times on mac-m4max, an Apple M4 Max (M4 Max in the tables), and the gap is in the primal: the project's price-only rate is 12.5 and 4.12 times below the published one.

## What is built, and the two machines

aad-pricer is a C++23 Monte Carlo pricer for Asians, digitals and barriers with its own tape: a forward pass prices and records the path, a reverse sweep gives delta, vega, rho, dividend rho and theta. Around it: a hand-written adjoint of the GBM Asian; a raw SVI fit to Taiwan Futures Exchange (TAIFEX) settlement prices beside an arbitrage-free eSSVI surface; a local-volatility pricer whose tape differentiates each price against three expiries' 15 SVI parameters, and through the fit against the settlements; and a Metal GPU pricer. [BENCHMARKS.md](BENCHMARKS.md) gives the targets and sources. No other AAD tool ran on these machines: every bar is its author's figure on its author's hardware, and no figure divides one machine's time by the other's.

- **linux-zen1**: 8 logical CPUs, under Linux, built by Clang 23.1.4. One-thread runs are pinned to CPU 4, whose SMT sibling is meant to stay idle, and two-thread runs to CPUs 4 and 6. Turbo is on: the AVX2 build's 12-fixing Asian ran at 3.56 GHz, its cycles over its counters' running time. No build contracts to fused multiply-add, so every lane width gives the scalar code's bits. Each figure names its build, `release` (SSE2) or `release-avx2`.
- **mac-m4max**: 16 logical CPUs, under macOS, the same compiler, NEON at 2 lanes. macOS cannot pin a thread, and which core type ran is not recorded.

**How a time is taken.** A workload's variants (`price`, the tapes, the hand adjoint, bumps, lanes) run in one binary under Google Benchmark, 3 repetitions of 5 to 200 batches, each a pass over the paths. Every ratio is of mean batch times in one file, or in two files of one host and build where the sentence names both; behind the opening, the repetitions' coefficient of variation (cv) is 0.053% to 1.44%. Fourteen linux-zen1 timing rows have a cv of 5% or more, a line drawn after the first rows were seen; a figure taken from one carries its cv. Some mac-m4max files come from a rerun in which two other long-running processes of mine on the machine were suspended ([BENCHMARKS.md](BENCHMARKS.md)).

## What one pricing is

"One pricing" is the `price` variant: the production kernels on plain `double`, no tape code, one path at a time: the scalar primal, against the lane pricer below. The three AAD-bench contracts are GBM at a flat 20% volatility with five inputs, `release` build ([each host's tables](RESULTS.md#benchmarks)):

| workload | contract | paths × steps | linux-zen1, ms | a path step, ns | mac-m4max, ms | a path step, ns |
|---|---|---|---|---|---|---|
| barrier | up-and-out call, S0 100, K 120, H 150, 156 weekly dates, 3 years, smoothed (half-width 5) | 500,000 × 156 | 3,756 | 48.2 | 1,277 | 16.4 |
| Asian, 12 | arithmetic Asian call, S0 = K = 100, 1 year | 300,000 × 12 | 177.0 | 49.2 | 57.7 | 16.0 |
| Asian, 252 | the same, 252 fixings | 300,000 × 252 | 3,605 | 47.7 | 1,185 | 15.7 |

Central bumps are 2N + 1 = 11 pricings and forward bumps N + 1 = 6; on these three they measure within 0.94% of that on linux-zen1 and 2.4% on mac-m4max. The barrier's knock-out is smoothed, a ramp of half-width 0.05 of S0 at each date; against the same contract by one-step survival on the same seed, 1.0517, the smoothing's bias on linux-zen1 is −0.122 ± 0.0065 (standard errors combined as independent), 12% of the price.

**What the denominator holds.** Each step of a pricing draws one Philox block and inverts a normal; no input reaches these draws, and the tape records none. On linux-zen1 the AVX2 build's unregistered [compiler record](results/linux-zen1/records/simd-vectorisation-20261202T030627Z.txt) shows the per-step draw loop vectorised 4 wide, and on mac-m4max the records show no vectorised loop inside a path. In numerator and denominator alike, a faster draw loop cannot lower a multiple. What share of a step the draws take is not worked out from the corrected kernel rows; the rest of a step, below, uses the earlier ones.

## Where the time goes

The tape is timed whole and as record-then-rewind; the sweep is the difference. The 12-fixing Asian, linux-zen1, `release` build, with the cv the [RESULTS.md table](RESULTS.md#aad4-asian12-aad-4-aad-5-aad-6) does not give:

| variant | pricings | cv |
|---|---|---|
| hand-written adjoint | 1.04 | 0.14% |
| record and rewind | 1.48 | 0.80% |
| tape: record, then sweep | 1.79 | 0.09% |
| sweep (difference) | 0.30 | |

The barrier records for 0.85 of a pricing beyond its pricing and sweeps for 0.33. The hand adjoint, a pathwise reverse pass, records nothing and skips the paths that end out of the money, 48% of them; the tape records each path before its payoff is known.

**A path step in cycles, linux-zen1, AVX2 build.** [Registered run 2](results/linux-zen1/counters/branch-counts-summary.txt) counted the 12-fixing Asian's four variants in this build's binary. A step draws one 16-byte Philox block, inverts the normal and takes one `exp`, the project's own; the tape records 5.25 statements and 103 bytes a step and the sweep adds 42 bytes of adjoints:

| variant | cycles a path step | instructions a cycle (IPC) | IPC predicted |
|---|---|---|---|
| one pricing | 170.2 | 1.01 | 0.7 to 1.2 |
| hand adjoint | 174.9 | 1.00 | 0.7 to 1.2 |
| record and rewind | 250.4 | 1.64 | 0.9 to 1.8 |
| tape | 299.8 | 2.00 | 0.9 to 1.8, missed |

So recording costs about (250.4 − 170.2) / 5.25 = 15 cycles a statement and the sweep about (299.8 − 250.4) / 5.25 = 9.4, both estimates. The run also formed the rest of a step, the pricing's step less its three kernels timed alone: 59.40 cycles, inside the registered 30 to 90. But two of its terms are earlier kernel rows timed through a function pointer, and its Philox term a row named scalar whose loop the compiler vectorised 4 wide, with repetitions spread 93.1% (cv); at that term's fastest and slowest repetition the rest is 71.07 and 30.00. How a step divides among the draws, `exp` and the rest is not worked out from the corrected rows.

## Absolute speed

The published paths-per-second figures are for the 252-fixing Asian, from one blog, on a CPU it does not name, the tape rows from normals drawn before the timing; the project's are in [RESULTS.md](RESULTS.md#mc-asian252-mc-1-mc-2-aad-4-at-252-fixings-aad-5-aad-6):

| published figure | threads | linux-zen1 | ratio | mac-m4max | ratio |
|---|---|---|---|---|---|
| price only, 1.044 million | 1 | 83,220 | 12.5 | 253,300 | 4.12 |
| tape, 0.197 million | 1 | 48,940 | 4.0 | 98,980 | 1.99 |
| tape, 1.245 million | 8 | 93,210 on 2 | 13.4 | 734,400 | 1.70 |

The tape gap is the primal's: the published tape costs 1.044 / 0.197 = 5.3 of its pricings and the project's 1.70, so 12.5 × 1.70 / 5.3 = 4.0. A path step of the published price-only figure is 3.80 ns, and here 45.0 ns, linux-zen1, AVX2 build.

[Registered run 1](results/linux-zen1/iteration/simd-call-summary.txt) rebuilt the published loop, 252 steps of one `std::exp` and one add over normals drawn beforehand, and timed it beside the C library's `exp` and the project's, in iteration, not as a reported result:

| cycles, linux-zen1, iteration only | measured | predicted |
|---|---|---|
| the published loop rebuilt, a path step | 23.26 | 20 to 28 |
| the C library's `exp`, a value | 18.47 | 16 to 24 |
| the project's `exp` in the same loop, a value | 42.28 | 1.8 to 2.7 times the library's: 2.29 |

The 252-fixing Asian's step in that build is about 45.0 ns × 3.56 GHz = 160 cycles, an estimate from that file's cycles over its counters' running time. The project's `exp`, the inverse normal and the step's bookkeeping are expected to make most of its difference from the rebuilt loop; no run apportions it. I chose to keep this `exp` whatever it costs: the library's may differ from it by up to 2 ULP, while the project's does not depend on the host's library and gives the same bits at every lane width ([src/math/exp.hpp](src/math/exp.hpp)).

## Data layout, in bytes

The tape follows Sagebaum, Albring and Gauger's Jacobian taping: one statement per operation, linear indexing, struct of arrays ([src/ad/tape.hpp](src/ad/tape.hpp)). The active type is 16 bytes, an 8-byte value and a 4-byte index, padded. A statement is 1 byte, its operand count; an operand is an 8-byte partial and a 4-byte index in two arrays, unpadded; so k operands cost 1 + 12k bytes, in chunks allocated once, and the sweep adds 8 bytes of adjoint a statement. A path's tape and adjoints are 1,743 bytes on the 12-fixing Asian, 26,418 on the barrier and 35,583 on the 252-fixing Asian: all inside linux-zen1's 512 KiB L2, the first two inside its 32 KiB L1 data cache. The vector tape shares statements across lanes, an operand carrying a lane mask and a partial a lane; kernels select, not branch.

## Memory

The tape lives in one statement chunk, one operand chunk and their adjoints, 172,032 bytes, and a counting-allocator test sees no allocation after warm-up. NAG's 1.9 MB is a whole run's peak with a per-path tape; an idle process of the `release` bench already peaks at 3.39 to 3.69 MB on linux-zen1. Against Naumann's 1.09, taped over plain peak ([column "RSS / primal"](RESULTS.md#benchmarks)):

| taped over plain peak | barrier | Asian, 12 | Asian, 252 |
|---|---|---|---|
| linux-zen1, one thread | 1.05 | 1.00 | 1.04 |
| linux-zen1, two threads | 1.15 | | 1.11 |
| mac-m4max, one thread | 1.125 | 1.119 | 1.119 |

## SIMD: what lanes buy

The lane pricer is one Highway kernel source at every width. linux-zen1's core runs each 256-bit operation as two 128-bit halves, so a throughput-bound kernel gains at most 2 times from 4 lanes. The kernel bench's rows were measured again on both machines in [a registered run](docs/REGISTERED-RUNS.md#5-the-corrected-simd-bench-three-scalar-forms-of-each-math-kernel-linux-zen1-and-mac-m4max), after a fault in how its scalar side was timed; six mac-m4max steps were withdrawn. The AAD bench's [rows](RESULTS.md#benchmarks):

| workload, machine | lane primal's speed-up | scalar tape, pricings | vector tape, lane pricings | vector tape, scalar pricings |
|---|---|---|---|---|
| barrier, linux-zen1, AVX2, 4 lanes | 1.55 | 2.20 | 2.39 | 1.55 |
| Asian 12, linux-zen1, AVX2, 4 lanes | 1.66 | 1.85 | 2.09 | 1.27 |
| barrier, mac-m4max, NEON, 2 lanes | 0.75 | 2.66 | 1.83 | 2.43 |
| Asian 12, mac-m4max, NEON, 2 lanes | 0.77 | 2.56 | 2.04 | 2.66 |

On mac-m4max the scalar primal is faster on all five AAD-bench workloads, and the vector tape beats the scalar tape on four. Scalar code sends a p in the central region, |p − 0.5| ≤ 0.425, to one rational, while lanes evaluate every region ([src/math/inverse_normal.hpp](src/math/inverse_normal.hpp)); that is expected to be why lanes lose there, and the lane pricer timed with the scalar inverse normal in its place would settle it.

## Branch prediction

Registered run 2 counted mispredicted branches in the binaries behind the reported rows, on linux-zen1 ([its summary](results/linux-zen1/counters/branch-counts-summary.txt)); mac-m4max's harness reads no branch counts. The scalar inverse normal branches once, on the central test; the bench's inputs, an evenly spaced grid in scrambled order, are 85.0% central like independent uniforms. Its counts were taken on the kernel bench's pointer-call form, so they describe the earlier rows, not the corrected ones. The counts cannot say which branch mispredicts.

| kernel or variant | misses, per | predicted | measured |
|---|---|---|---|
| inverse normal, scalar | value | 0.25 to 0.40 | 0.164, missed |
| one-step survival, scalar | path step | 0.3 to 0.8 | 0.334 |
| smoothed barrier pricing | path step | 0.3 to 0.9 | 0.317 |
| one-step barrier pricing | path step | 0.3 to 0.9, within 1.5 times of the above | 0.328 |
| sweep, barrier: tape less record | path step | 0.01 to 0.06 | −0.059, missed |
| sweep, 12-fixing Asian: tape less record | path step | 0.04 to 0.15 | 0.078 |

Four predictions were missed: the scalar inverse normal's misses, the barrier's tape-less-record difference, which came out negative, so that subtraction does not isolate the sweep on that workload, and the tape's IPC in both builds, 2.058 in `release` against 1.0 to 2.0 and 2.003 in AVX2 against 0.9 to 1.8. The registered script judged the counter-reading wrapper cheap, but on the scalar inverse normal the wrapped run was 3.39% below its plain twin in time and 1.135% in cycles, the twin's cv 4.40%, so that test does not bound the wrapper's cost to 1% there; five twins were judged where the registration says four. The sweep was made straight-line before these runs, and that change has no published before-and-after figure.

Run 1 also fed the inverse normal's inputs in [ascending order](results/linux-zen1/iteration/simd-call-summary.txt), where the branch changes direction twice a call:

| ascending against scrambled inputs, a value | predicted | measured |
|---|---|---|
| misses saved | 0.10 to 0.40 | 0.0573, missed |
| cycles saved | 1.5 to 8 | 3.18 |
| cycles a miss | 8 to 25 | 55.4, missed |

## Chosen and kept

- **One tape per worker**, on blocks of 1,024 paths merged in block order, so every estimate is the same bits on any thread count. The 252-fixing Asian's tape runs 1.90 times as many paths a second on linux-zen1's two threads as on one, 7.42 times on mac-m4max's eight, each from that host's one-thread and multi-thread files.
- **Philox keyed on path and step**, one stream for scalar, lanes and GPU, so draws do not depend on how paths map to lanes and threads.
- **One statement per operation.** Adept, behind the 1.25 this tape misses, is built on expression templates ([Hogan, 2014](https://www.met.reading.ac.uk/~swrhgnrj/publications/adept.pdf)), which record each whole expression at once. None is built here. One is expected to reassociate the partial products and so move the low bits the reference fingerprints pin; neither that change nor the saving is measured.
- **A central fast path in the scalar inverse normal**, kept although any faster primal raises every tape-over-price ratio: tape and hand adjoint save the same cycles as the price.

## Tried and not made the default

- **The zero-adjoint skip.** The sweep reads no operand of a statement whose adjoint is zero. 86% of the barrier's paths pay nothing, and its tape drops from 2.18 to 2.00 pricings on linux-zen1, from 2.66 to 2.14 on mac-m4max. With it, Hogan's worst case (below) is 5.4% slower on linux-zen1 and the 12-fixing Asian 0.78% on mac-m4max; no run shows why. The bar, set before measuring, was a default at least as fast everywhere, so it stays a variant. Other chunk sizes, timed in iteration, passed no margin set before measuring.

## The Lax-Wendroff worst case

Hogan's Lax-Wendroff advection loop, 100 points, 2,000 steps, 100 inputs, is the published worst case for a tape ([Table I](https://www.met.reading.ac.uk/~swrhgnrj/publications/adept.pdf)). In the first file, linux-zen1, `release` build, its 201 central and 101 forward bumps took 56.9 (unsteady, cv 22.8%) and 28.5 (unsteady, cv 22.8%) of its pricings, the cv being `price`'s, so the file was unsound. Registered run 4 reran it under a rule fixed first: a file is sound when every variant's cv is under 1% and the bumps are within 2% of 201 and 101 pricings. The rerun's price and tape were steady, cv 0.36% and 0.32%, but its bumps took 2.51% and 2.74% more than that, so it is unsound on the bump term alone and, by the rule, no ratio of either file is read beside Adept's.

The [rerun](results/linux-zen1/lw-worst-20261201T222458Z.txt) against registered run 4's predictions:

| quantity | predicted | measured, rerun |
|---|---|---|
| sound by the rule | yes | no, missed |
| price, ms a call | 0.120 to 0.145 | 0.1291 |
| tape over price | 80 to 100 | 93.1 |
| hand-coded adjoint over price | 2.0 to 2.5 | 2.38 |

So the tape measures 93.1 times this price against the 32 to 33 Hogan gives for Adept, which is not a registered comparison: the rerun fails the rule. In linux-zen1's unregistered `release` compiler [record](results/linux-zen1/records/unit-vectorisation-aad_workloads-20261202T131235Z.txt) the advection step's two loops are listed as vectorised. The predicted ranges came from the first file's figures. A pricing inside the bumps took 0.1324 and 0.1317 ms in the first file and 0.1324 and 0.1327 ms in the rerun, against 0.1291 ms alone; why is not established. The loop records 691 statements a step, and tape and adjoints reach 40.9 MB against linux-zen1's 4 MiB L3.

## The option data, and the surface

The surface is fitted to one trade date, 2024-11-15, of TAIFEX TXO settlement prices, European index options. These are exchange settlement prices, not tradable quotes: when an option has not traded in the last 15 minutes, TAIFEX sets its settlement. The expiries anchored by trading are 5, 12 and 33 days out, so the surface reaches 33 days ([README.md](README.md), "Data").

Doubts remain ([docs/NOTES.md](docs/NOTES.md), "Option chain"): the licence chain is reasonable, not express, and TAIFEX's own terms are ambiguous; the licence covers the open file only; the web archive's terms of use could not be read; the file has one capture and no fallback; and there is one date only.

The fit is De Marco and Martini's quasi-explicit raw SVI over a 9 × 9 grid, then Nelder-Mead from the 5 best points, against Corbetta's 4 bp, an eSSVI fit to SPX option mids; Zhang, Lin and Lu's 0.73, a mean over a CSI 300 contract's life; and Le and others' 15 ms for a quasi-explicit fit of 100 steps on an unnamed computer; the bars are the column [RESULTS.md](RESULTS.md#reports) does not have:

| slice | raw SVI, bp of the forward (bar 4) | eSSVI, bp | implied-vol RMSE, vol points (bar 0.73) | fit time on linux-zen1, median of 50, ms (bar 15) |
|---|---|---|---|---|
| 5 days | 0.287 | 0.450 | 0.958, missed | 237.4, missed |
| 12 days | 1.132 | 1.174 | 0.410 | 112.4, missed |
| 33 days | 1.231 | 1.603 | 1.397, missed | 170.0, missed |

At most 81 grid points and 3,000 Nelder-Mead evaluations make at least 77 µs an evaluation on the 5-day slice, against their 150 µs a step; the evaluation count is expected to be most of the time gap, which a rerun counting evaluations would settle.

The fit is not arbitrage-free, and nothing is repaired: every slice sits at the slope bound b(1 + |ρ|) = 4, the bound De Marco and Martini's method carries (Lee's 2 is a separate wing check), with negative density (Gatheral and Jacquier's g down to −28.9), and adjacent slices cross. The local-vol contracts, an arithmetic Asian call and down-and-out calls, mature with the 33-day slice. Local vol is floored at 1% where total variance falls with maturity or the formula gives less, on 0.4% of the Asian's 138,412,032 path-steps, and capped at 200% on 52.

Sensitivities to the settlements, which SVI-10's name calls market quotes, go through the fit by the implicit function theorem: the fit's optimality conditions, active slope bound included, are differentiated with the exact Hessian, taken forward over reverse on a second-order tape ([src/svi/calibration_adjoint.hpp](src/svi/calibration_adjoint.hpp)), and tested against a closed-form Jacobian on hand-made slices. On the real chain a registered bump-and-recalibrate check fails 24 of 3,420 comparisons on linux-zen1 and 20 on mac-m4max: 20 prices of the two barriers on each, worst 28.76 and 20.03 times their tolerance, and on linux-zen1 four parameters, worst 1.045 times.

## Barrier treatments and their bias

Registered run 3 priced Broadie, Glasserman and Kou's down-and-out call (S0 = K = 100, H = 95, σ 0.3, r 0.1, q 0, T 0.2, 50 dates) under exact GBM steps on the production tape, 4,194,304 paths, each treatment against its contract's reference: the closed form under continuous monitoring, the recursion at the 50 dates. Its rule, fixed first: an "unbiased" row holds within t standard errors, t the Bonferroni value over nine expectations at a family-wise 0.01, 3.4178, and a "biased" row beyond it. [Bias over its standard error](RESULTS.md#bias-of-each-barrier-treatment-under-exact-gbm-steps-value-and-pathwise-delta-by-the-production-tape-against-the-oracle-values), with why:

| treatment, contract | value | delta | registered | why, as mathematics |
|---|---|---|---|---|
| bridge, continuous | −0.74 | −0.55 | unbiased, both | each step is weighted by the exact probability of not crossing between its ends |
| sampled crossing, continuous | −0.71 | −1,824.13 | value unbiased; delta measured, nothing asserted | of the value: a uniform drawn against that probability each step, then a hard indicator, the same expectation |
| one-step survival, discrete | −0.64 | −1.09 | unbiased, both | each step is drawn on the live side and weighted by the probability of surviving that date |
| hard indicator, discrete | −0.64 | −1,421.21; against the naive limit −1.23 | value unbiased; delta biased (predicted −2,100 to −1,100), unbiased against the naive limit | an indicator's pathwise derivative is zero almost everywhere, so the barrier's part of delta is lost and the naive limit's is left |
| bridge on the discrete contract | −121.19 | 51.19 | value biased; delta measured | a bridge prices continuous monitoring, not the 50 dates |
| smoothed, half-width 0.005, 0.01, 0.02 of S0 | −5.25, −19.01, −70.80 | 1.07, 8.45, 41.01 | measured; predicted values −7.6 to −1.4, −22.9 to −10.5, −79.4 to −44.4 | a ramp in place of the indicator; the bias grows with the half-width |

The verdict is every-expectation-holds, and 4 of its 7 unbiased legs were already known: the bridge's and one-step survival's value and delta, committed at this seed on 2026-10-31. The ratio of the smoothed biases, 3.61 (3.72 in standard errors), is inside the registered band of 3.0 to 4.5; a quadratic law gives 4, and this run does not establish it. The four unbiased value legs share their paths, so they are one draw, not four confirmations. A pass of an unbiased row is a failure to detect a bias at this N, not a proof that there is none: it rules out only a bias larger than about 0.0145 in value.

On the surface, a committed run on linux-zen1 estimates [the Euler bias](RESULTS.md#euler-bias-left-at-n--4-2-delta4-resolved-if-beyond-2-se) left at 4 sub-steps between dates, on coupled draws and assuming first-order convergence: beyond two standard errors on the Asian, about 0.1% of its price, and on both continuous-barrier treatments; within them on the three discrete ones.

## The GPU: prices and their precision, no timing yet

AAD does not run on the GPU: I chose not to add the risk of a second hand-written adjoint, and Metal's shading language has no `double` for the accumulation. The Metal backend prices the GBM Asians and the one-step barrier in float32; at 16,777,216 paths it differs from the double kernels on the same uniforms by at most 0.00062 of the standard error, against 0.01, a reading of du Toit, Lotz and Naumann's "orders of magnitude".

## Every missed target

Six mac-m4max targets wait for steps withdrawn under that machine's rule, for other activity or a missing process record: four for steps withdrawn twice, with one run left, and two, the inverse normal's scalar bar and some lane speedups, for steps withdrawn once. The table gives each missed target once: one missed row a machine, the others' count, and why; every row is in [RESULTS.md](RESULTS.md).

<!-- GENERATED: scoreboard -->

Every target, by machine: Zen 1, 26 judged: 10 met, 10 missed, 6 met in part, 0 waiting; M4 Max, 28 judged: 16 met, 10 missed, 2 met in part, 6 waiting, 1 of which is also counted as missed, on another condition; by tests that name no machine, 6 judged: 5 met, 1 missed, 0 met in part, 0 waiting. [Every verdict, with its file](RESULTS.md#verdicts).

<!-- END GENERATED: scoreboard -->

<!-- GENERATED: missed targets -->

### Speed bars set on other machines

Each bar was timed on another or an unnamed chip, on more threads, or with its normals drawn before the timing; the project's are timed on one or two threads of linux-zen1 or up to eight of mac-m4max.

| target | Zen 1 | M4 Max | by a test | why |
|---|---|---|---|---|
| same, with five Greeks by tape: 0.197 million paths/s, single thread (MC-2) | scalar tape: 48,940 paths/s against 0.197 million paths/s, missed, by 4.0 times; and 1 more | scalar tape: 98,980 paths/s against 0.197 million paths/s, missed, by 2.0 times; and 1 more | - | The bar times no draws, the project's does; against the post's fresh-draw 0.127 million the scalar tape misses by 2.6 times on linux-zen1, 1.28 on mac-m4max. |
| value and five Greeks, eight threads: 1.245 million paths/s, stretch 5.41 (MC-3) | scalar tape: "the scalar tape (`release`, SSE2, scalar code) 9.321e4 paths/s, missed by 13.4 times"; and 2 more | 8 threads: scalar tape: "the scalar tape (`release`, NEON, scalar code) 7.344e5 paths/s, missed by 1.70 times ... on 8 threads"; and 2 more | - | linux-zen1 runs two threads against the source's eight; one against one, the gap is 4.0. mac-m4max's eight miss by 1.70 scalar, 1.60 in lanes. |
| NEON European: 18.2 million paths/s, serial (MC-4) | scalar: "the scalar pricer, as built, 12.7 million paths/s (78.75 ms a call) against the bar's 18.2 million, missed by 5.501 million, 1.433 times" | - | - | The bar is from an unnamed Apple laptop; the same scalar pricer meets it on mac-m4max. |
| xoshiro256++: 0.58 ns per 64 bits, 0.33 cycles per byte (RNG-2) | ns per 64 bits: "1.09 ns per 64 bits (0.5717 ms a call) against the bar's 0.58. Missed, by 0.5105 ns, 1.88 times"; and 1 more | ns per 64 bits: "0.6771 ns per 64 bits (0.3550 ms a call) against the bar's 0.58. Missed, by 0.09708 ns, 1.167 times"; and 1 more | - | The bar was timed on a newer AMD core than linux-zen1's, at a fixed clock. |
| inversion speed: 180 ns (SVI-2) | "357.5 ns per inversion. Missed, by 177.5 ns, 1.99 times" | - | - | The same code meets the bar on mac-m4max. Expected cause: linux-zen1's older core; timing it on a newer x86 core would test that. |

### Costs of the design choices

Each target here meets a choice made and kept: one statement per operation, one tape per worker, the project's own exp, lanes that evaluate every inverse-normal region, and the fit's budget. Where no run shows the cause, the reason gives the expectation.

| target | Zen 1 | M4 Max | by a test | why |
|---|---|---|---|---|
| barrier, multi-threaded: multiple 2.86, stretch 1.64 (AAD-3) | fastest primal: scalar tape: "the scalar tape 3.56, missing 2.86 by 0.70 (unsteady, cv 5.8%) ... Against the fastest primal"; and 2 more | scalar primal: stretch: "Misses the stretch 1.64, by 0.90 ... Against the scalar primal: 2.54"; and 1 more | - | mac-m4max: 2.54, over the stretch by 0.90. The stretches assume expression templates, which took Savine from 1,000 to 575 ms; none is built here. linux-zen1's row divides by a 4-lane pricing, tape cv 5.8%. |
| within 1.25 times a hand-written adjoint (AAD-5) | 12 fixings: tape: 1.72 times the hand-written adjoint against within 1.25, missed, by 0.47; and 3 more | 252 fixings: tape: "tape time over hand-adjoint time: 2.36 at 12 fixings and 2.54 at 252. Missed, by 1.11 and 1.29"; and 3 more | - | Recording alone costs 1.43 and 1.40 times the hand adjoint on linux-zen1, 1.75 and 1.82 on mac-m4max (12, 252 fixings); the skip saves only sweep work. |
| peak RSS at most 1.09 times the primal (MEM-5) | two threads: "1.15 and 1.11 on two threads (`aad3-barrier-mt`, `mc3-asian252-mt`), missed by 0.06 and 0.02" | 8 threads: "1.62 and 1.63 on 8 threads, unpinned (`aad3-barrier-mt`, `mc3-asian252-mt`), missed by 0.53 and 0.54"; and 1 more | - | Eight threads: 1.62 and 1.63, by 0.53 and 0.54. Each worker reports 172,032 tape bytes (chunks, adjoints); barrier: two are 344,064 of linux-zen1's 565,248 added bytes, eight 92% of mac-m4max's; one there adds 278,528 to a 2.23 MB pricing. |
| arithmetic Asian, 252 fixings, price only: 1.044 million paths/s, single thread (MC-1) | scalar primal: 83,220 paths/s against 1.044 million paths/s, missed, by 12.5 times; and 1 more | scalar primal: 253,300 paths/s against 1.044 million paths/s, missed, by 4.1 times; and 1 more | - | Expected: the project's own exp, the inverse normal and the step's bookkeeping; no run apportions them. |
| inverse normal speed: 47 cycles scalar, stretch 9 cycles vector (RNG-4) | 47 scalar: "47 scalar: missed by 3.726 cycles, 1.079 times, 50.73 cycles a value"; and 1 more | stretch 9 vector: "stretch 9 vector: missed by 38.98 cycles, 5.331 times, 47.98 cycles a value at 2 lanes" | - | The gap is expected to be mostly the source's single precision against double and, in lanes, every region evaluated; no run separates them. The scalar bar is not judged on mac-m4max: its step was withdrawn. |
| calibration time: 15 ms per slice, stretch 3 ms (SVI-7) | 202411: 237 ms median on 202411 settlements against 15 ms per slice, missed, by 222.35 ms; and 3 more | 202411: 80.3 ms median on 202411 settlements against 15 ms per slice, missed, by 65.27 ms; and 3 more | - | The budget of 3,000 evaluations, against the source's 100 steps, is expected to be most of the gap; a run counting evaluations would settle it. |

### Accuracy bars set on other data

The bar comes from fits to another market's prices over many days, so it is a level to read beside, not one this data must reach.

| target | Zen 1 | M4 Max | by a test | why |
|---|---|---|---|---|
| raw SVI implied-vol RMSE: at most 0.73 vol points per slice (SVI-11) | 202412: 1.4 vol points on 202412 settlements (33 days) against at most 0.73 vol points per slice, missed, by 0.67 vol points; and 1 more | 202412: "0.958, 0.410 and 1.397 vol points for 202411, 202411W4 and 202412 ... Missed on 202411, by 0.228, and on 202412, by 0.667"; and 1 more | - | mac-m4max: 0.958 and 1.397 vol points, by 0.228 and 0.667. The bar is a contract-life mean of intraday fits to another index; the project's is one day's settlements, many set by the exchange. |

### The measure, not the code

The figure counts something besides the code under test: a scalar tape over a lane pricing, a whole process's memory, or an error outside the range the source tested.

| target | Zen 1 | M4 Max | by a test | why |
|---|---|---|---|---|
| barrier, general tape, single thread: multiple below 3.0 (AAD-1) | fastest primal: scalar tape: "the scalar tape 3.41, missed by 0.41 ... Against the fastest primal" | - | - | The scalar tape is divided by the AVX2 build's 4-lane pricing; like for like, scalar over scalar gives 2.20 and lanes over lanes 2.39. |
| arithmetic Asian: multiple 2.8 (AAD-4) | fastest primal: scalar tape: "the scalar tape 3.06 at 12 fixings, missed by 0.26 ... Against the fastest primal" | - | - | The scalar tape is divided by the AVX2 build's 4-lane pricing; like for like, scalar over scalar gives 1.85 and lanes over lanes 2.09. |
| peak memory at most 1.9 MB with a per-path tape, n = 10, and 7.1 MB at n = 222 (MEM-3) | "(`release`): missed. Peak RSS of the whole process running the tape on one thread is 3,825,664 to 3,883,008 B (`aad1-barrier`, `aad4-asian12`, `mc-asian252`), over 1.9 MB by 1.93 to 1.98 MB" | "(`release`): missed. Peak RSS of the whole process running the tape on one thread is 2,473,984 to 2,506,752 B, over 1.9 MB by 0.57 to 0.61 MB" | - | Peaks 3.83 to 3.88 MB, by 1.93 to 1.98, on linux-zen1; 2.47 to 2.51, by 0.57 to 0.61, on mac-m4max. The bar is a run's peak, these a process's: idle, 3.39 MB or more on linux-zen1, 2.10 on mac-m4max. |
| inverse normal: accuracy 6.0e-16 maximum relative error (RNG-3) | - | - | "Measured: missed. Maximum relative error 8.39e-16 at p = 0x1.4f72c68e4f73ep-619, 1.4 times the target" | The worst error, 8.39e-16 or 1.4 times the bar, lies far below the probabilities Wichura tested; a run over his range would say whether the kernel meets the bar there. |

### Open

No published run establishes the cause of this row; the reason says what iteration runs point to.

| target | Zen 1 | M4 Max | by a test | why |
|---|---|---|---|---|
| market-quote sensitivities through calibration (SVI-10) | registered bump-and-recalibrate check: "FAIL, so the registered check is missed ... the bump-and-recalibrate check as registered" | registered bump-and-recalibrate check: "FAIL, so the registered check is missed ... the bump-and-recalibrate check as registered" | - | Worst 28.76 and 20.03 times tolerance, on 24 and 20 of 3,420 comparisons; no published run shows why. Expected: floored path-steps kink barrier prices (a finer-h check, decided against, would settle it); C-library differences fail linux-zen1's parameters (host-independent listings would). |

<!-- END GENERATED: missed targets -->

## How a figure gets onto a page

Each of 147 reference comparisons has two tests set before the run: the distance within its bound, and its standard error under a ceiling. On mac-m4max, with the production pricer and tape, 145 pass both; the two barriers' sensitivities to the 12-day slice's SVI ρ have standard errors of 11.30 and 11.32 index points per unit of ρ, over ceilings of 8.16 and 7.23, and stay failures. RESULTS.md is generated from the results files and checked against a regeneration, and a fault-injection runner shows each seeded fault's check failing for its stated reason; [some checks cannot fail](docs/KNOWN-DEFECTS.md#a-check-that-cannot-fail-or-lets-something-through).

The same check reads this page: every number on its hand-written lines, the missed table's reasons and its group paragraphs has a row in a committed table. The docs tool reads the 231 rows of a computed kind against the results file each names or BENCHMARKS.md's target headings. The 272 literal rows, arithmetic across files or a figure no results file holds, are held by [`scripts/check_writeup_figures.py`](scripts/check_writeup_figures.py) with the recipes in `scripts/writeup_recipes.csv`: 157 recomputed from committed files, 105 found as written on the line their recipe names, and 10 that nothing holds, each named. Neither reads the words around a number, nor whether a recipe suits its sentence, so a verdict word such as "met" or "faster" is held by nothing; nor which way a figure is compared, its unit, what it is of, or where links point.

## What to change first

Recording fewer statements a step and specialising the sweep for one and two operands is expected to bring the tape nearer the hand adjoint, and timing the primal over normals drawn beforehand to narrow the gap to the published price-only figure; rerunning the same benches would show both.
