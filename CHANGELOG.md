# Changelog

Notable changes to this project are listed here, in the form of
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). No version has been released yet.

## Unreleased

### Added

- A platform layer for arm64 and x86-64 in `src/platform/`: CPU information, timers, thread pinning, performance counters and floating-point state.
- The pricer's own `exp`, `log`, square root and AS241 inverse normal in `src/math/`, and Philox and xoshiro256++ generators in `src/rng/`.
- The production scalar Monte Carlo pricer in `src/pricer/`: European, digital, arithmetic and geometric Asian, and barrier options with a Brownian-bridge weight, one-step survival, a hard indicator or smoothing, multi-threaded with results that do not depend on the thread count.
- A tape-based adjoint in `src/ad/` that gives the price and every first-order Greek from one backward pass per path, second-order Greeks by forward over reverse, and a hand-written adjoint as its baseline.
- SIMD lanes with a vector tape in `src/simd/`, and a float32 pricer that runs on the CPU and, on Apple hardware, as a Metal GPU backend for prices only (`src/f32/`, `src/metal/`).
- Bump-and-revalue Greeks on common random numbers, with step sizes from a committed study.
- Readers for the cp950 TAIFEX daily reports in `src/data/`, a raw SVI fit to one trade date of settlement prices, an arbitrage-free eSSVI surface, local volatility off the surface, and sensitivities of prices to the calibration settlements (`src/svi/`).
- Closed-form and finite-difference oracles in `src/oracle/` with one implementation of the tolerance rule, and a comparison plan in `references/` fixed before the runs that judge it.
- Benchmarks in `bench/`, a QuantLib comparison bench, and a results-file writer that stamps each run with its host, compiler and flags; the results pages are generated from those files by `src/results/`.
- Unit tests under sanitizers, libFuzzer targets on every parser, decoder and pricer entry point, a tape fuzzer against finite differences, and a fault-injection runner that plants one bug at a time to show that each check can fail (`tests/`, `fuzz/`, `faults/`).
- A usage example in `examples/`, built by every preset, which prices a geometric Asian call and takes its Greeks from the tape in one run; a test judges its output against the closed form by the tolerance rule.
- Header tests generated from the tree: each header of `src/` compiles alone, and a program of two translation units that include every header links; and compile-failure tests for misuse the tape's types refuse, each beside a control that compiles (`cmake/area_headers.cmake`, `tests/compile_fail/`).
- Continuous integration on Linux and macOS with clang and gcc, and a local check script that mirrors it (`.github/workflows/ci.yml`, `scripts/check.sh`), with a two-minute mode for everyday use, `--fast`.
- Acceptance tests over generated inputs (`tests/acceptance/`): prices against closed forms and numerical integration, Greeks against bumped prices and closed forms, quote sensitivities against bumping a quote and calibrating again, and the same bits for any thread count and SIMD width.
