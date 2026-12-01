// Prices a geometric-average Asian call by Monte Carlo and takes its five first-order Greeks from
// the tape in the same run, with one backward pass per path.
//
//   aadp_example_price_asian
//
// The contract is the one of row O4 of references/oracle_values.csv, which has a closed form, so
// tests/examples/check_price_asian.cpp can judge this program's output against it.
#include <cstdio>

#include "ad/gradient.hpp"
#include "pricer/contract.hpp"
#include "pricer/pricer.hpp"
#include "pricer/runner.hpp"

int main() {
  aadp::pricer::Contract asian;
  asian.product = aadp::pricer::Product::kAsianGeometric;
  asian.type = aadp::pricer::OptionType::kCall;
  asian.strike = 100.0;
  asian.steps = 10;  // Fixings at T/10, 2T/10, ..., T.

  const aadp::pricer::Market<double> market{
      .spot = 100.0, .sigma = 0.2, .r = 0.06, .q = 0.03, .maturity = 1.0};

  // Each standard error comes from the spread of the 64 batch means.
  const aadp::pricer::RunConfig run{.seed = 20261127, .paths = 32768, .batches = 64, .threads = 1};

  const auto result = aadp::ad::PriceWithGradient(asian, market, run);
  if (!result) {
    const bool bad_run = result.error().run != aadp::pricer::RunError::kNone;
    std::fprintf(
        stderr, "refused: %s\n",
        bad_run ? "paths, batches or threads" : aadp::pricer::ErrorName(result.error().contract));
    return 1;
  }

  std::printf("geometric Asian call, S0 100, K 100, sigma 0.2, r 0.06, q 0.03, T 1, 10 fixings\n");
  std::printf("%llu paths in %u batches, seed %llu\n\n", static_cast<unsigned long long>(run.paths),
              run.batches, static_cast<unsigned long long>(run.seed));
  std::printf("%-13s %12s %12s\n", "", "estimate", "std error");
  const auto row = [](const char* name, const aadp::pricer::Estimate& estimate) {
    std::printf("%-13s %12.6f %12.6f\n", name, estimate.mean, estimate.standard_error);
  };
  row("price", result->value);
  row("delta", result->Of(aadp::ad::Greek::kDelta));
  row("vega", result->Of(aadp::ad::Greek::kVega));
  row("rho", result->Of(aadp::ad::Greek::kRho));
  row("dividend rho", result->Of(aadp::ad::Greek::kDividendRho));
  row("theta", result->Of(aadp::ad::Greek::kTheta));
  return 0;
}
