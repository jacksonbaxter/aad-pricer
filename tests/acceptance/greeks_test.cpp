// Acceptance: the tape's Greeks are the derivatives of the price.
//
// On generated markets, for every kind of contract, two independent answers are asked for:
//   1. bump each input, price again on the same paths, and take the difference quotient;
//   2. where a closed form exists, its own derivative.
//
// The tolerances come from what can differ, not from what was seen.
//   1. The halving rule (JudgeByHalving, svi/chain_adjoint.hpp). The bump is halved five times,
//      and how much the quotients still move is the error of the quotient: 4 times that, plus the
//      price's rounding (2^-44 of it) over the bump, is allowed. On the same paths little else
//      differs, so this is far tighter than Monte Carlo noise. The one thing halving cannot see is
//      a path within the smallest bump of the strike: the bump carries it across the payoff's
//      kink at every size, and the quotient is off by up to half that path's derivative each time.
//      There the forward and central quotients differ by that same error, give or take the price's
//      own curvature over the bump, so what is allowed for it is their difference at the smallest
//      bump, 2^-19 of the input, plus 2^-15 of the Greek's size for the curvature. (The first
//      version left this out, and 1 of its 180 comparisons failed: one path of 16,384, a delta off
//      by 2.3e-5.)
//   2. The repo's tolerance rule (oracle/tolerance.hpp): Student's t at 1% for the whole family of
//      comparisons, times the standard error.
// A wide tolerance would hide an error, so each is capped at a fraction of the Greek's size: the
// larger of the Greek and price / input, 1% for the tolerance of 1 and 1/32 for the SE of 2.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>

#include "ad/gradient.hpp"
#include "generated.hpp"
#include "oracle/barrier.hpp"
#include "oracle/black_scholes.hpp"
#include "oracle/finite_difference.hpp"
#include "oracle/geometric_asian.hpp"
#include "oracle/tolerance.hpp"
#include "pricer/bump.hpp"
#include "pricer/contract.hpp"
#include "pricer/runner.hpp"
#include "support/dual.hpp"
#include "support/mc_support.hpp"
#include "svi/chain_adjoint.hpp"

namespace aadp::acceptance {
namespace {

using pricer::Contract;
using pricer::Market;
using pricer::Product;

constexpr std::uint64_t kSeed = 20261223;
constexpr std::size_t kMarkets = AADP_SMOKE_SIZE ? 1 : 6;
constexpr std::array<const char*, ad::kInputs> kNames = {"delta", "vega", "rho", "dividend rho",
                                                         "theta"};

// What each input is measured in: rates are measured against 1.
std::array<double, ad::kInputs> Units(const Market<double>& m) {
  return {m.spot, m.sigma, 1.0, 1.0, m.maturity};
}

TEST(AcceptanceGreeks, TheTapeAgreesWithBumpedPricesOnTheSamePaths) {
  constexpr pricer::RunConfig kRun{.seed = kSeed, .paths = 1U << 14U, .batches = 16, .threads = 4};
  constexpr std::size_t kLevels = 6;
  constexpr std::array<bool, kLevels> kAllUsable = {true, true, true, true, true, true};
  Generator g(kSeed);
  double worst = 0.0;
  for (std::size_t market = 0; market < kMarkets; ++market) {
    const Market<double> m = AnyMarket(g);
    const auto units = Units(m);
    for (const Contract& c : OneOfEach(g, m)) {
      const auto tape = ad::PriceWithGradient(c, m, kRun);
      ASSERT_TRUE(tape.has_value());
      std::array<std::array<double, kLevels>, ad::kInputs> h{};
      std::array<std::array<double, kLevels>, ad::kInputs> quotient{};
      for (std::size_t level = 0; level < kLevels; ++level) {
        pricer::BumpSteps steps{};
        for (std::size_t i = 0; i < ad::kInputs; ++i) {
          steps[i] = h[i][level] = std::ldexp(units[i], -14 - static_cast<int>(level));
        }
        const auto bumped = pricer::PriceWithBumps(c, m, kRun, pricer::BumpScheme::kCentral, steps);
        ASSERT_TRUE(bumped.has_value());
        for (std::size_t i = 0; i < ad::kInputs; ++i) quotient[i][level] = bumped->greeks[i].mean;
      }
      pricer::BumpSteps smallest{};
      for (std::size_t i = 0; i < ad::kInputs; ++i) smallest[i] = h[i].back();
      const auto forward =
          pricer::PriceWithBumps(c, m, kRun, pricer::BumpScheme::kForward, smallest);
      ASSERT_TRUE(forward.has_value());
      const double price = std::fabs(tape->value.mean);
      for (std::size_t i = 0; i < ad::kInputs; ++i) {
        const double greek = tape->greeks[i].mean;
        const svi::HalvingJudgement j =
            svi::JudgeByHalving(h[i], quotient[i], kAllUsable, 0x1p-44 * price, greek, 0.0);
        const double size = std::max(std::fabs(greek), price / units[i]);
        const double kink =
            std::fabs(forward->greeks[i].mean - quotient[i].back()) + (0x1p-15 * size);
        const double tolerance = j.tolerance + kink;
        EXPECT_TRUE(j.resolved && j.error <= tolerance)
            << "market " << market << ", product " << static_cast<int>(c.product) << ", "
            << kNames[i] << ": tape " << greek << ", bumped " << j.estimate << ", tolerance "
            << tolerance;
        EXPECT_LE(tolerance, 0.01 * size) << "too wide to show an error, " << kNames[i];
        worst = std::max(worst, tolerance / size);
      }
    }
  }
  std::printf("widest tolerance: %.2g of its Greek's size\n", worst);
}

// The closed form of the price with its five derivatives, or nothing where there is none.
std::optional<test::Dual> ClosedForm(const Contract& c, const Market<double>& m) {
  const MarketParams<test::Dual> x = test::ActiveMarket(
      {.spot = m.spot, .sigma = m.sigma, .r = m.r, .q = m.q, .maturity = m.maturity});
  const bool call = c.type == pricer::OptionType::kCall;
  const OptionType type = call ? OptionType::kCall : OptionType::kPut;
  if (c.product == Product::kEuropean) return BlackScholes(type, c.strike, x).value;
  if (c.product == Product::kAsianGeometric) {
    return GeometricAsianValue(type, c.strike, c.steps, c.include_spot, x);
  }
  if (c.product == Product::kBarrier && c.barrier.monitoring == pricer::Monitoring::kContinuous) {
    return BarrierOptionValue(call ? BarrierType::kDownOut : BarrierType::kUpOut, type, c.strike,
                              c.barrier.level, 0.0, x);
  }
  return std::nullopt;
}

TEST(AcceptanceGreeks, TheTapeAgreesWithTheClosedForms) {
  constexpr std::uint32_t kBatches = 64;
  constexpr pricer::RunConfig kRun{
      .seed = kSeed + 1, .paths = 1U << 16U, .batches = kBatches, .threads = 4};
  constexpr std::size_t kClosedForms = 3;
  constexpr std::size_t kComparisons = kMarkets * kClosedForms * ad::kInputs;
  const double critical = CriticalValue(kFamilyWiseAlpha, kComparisons, kBatches);
  constexpr std::array<Greek, ad::kInputs> kGreeks = {Greek::kDelta, Greek::kVega, Greek::kRho,
                                                      Greek::kDividendRho, Greek::kTheta};
  Generator g(kSeed + 1);
  std::size_t compared = 0;
  for (std::size_t market = 0; market < kMarkets; ++market) {
    const Market<double> m = AnyMarket(g);
    for (const Contract& c : OneOfEach(g, m)) {
      const std::optional<test::Dual> exact = ClosedForm(c, m);
      if (!exact) continue;
      const auto tape = ad::PriceWithGradient(c, m, kRun);
      ASSERT_TRUE(tape.has_value());
      for (std::size_t i = 0; i < ad::kInputs; ++i) {
        const double reference = test::ReadGreek(*exact, kGreeks[i]);
        const double size = std::max(std::fabs(reference), exact->value / Units(m)[i]);
        const ToleranceResult r =
            CheckAgainstReference(tape->greeks[i].batch_means, reference,
                                  {.b = 0.0, .se_ceiling = size / 32.0, .critical = critical});
        EXPECT_TRUE(r.passed()) << "market " << market << ", product "
                                << static_cast<int>(c.product) << ", " << kNames[i] << ": tape "
                                << r.estimate << ", closed form " << reference << ", bound "
                                << r.bound << ", SE " << r.standard_error << " of at most "
                                << r.se_ceiling << ", failed: " << r.failed_condition();
        ++compared;
      }
    }
  }
  EXPECT_EQ(compared, kComparisons);
}

}  // namespace
}  // namespace aadp::acceptance
