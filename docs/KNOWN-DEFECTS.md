# Known defects left in the measured code

Measured code is the code a published benchmark times, or whose output a published figure rests
on: most of `src/`, `bench/`, the measured tools under `tools/`, the bench presets and
`scripts/run_bench.sh`. If it changes, every figure resting on it is measured again under a
prediction committed first. So where a defect there changes no published figure, I chose to leave
the code alone; the defect is stated here, with what shows which figures it can reach and what
would fix it at the next measured run. An entry with no command shown is seen by reading the lines it names. Five
entries are not of measured code: one is of the build's input, a third-party archive the build
fetches, one is of a sentence the results tool wrote, which has been corrected, not left,
one is of a test of the fault runner that failed once in the hosted CI, its cause not established,
one is of the measured-sources check, which failed in the hosted CI after I rewrote this
repository's history, and one is of a call between the scripts that the hosted Linux jobs'
Python refused.
`scripts/check_measured_sources.py` holds the code of every measured file to the commit its
figures were measured at. Only under its rule `exact` does it hold every byte, comments included.
Under its other rules it does not hold what a comment says, apart from the few cases its header
gives (such as a `#!` first line, or a comment after code on its line in a shell or CMake file),
though rules `c` and `hash` hold the lines a comment takes. It does not hold the files it does
not list that are cited here: the build files, the fuzz target and the tests.

## A figure's description says more than the code does

### The scalar math kernels' published rows are timed through a call per value

The four scalar rows of the kernels (exp, log, inverse normal, normal CDF) in both machines'
`simd-math` files of 8bb2116, `simd-math.<kernel>-scalar`, time each kernel by calling it through
a function pointer once per value; a lane row calls its array function once per array of
1,048,576 values, the lane kernel inlined in its loop. The bench keeps that loop, on which no
verdict rests, as the `<kernel>-indirect` row
(`bench/simd_bench.cpp:563-568`, `f` a `double (*)(double)`,
`:310`; a lane row's call, `:595`).
*Reaches:* those four rows, and SIMD-1's kernel ratios and RNG-4's scalar cycles a value
wherever they are read from them, which `BENCHMARKS.md` says carry the call; not the lane rows,
Philox or xoshiro256++, whose scalar sides call the generator directly
(`bench/simd_bench.cpp:436` and `:491`), or any other workload. Philox's
scalar row of 8bb2116 on `linux-zen1` carries another note: the compiler vectorised its loop
4 values wide (`results/linux-zen1/records/simd-vectorisation-20261202T030627Z.txt`, the compiler's record of
that build, made under no registration).

*Measured, on `linux-zen1` only and iteration only:* registered run 1 (`docs/REGISTERED-RUNS.md`)
timed each kernel's loop as the published rows have it (`indirect`) against the same loop calling the
kernel directly with vectorising switched off (`scalar-inline`), five runs of each. It judges
Delta, the share of the indirect form's cycles that the scalar-inline form does not spend,
against twice the spread s, the larger of the published row's cv and the range of the five
indirect runs over their median (`results/linux-zen1/iteration/simd-call-summary.txt`,
`:28` to `:31`):

- exp: Delta 5.22%; s 0.890%, the indirect runs' range (the published cv is 0.686%): outside.
- log: Delta 17.14%; s 0.252%, the range (cv 0.115%): outside.
- inverse normal: Delta 9.80%; s 3.027%, the range (cv 0.805%): outside.
- normal CDF: Delta 2.60%; s 2.332%, the range (cv 0.213%), so the rule's letter puts it within
  2 s. That range was set by one indirect run, 129.420 cycles a value
  (`results/linux-zen1/iteration/simd-call-normal-cdf-indirect-20261201T201807Z.txt`), and a login to the host, at
  20:18:14Z on 2026-12-01, fell inside that run.

*Verdict, by the registration's rule* (`results/linux-zen1/iteration/simd-call-summary.txt:42`): three kernels are outside the spread,
so the bench is corrected. Since 4e27cdd each kernel's scalar side is three rows over the same
inputs: `novec`, a loop calling the kernel directly with vectorising, interleaving and unrolling
switched off; `plain`, the same loop as the compiler makes it; and `indirect`. Registered run 5
(`docs/REGISTERED-RUNS.md`) measures every row of `aadp_bench_simd` again on both machines at
one commit, its predictions registered first; registered run 1 ran on `linux-zen1` only. Its
runs show the compiler vectorising the plain loop for exp and log on `linux-zen1` (`direct`,
19.15 and 24.08 cycles a value, against 42.28 and 52.03 for `scalar-inline`), so the corrected
bench times both `novec` and `plain`. `results/retired-names.csv` names the rows that take the place
of the old ones.

*Corrected and measured, 2026-12-24:* registered run 5's rows are in on both machines, and the files
of 8bb2116 are in `results/<host>/replaced/`, from which no page takes a figure. On `linux-zen1`
every scalar form of every kernel stands; RNG-4's 47 cycles stays missed there, on a row with no call
a value. On `mac-m4max` six of the run's 32 steps were withdrawn, `simd-math-inverse-normal-novec`
among them, so RNG-4's 47 cycles, met there on the old row, is not judged until that step has run
(`docs/REGISTERED-RUNS.md`, entry 5, the addition of 2026-12-24).

*Added 2026-12-29:* the six have run, in the night of that date, and all stand, so every row of the
run is in on both machines. RNG-4's 47 cycles is met on `mac-m4max` on the row with no call a value,
17.38 cycles (the same entry, the addition of 2026-12-29).

### The hand-versus-tape check applies a wider bound than its header states

`bench/aad_checks.hpp:11-18` against
`bench/aad_checks.cpp:84` and
`:282-283`: the code doubles the
stated underflow term and adds 2^-50 of the bound, 2^-1072 and 2^-52 (|hand| + |tape|) a batch.
*Unaffected:* every term widens the bound. The files print the largest distance over the applied
bound (`check hand-vs-tape`): at most 3.554e-06 on the pricer workloads and 7.656e-05 on
`lw-worst`. By reading, the applied bound is at most about twice the stated one; it has not
been recomputed from a run. *Fix (next measured run):* state the applied bound.

### Tape bytes per path are computed from the counts

`bench/aad_workloads.cpp:633-634` forms
`bytes_per_path` from the statement and operand counts by MEM-2's own formula, and the tape's
memory report (`src/ad/tape.cpp:290`) multiplies its counts by the same
sizes, so their agreement in the results files is not a measurement. *Unaffected:* the sizes
are asserted at compile time (`tests/ad/memory_test.cpp:47-48`), and
`TapeMemory.HeldBytesAreTheChunksAndTheAdjointsAlone` (`tests/ad/allocation_test.cpp:285`)
counts what a fresh tape asks the allocator for while it records 262,143 statements and 262,142
operands in 32 chunks, through replaced global allocation functions. It asserts that this is at
least the stated layout of the chunks and adjoints and at least the tape's own report, and no
more than 4,096 B over that report
(`tests/ad/allocation_test.cpp:322-328`); it prints its figures on every run. Beyond the
report the tape keeps its two vectors of chunk pointers, 8 B and 24 B a chunk
(`src/ad/tape.hpp:281-282`), so 1,024 B for 32
chunks, which the bound lets through by design; an extra under 4,096 B a tape the test cannot
see.
*Fix (next measured run):* the bench prints the bytes the tape holds beside the formula's.

### The local-volatility timing title says "one thread" whatever ran

`tools/local_vol_report/main.cpp:760`.
*Unaffected:* both `lv-timing` files record `threads 1` in `report_timing`. *Fix (next measured
run):* the count in the title.

### The Metal report's text names the lane ceiling, but times 2 lanes

`tools/metal_report/main.cpp:496-497` against
`:532`; a build with one lane would throw. *Unaffected:* it is text, NEON's ceiling
is 2, and the one published Metal file is from table mode (its `report_tool` line). *Fix (next
measured run):* print both; refuse fewer than 2 lanes.

### The reference values' header overstates

`tools/quadrature/quadrature.cpp:868`, line 2 of
`references/oracle_values.csv`: 12 decimals make a change from another maths library unlikely,
not impossible, since a value within that library's rounding of a half unit in the 12th decimal
prints differently. Whether any committed row is that close is not checked. *Unaffected:*
values print by `%.12f` (`tools/quadrature/quadrature.cpp:872`), apart from this text, and a ctest
test regenerates the file and compares it. *Fix (next measured run):* "except at a rounding tie".

### A comment says local volatility needs no kernel change

`src/pricer/model.hpp:10-11`; the
local-volatility pricer runs its own sub-stepped kernels
(`src/pricer/local_vol.cpp:156`). *Unaffected:* a comment. *Fix (next measured
run):* name those kernels, equal to these at one step.

### Two printed labels name a stage and a research note

`bench/aad_workloads.cpp:89` prints "(stage 7)" into the `differences` line of the
published `aad1-barrier` and `aad3-barrier-mt` files and of registered run 2's `aad1-barrier`
runs under `results/linux-zen1/counters/`: it names the stage that later built the
local-volatility pricer (`docs/NOTES.md`, "Stage 7a: local volatility off the raw SVI surface"),
which the barrier workload's source prices and this workload does not.
`tools/quadrature/quadrature.cpp:693` begins a failure message of the reference tool's
check with "E31", the label of a research note that is not in the repository; the check itself
compares against El Babsiri and Noel's published down-and-in values, and the message prints only
if that check fails. *Unaffected:* text. The published files are records and are not edited.
*Fix (next measured run):* the facts in place of both labels.

### A comment in measured code cites a file no reader can open

The comment at `src/f32/float_kernels.hpp:228-229`, which says that fast math may reassociate
`(t - sum) - y` to zero, cites a notes file by name and two of its entries by id; none of them
is in the repository. *Unaffected:* a comment; no figure rests on it. It stays because
`cmake/area_metal.cmake` embeds the file's text, comments included, in the Metal library
string compiled into the binary, so any change to it changes what the measured GPU rows were
built from (`scripts/measured_sources.csv`, rule `exact`). *Fix (next measured run):* the
facts in place of the citation.

### Two float32 headers cannot share a translation unit under GCC

The enumerator `SetupError::kSpan` (`src/f32/cpu_pricer.hpp:34`) shadows the
namespace constant `kSpan` (`src/f32/contracts.hpp:64`), which g++ 14.2 reports under
the project's own `-Wshadow -Werror` when one unit includes both. No unit of the build includes
both, and clang does not warn. *Unaffected:* no published figure; the header test keeps the two
in different units and says why (`cmake/area_headers.cmake:24-31`). *Fix
(next measured run of the float32 and GPU rows):* rename one.

### The quote sensitivities are taken where the fit stops

`src/svi/calibration_adjoint.hpp:1-2` says the sensitivities are those at the constrained optimum
of the fit. `CalibrationAdjointOf` takes them at the fitted parameters, where the search stopped.
On one set of made-up quotes, the library's quote sensitivities, taken where the fit's search
stops rather than at its exact optimum, were off by up to 7 parts in 100,000; one Newton step to
the optimum brought them within the check's tolerance. *Reach:* the sensitivities in the published
`qs-report` and `qs-check` files. The `newton_` columns of `RESULTS.md` give the distance to the
optimum on the captured chain, below 7e-8 in every parameter; what it does to the sensitivities
there was not measured. `tests/acceptance/quote_sensitivities_test.cpp` takes that step itself
before it compares. *Fix (next measured run):* the library takes it before it differentiates.

## A check that cannot fail, or lets something through

### `aadp_bump_study --verify` trusts each row's limit

`bench/bump_study_main.cpp:254` checks the stable flag against the table's
limit, never that the limit is R(h) + R(h/2) (`bench/bump_study.cpp:107`).
*Unaffected:* in `bench/bump_size_study.csv` each pricer row's limit is its round-off plus the
next row's, to the bit, recomputable from the file. A `lw-worst` row is the step's worst input
(`bench/bump_study.cpp:198-212`), whose next round-off the table may not hold. *Fix
(next measured run):* recompute the limits in `--verify`.

### The FP-state check reads no rounding mode, and the calling thread only

`src/platform/fp_state.cpp:41-52`. *Unaffected:* every file of a measured run under `results/` (not the
two fault-injection reports, or the summaries and the compiler's records, which are not runs)
records the register in `fp_state` (MXCSR 0x1fa0, 0x1fb0, 0x1fb2 or 0x1fba on `linux-zen1`; FPCR 0x0 on
`mac-m4max`), each with round to nearest in its rounding field. The worker threads' state
is not shown. *Fix (next measured run):* require the rounding field; say it is per thread.

### A two-CPU mask reads as pinned for a one-thread row

`src/platform/affinity.hpp:15-21`,
`src/platform/affinity.cpp:30-31`. *Unaffected:* `linux-zen1`'s `pinned_cpus` is
`4` except in the five files of runs on 2 threads, `4,6`: the four `aad3-barrier-mt` and
`mc3-asian252-mt` files and registered run 3's `barrier-bias` file. Since b3b7e94 the stamp,
which runs after the measured process and is not measured code, refuses a pin to more CPUs than
the run records threads (`src/results/stamp.cpp:189-193`), and the
docs tool rereads that rule on every committed reportable file. *Fix (next measured run):* compare
the mask with the thread count in the measured code too.

### The SVI fit tool's surface check cannot go false

`tools/svi_fit/main.cpp:293`: `FitChain` returns one entry per slice, fitted or not.
Also `Phi/(n-5)` (`:140`,
`:412`) divides by zero at 5 settlements, which the fit accepts.
The eSSVI report divides the same way: `tools/essvi_report/main.cpp:392` and `:798` give the raw
fit's Phi/(n-5) for each slice, and its surface line divides by n-9 and n-15 (`:432`,
`:810`), zero or negative at 9 or fewer and at 15 or fewer settlements.
*Unaffected:* `:286` checks the same fits; the published slices have 65, 51
and 64 settlements (the `quotes` column of the `svi-fit-report` files, and of the
`essvi-fit` files, whose surface row has 180). *Fix (next measured run):* test each slice's fit; n/a where a divisor is not positive.

### The quote-sensitivity check does not require its alternative fits to converge

`tools/quote_sensitivity_report/main.cpp:899-912`: the refit error, which widens the SVI-10
check's tolerances, takes any alternative fit that returns, where the bumped refits
(`:885`) require convergence and the same active bounds. A refused fit
gives `{inf}`: one entry inf, four 0. *Unaffected:* all 15 refit errors in both `qs-check` files
are finite and nonzero. `RealAlternativeFits`
(`tests/svi/alternative_fit_realdata_test.cpp:100`, `:131`) repeats those fits on the captured chain and
requires each to converge and keep the active bounds; it prints the refit errors, does not
compare them with the published files, and skips without the captured data. Two other tests
build a refit error of their own: `tests/svi/calibration_adjoint_test.cpp:656-667` refits a
generated slice on the same two grids under its own slope bound (`:647-648`) and requires
convergence, and `tests/svi/quote_sensitivity_realdata_test.cpp:141-153` refits as the tool
does and requires only that each fit returns (`:149`). *Fix (next measured
run):* one shared refit error requiring both.

### The report tools' tests take the tools' text as their oracle

`tests/svi/*_tool_test.cpp` compare figures with the tool's printed text, since the helpers
they would test (`HessianDifference`, `tools/quote_sensitivity_report/main.cpp:338`; `MeasureBias`,
`tools/local_vol_report/main.cpp:481`) are file-local functions in the tools' `main.cpp`, and the
text prints their results, not their inputs. No figure rests on these tests: they copy figures,
they do not produce them. *Fix (next measured run of those tools):* the helpers move, unchanged,
into a header a unit test can include, each with a hand-worked test.

## A value wrong at inputs no published run had

### Fit error overflow

`MeanAbsPriceErrorBp` (`src/svi/fit.cpp:832-838`) computes SVI-6,
(1/n) sum |V_model,i - V_i| / F in basis points of the forward
(`src/svi/fit.hpp:153`), as `1e4 * sum / n / F`, left to right. When 1e4 times the sum of
the absolute price errors is past the largest double (a sum above about 1.8e304), it returns
+inf, although SVI-6 itself may fit in a double. Below that limit it returns the value every
published figure used, so it never gives a wrong finite number.

*The input that shows it*, found by the fuzz target `fuzz/fuzz_svi_fit.cpp`: a slice the fit
accepts, every field finite and positive, with F = 22,800, T = 5/365, a discount factor of
1.7975133655488297e308, eight puts (seven at strikes 19,700 to 22,100 with prices 3.37 to 54.5,
one at strike 99.89) and four calls at strike = price = noise = 1.3824172084878715e306. The fit
prices the four calls at 0, so the error sum is 5.5297e306: finite, but 1e4 times it is not.
SVI-6 returns +inf; its true value, computed apart from the library in exact arithmetic on the
doubles and rounded once, is 2.021077790186947e305 bp. A smaller hand-made slice (F = 20,000,
a discount factor of 1e308, six puts at prices 1 to 16, two calls at strike = price = noise =
1e306) gives +inf where the true value is 1.25e305 bp.

*Why it stays:* the object of `src/svi/fit.cpp` is linked into the timed SVI tools (the SVI fit
tool and the eSSVI, local-volatility and quote-sensitivity reports), and the file is a measured source
(`scripts/measured_sources.csv:217`, class `timed`): a change to it means
the figures resting on it are measured again. A correction is expected, not found, to change
that object's machine code beyond this function, moving the fit's timed inner solver. So SVI-7,
SVI-8 and SVI-10's cost would have to be measured again on both machines, for a value no
published run reaches: every published SVI-6 is between 0.29 and 1.60 bp, on error sums of at
most a few hundred index points (`svi-fit-report` and `essvi-fit`, both machines). The correction goes in with
the next commit that measures the SVI tools again on both machines.

*What holds it meanwhile:* `FitMetrics.MeanAbsPriceErrorKnownOverflowOnTheFuzzedSlice` and
`FitMetrics.MeanAbsPriceErrorKnownOverflowOnAHandMadeSlice`
(`tests/svi/fit_test.cpp:381`, `:431`) pin today's +inf on the two slices
above, each comment giving the true value, so the correction is a change of one expectation in
each. The fuzz target requires SVI-6 never to be NaN and, wherever 1e4 times the error sum fits
in a double, to equal its own computation of the formula bit for bit; fits past that limit are
left out by the name of this entry and counted, and each run prints the count
(`fuzz/fuzz_svi_fit.cpp:135`). Inside the left-out region only "never NaN" is held.

### Spread settlements are read as non-negative

`src/data/taifex_futures.cpp:60-64` against
`:72-73`: the prices of a calendar-spread row are signed, its settlement is
not, so a negative spread settlement would make its row an error. *Unaffected:*
`RealFutures.ReadsEveryRowWithoutError`
(`tests/data/realdata_test.cpp:198-205`) reads the captured file with no row error.
*Fix (next measured run):* signed on spread rows.

## A command line that accepts what it should refuse

The commands shown stop at parsing and compute nothing. Their output here is from a release build
at 2444dc8. The parsing code shown is held to the measured commit, comments aside, so a build
at any later commit parses alike.

### `--aadp-workload=` runs every workload

`bench/aad_bench.cpp:63-70`, `:110-118`.
`--aadp-workload=nosuch --aadp-scale=0` prints `bad option --aadp-workload=nosuch`; with
`--aadp-workload=` or `--aadp-workload=aad1-barrier,` it prints `bad option --aadp-scale=0`, so
the empty list and the empty field pass. *Unaffected:* each published file of this bench names
in `bench_workloads` the one workload of its file name. *Fix (next measured run):* refuse an
empty list or field.

### `--gb-warmup-s` accepts inf

`bench/harness.cpp:90-94`. `aadp_harness_selftest --gb-warmup-s=0 --batches=0`
prints `bad option --gb-warmup-s=0`; with `inf` or `1e999`, `bad option --batches=0`. By
reading, such a run would not end, so none was run. No fuzz target reaches the option parser,
`parse_harness_options` (`bench/harness.cpp:121`); its refusals are held by
`HarnessOptions.RefusesBadValues` and `HarnessOptions.RefusesValuesOutOfRange`
(`tests/bench/options_test.cpp:47`, `:58`), which try neither `inf` nor `1e999`.
*Unaffected:* every recorded warm-up is
0.05 s, none, or one call of each estimator. *Fix (next measured run):* a finite value under a
ceiling.

### The Metal report's numbers take any text

`tools/metal_report/main.cpp:104-110`.
`--mode=timing --threads=0 --paths=100` prints the usage; `--threads=-1` (4,294,967,295),
`--threads=4abc` and `--reps=4294967297` (1) pass to `--paths must be a positive multiple of 64`.
*Unaffected:* the published `report_tool` line gives `--paths=16777216 --threads=16`. *Fix (next
measured run):* `std::from_chars`, whole value.

### The QuantLib bench's options take bad values

`bench/quantlib/main.cpp:114-119`,
`:441-445`, by reading: `--ours` other than `yes` is no, `--repetitions 0` is 1,
trailing text is dropped, a missing ceilings file reads as `not one row per comparison`.
*Unaffected:* the published `report_tool` line is `speed --report --ql tuned --ours no
--repetitions 3 --scale 1`, and the accuracy command names `bench/quantlib/ceilings.csv`, which
exists. *Fix (next measured run):* exact values; check that the file opened.

## Output on the wrong stream

### Some refusals go to the report's stream

`tools/local_vol_report/main.cpp:495`, `:611`;
`tools/quote_sensitivity_report/main.cpp:301`;
`tools/essvi_report/main.cpp:505`, `:511`. By reading, under `--report` these
print to stdout, the report's stream. *Unaffected:* a refusal exits non-zero, and every
published report's `measure_end` has `exit=0`. *Fix (next measured run):* stderr.

### The RSS probe leaves one spawn call unchecked

`bench/rss_probe.cpp:129`: by reading, a failed `posix_spawn_file_actions_adddup2`
is reported as no peak. *Unaffected:* a failed probe ends the run
(`bench/aad_bench.cpp:168-185`), so every published peak came through the pipe. *Fix (next
measured run):* check it.

## A build input that can fail to fetch

### The pinned archive of the implied-volatility inversion holds a web host's trailer

`cmake/AadpDependencies.cmake:66-73`: the build fetches the
archive of Let's Be Rational, the implied-volatility inversion of the svi area, from its author's
site over plain http and checks it against a pinned SHA-256; the comment above says the hash is
all that protects it. Two things make that fragile. The site sends the file chunked, with no
length, and its speed varies: on 2026-12-02 three fetches of it took 1 s, 77 s, and more than
120 s, the last cut off by a time limit before its end (timed by hand; no file of the repository
records them). A transfer cut short has another hash,
and the configure then stops. And the pinned file is not the archive alone: the 7z archive ends
at 8,191,449 bytes, and the pinned file has 8,191,851, the archive and 402 bytes of HTML that the
site's free web host appends to what it serves. If the host changes that trailer, the pin
breaks, with the archive itself unchanged.

*How to show it:*

```sh
curl -sS -D headers.txt -o LetsBeRational.7z http://www.jaeckel.org/LetsBeRational.7z
cat headers.txt                      # Transfer-Encoding: chunked, and no Content-Length
wc -c < LetsBeRational.7z            # 8191851 when the transfer is whole
shasum -a 256 LetsBeRational.7z      # then the pinned hash, da2f6870...
xxd -s 12 -l 16 LetsBeRational.7z    # 94fd 7c00 0000 0000 2500 0000 0000 0000
tail -c 402 LetsBeRational.7z        # <div style="text-align:right; ... </a></div>
```

The 7z start header, 32 bytes, ends with the offset and size of the archive's last part: 0x7cfd94
and 0x25, so the archive ends at 32 + 8,191,380 + 37 = 8,191,449 bytes, and the 402 bytes after
it are the trailer.

*What it cannot change:* the hash check fails closed. A configure with other bytes stops, and
nothing is built from them. A local copy named by the environment variable `AADP_LBR_ARCHIVE`
(an absolute path) is used instead of the download, checked against the same hash, and CI
restores the archive from a cache keyed by the hash
(`.github/actions/setup/action.yml:123`).

*Why it stays:* the archive is not this project's to host, and nothing of it is committed. When
the configure stops on its hash, run it again, or set `AADP_LBR_ARCHIVE` to a copy whose
SHA-256 is the pin.

## A sentence the results tool wrote that was untrue

### `RESULTS.md` said no page reads the files of four folders

Under each machine's files, `RESULTS.md` said of a folder that holds no published timing: "No
table, figure or verdict on these pages reads them, and no time in them is a published timing".
The tool wrote those words for every such folder, whatever the pages read. For four folders the
first half was untrue:

- `results/linux-zen1/iteration/`: since 420c7f5 the note (R5a) of `RESULTS.md` prints the
  cycles a value of registered run 1, and its outcome, from `simd-call-summary.txt`;
  `BENCHMARKS.md` prints those cycles too, and `WRITEUP.md` prints figures that
  `results/writeup-figures.csv` holds against that file (8 of its rows).
- `results/linux-zen1/records/` and `results/mac-m4max/records/`: since 420c7f5 the note (R5c)
  of `RESULTS.md` says what each machine's compiler record shows of the loop of
  `simd-math.philox-scalar`, and that record is the one file `mac-m4max`'s folder holds and one
  of the three that `linux-zen1`'s holds; the other two are the records of its `release` build's
  pricer unit and of its AAD workloads' unit, which no generated table or figure reads and B17's
  Status line in `BENCHMARKS.md` cites; `WRITEUP.md` links the second; all four were made under
  no registration; `BENCHMARKS.md` cites the four, and `WRITEUP.md` prints one figure that the
  table holds against `linux-zen1`'s (1 row).
- `results/linux-zen1/counters/`: `RESULTS.md` reads none of its files, but `BENCHMARKS.md`
  prints branch counts from `branch-counts-summary.txt` since 87c0b6e, and `WRITEUP.md` prints
  figures that `results/writeup-figures.csv` holds against that file (52 of its rows).

*Reached:* no published figure. What was wrong was the sentence about which files the pages read.
Each figure read from those files stands beside the file's name or its registered run.

*Corrected:* the tool now writes each folder's line from the files its checks read for the
pages: the files the notes of `RESULTS.md` name, the records and summary of registered run 5
that `RESULTS.md` reads when the tree has them, and each file that a row of
`results/writeup-figures.csv`, or of `results/benchmarks-figures.csv` when the tree has it,
names. It names each file read with what reads it, the rows of those two tables counted by the
page that shows them, and says that no table, figure or verdict reads the others only of the
others. The lines above count every row of the table that named the file, 52 and 8; the folder
lines count the rows read from it, 47 and 7: the other 4 and 1 are typed figures whose words
cite the file and which `scripts/check_writeup_figures.py` works out again from it, and one,
the cv of a plain twin, is now read from that twin's own file in the same folder. The untrue
sentence stood in
`RESULTS.md` in every commit of `main` from the commits the three lines above name (2026-12-02)
up to this correction, committed 2026-12-09 (both dates UTC).

*Narrowed on 2026-12-09:* the line now says that of the tables the generator writes and of the
figure and verdict rows it checks, and that a line written by hand may cite the others, as
B17's Status line in `BENCHMARKS.md` cites the two unit records of `results/linux-zen1/records/`
and a sentence of `WRITEUP.md` cites that of the AAD workloads' unit. Read alone, the corrected line
said that no figure reads the others, while this page and `docs/REGISTERED-RUNS.md` give by hand the
129.420 cycles a value of one indirect run from
`results/linux-zen1/iteration/simd-call-normal-cdf-indirect-20261201T201807Z.txt`, one of the
others; the check section of `RESULTS.md` said then, as it does now, that a figure quoted by hand is
not counted. Since 2026-12-10 the line also says that a line written by hand may quote a figure
from the others.

## A test that failed once in the hosted CI

### The fault runner's own test found no row in the macOS sanitizer job at 7ad6845

On 2026-12-02, in the hosted CI's macOS job that builds with the address and undefined-behaviour
sanitizers, at commit 7ad6845 (CI run 46986602179 of this repository), one test of 1041 failed:
the fault runner's own tests, `faults/test_fault_injection.py`, in
`Systems.test_the_mark_is_checked_against_the_build_not_trusted`, the half that stands in for
Darwin, with `KeyError: 'built'`. The other 22 jobs of the run passed. The job was not run again.

*What is established:* 7ad6845 and its parent bf38532 change two pages and two tables
(`WRITEUP.md`, `docs/TASKS.md`, `results/writeup-figures.csv`, `scripts/writeup_recipes.csv`),
none of which the test reads: it builds a made-up project from `scripts/fault_injection.py` and
`scripts/git_environment.py`. The test reads the report's rows by fault id, and the runner
prints a row only inside its fault loop, in `run_all`, so the runner had stopped before that
loop: in `run_all`, at its scrubber and header (`Scrubber`, `header_lines`), its export
(`export_pristine`), its copy (`sync_copy`), its configure (`configure`) or its reading of the
build's targets (`built_targets`); or earlier in `main`, at `source_commit`,
`read_manifest_text`, `parse_manifest`, `select_faults`, `Layout`, its log folder or its lock.
`main` then prints one "fault_injection: could not run: ..." line and returns 2
(`scripts/fault_injection.py:1173-1175` at 7ad6845), and the test as it stood threw that line
away by indexing the row first (`faults/test_fault_injection.py:1043` at 7ad6845).

*What is not established:* why the runner stopped. Repeating the test on `mac-m4max` did not
bring the failure back, in about two thousand rounds: alone, beside the whole test file, and
with the CI job's environment variables. No record of those rounds is committed. Stand-ins that
make one of the tools the runner starts fail give the same error; that shows what such a stop
looks like, not that it was one.

*What changed since:* 23bc240, a114f4e and ec11228. A missing row now fails the test with the
runner's whole output and the end of the made-up project's log files, with tests (`MissingRows`,
and a case of `Static`) and three faults (`fault-injection-missing-row-output-dropped`,
`fault-injection-missing-row-log-dropped`, `fault-injection-missing-row-log-unguarded`), so a
recurrence shows where the runner stopped, with what error, and the end of its logs. Until the
cause is established, this entry stands.

## A check that failed in the hosted CI after the history was rewritten

### The measured-sources check found none of its pinned commits

On 2026-12-05, in the hosted CI on `main`, at commit a337e15 (CI run 47541917412 of this
repository), the job `measured-sources` failed at its step `python3 -I
scripts/check_measured_sources.py history`, with exit 77: nothing was judged. The other 22 jobs of
the run passed.

*What is established:* the run's log names five pinned commits, 4e27cdd, 8bb2116, b030916,
b3b7e94 and c5f3473, each "not in this repository". Those are the commits that
`scripts/measured_sources.csv` names in its `measured` and `pinned` columns.

*Why they were not:* I rewrote this repository's history so that every commit carries a no-reply
address of the hosting service as author and committer; the rewritten history was published on
2026-12-05, and every commit id changed. Each new commit has the tree, author date and message of the commit it
replaces (compared pair by pair; that comparison is not committed).

*What changed:* the check now reads an id of the history before the rewrite through
`scripts/commit_ids.csv`, which names, for each id of that history that a tracked file cites, the
commit of this history with the same tree.
The check fails if that commit has another tree, or is not the checked commit or one of its
ancestors. The table is unchanged, because the results files carry those ids and are not edited,
and the line counts and hashes `history` recomputes at the commits of this history are the same
as before. `scripts/check_commit_ids.py` holds the map itself: a row for an id that no tracked
file cites, a row shorter than an id a tracked file carries, a cited word that matches two rows,
and a row whose commit is not in this history or has another tree all fail it
(`docs/NOTES.md`, "Commit ids written before the rewritten history").

*What it does not do:* the map's statement that an id of the history before the rewrite had that
tree is checked only where that old commit is present, which it is not in a clone of this
history. Other pages and records still carry commit ids from before the rewrite, which are not in
this history; they stay as written, and the map gives the commit of this history for each.

## A call between the scripts that the hosted Linux jobs' Python refused

### The verifier gave the commit-id resolver an option before the id

On 2026-12-08, in the hosted CI, at commit 8c90ecf (CI run 48024949522 of this repository),
seven jobs failed at their step `Test`: linux-gcc-release, linux-gcc-debug, linux-clang-release,
linux-clang-debug, linux-asan-ubsan, linux-tsan and linux-avx2. In each, two tests failed:
`data_verify_commits_script` ("verify_commits_test: 19 of 21 passed") and
`aadp_git_environment_script`. The other 16 jobs of the run passed. The branch `main` was never
at 8c90ecf: it took that commit only together with the mend.

*What is established:* both tests run `scripts/verify_commits.sh`, which at 8c90ecf resolved
each end of its range with `python3 -I scripts/check_commit_ids.py resolve --root <repository>
<end>`: an option between the mode and the optional id. In each job's log the script's argument
parser refused that call ("check_commit_ids.py: error: unrecognized arguments: <end>"), and the
verifier stopped ("the range end <end> resolves neither through scripts/commit_ids.csv nor in
this history"). Each job's configure found Python 3.12.3. The same three arguments in that
order, given to the script's parser alone, are refused by an older Python's parser (3.9.6) and
accepted by a newer one (3.15.2); `resolve <end> --root <repository>` is accepted by both.

*What is not established:* anything more about the parser. This page does not say which version
of Python first takes that order.

*Why it was not seen before the push:* every Python that had run the suite at 8c90ecf was newer
than the hosted Linux jobs'. On `mac-m4max`, where the whole suite ran, it was 3.15.2; on
`linux-zen1`, where the suite ran under GCC and the tests of five faults ran, 3.13.5; in the four
hosted macOS jobs, which passed, 3.15.2 by each job's configure. The scripts are held on no
Python older than 3.12.3, and only the hosted Linux jobs hold that one: every other machine that
runs the suite has a newer one. Under Python 3.9.6 on `mac-m4max` two scripts stop:
`scripts/report_summary.py:180` calls `zip(..., strict=True)`, which 3.9.6 refuses with a
`TypeError` ("zip() takes no keyword arguments"), and `scripts/run_tests.py:458` calls
`os.waitid`, which is absent from Python 3.9.6 on macOS (present in 3.13.3, 3.14.10 and 3.15.2
there).

*What changed:* `scripts/check_commit_ids.py` and `scripts/check_measured_sources.py` take one
order, the mode, then the id or file if any, then options, and read every word themselves before
Python's parser reads the list: the id or file is a word that does not begin with "-", right
after the mode, and every other word is exactly one of the script's options with its value
(given once, not empty and not beginning with "-"). They refuse any other list themselves, with
the usage line and exit 2. So for these two scripts the parser's version no longer decides
it, and a caller in another order fails on every Python. The project's 11 other Python argument
parsers built on `argparse` are all in `scripts/` (the Python files of `faults/`, `tools/` and
`tests/` have none); none has an optional positional, and one, `scripts/run_tests.py`, has sub-commands, whose positionals are all
required. The verifier now calls `resolve <end> --root <repository>` (`docs/NOTES.md`, "The
verifier's call refused by an older Python's parser").

## What changed in the measured binaries since the measured commit

The figures come from binaries built at 8bb2116 (c5f3473 for `bench/quantlib/` and
`tools/metal_report/`). `scripts/check_measured_sources.py` holds each measured file to that
commit, comments aside: `python3 -I scripts/check_measured_sources.py check` compares the tree
with its table (the ctest `aadp_measured_sources` runs it in every build), and its `history`
mode checks the table against the commits it names, read through `scripts/commit_ids.csv`.
`check` names in its last lines the
stamping code pinned at a commit other than the measured one and the file changed under a
registered run. What differs from the measured commit:

- `bench/simd_bench.cpp`, 4e27cdd: the corrected SIMD bench of the first entry above, a change
  of code. Registered run 5 measured it again on both machines, so its row is measured
  at that run's commit, 8425f76, and no longer at 8bb2116.
- `src/results/provenance.cpp` and `.hpp`, b030916: the git commands `read_provenance` starts run
  without the repository-location variables a hook can set. It runs outside every timed region
  and reads the same commit and tree state.
- `src/results/stamp.cpp` and `.hpp`, b3b7e94: the stamp takes a pin to two CPUs only from a run
  that records at least two threads, and rereads its rules that need only the file on a stamped
  file. It only refuses more: an input it took before gives the same bytes. It is linked into no
  bench binary or timed tool, and runs after the measured process has exited.
- `scripts/run_bench.sh`, 3614324: the measuring wrapper comes from `$AADP_MEASURE` only; the
  command it runs is unchanged. `check` compares it with its look-up of the wrapper set aside
  (the `lookup` rule), so it passes.
- 34 files, comments only (eb6fff3), every one keeping its line count; `check` passes them,
  since it compares code with comments blanked. To show that those comments left the compiled
  code the same, the tree before and after them (8ebcf4b and 3614324) was built from nothing at one and the same path, with one job, and the
  binaries' SHA-256 compared: on `mac-m4max`, the 13 measured binaries of the `release` preset
  are byte for byte the same, and so are the 40 objects this project gives the link of the
  QuantLib bench under both QuantLib presets (the linked QuantLib bench itself was not compared);
  on `linux-zen1`, the 12 measured binaries of `release` and the 12 of `release-avx2` are byte
  for byte the same. The QuantLib presets were not compared on `linux-zen1`, which publishes no
QuantLib figure, and builds with other flags were not compared. No file of the repository records
  this comparison; a reader repeats it by building the two commits as described here. The two
  commits are six apart, the comment commit and five others
  (`git log --oneline 8ebcf4b..3614324`), so the comparison covers those five too.

`src/f32/float_kernels.hpp` and `src/metal/kernels.metal` are not compiled as code alone: CMake
reads both as text into the GPU library's source
(`cmake/area_metal.cmake:63-64`), so their comments are bytes of the GPU binaries,
and the check holds both byte for byte. Their comments stay as they are until the GPU code is
next measured, among them
`src/f32/float_kernels.hpp:228-229`, which cites a research note and two of its labels that are not in
the repository: the fact it rests on is the one the comment states, that a fast-math compile may
reassociate the compensation term to zero, which is why the library is compiled in Metal's safe
math mode.
