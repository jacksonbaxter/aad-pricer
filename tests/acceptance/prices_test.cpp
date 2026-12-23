// Acceptance: the prices are right, not only consistent with their own Greeks.
//
// Each contract of generated.hpp is priced on generated markets and compared with a value that
// shares no code with the pricer: a closed form, or for the arithmetic Asian and the barrier
// watched at its dates, the numerical integration of tools/quadrature. Those two are integrated
// for calls only, so their puts have no independent value here.
//
// A local-volatility price has one too: whatever the smile, a European option priced by paths off
// the surface must come back at the smile's own Black price. The time steps bias it, in proportion
// to the step, so twice the price at half the step less the price at the full one is judged, which
// cancels that. The Asian and the barriers under local volatility have no independent price here:
// quote_sensitivities_test.cpp checks how they move, not where they are.
//
// The tolerance is the repo's rule (oracle/tolerance.hpp): Student's t at 1% for the whole family
// of comparisons, times the standard error. The standard error may be at most 1% of the price, or
// 2% for that combination of two prices, which is about twice as noisy. For the integration, 1e-8
// of the spot is added: tests/oracle/quadrature_test.cpp holds its rows to 1e-9 at a spot of 100.
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "../svi/synthetic_surface.hpp"
#include "generated.hpp"
#include "oracle/barrier.hpp"
#include "oracle/black_scholes.hpp"
#include "oracle/geometric_asian.hpp"
#include "oracle/tolerance.hpp"
#include "pricer/contract.hpp"
#include "pricer/local_vol.hpp"
#include "pricer/pricer.hpp"
#include "pricer/runner.hpp"
#include "quadrature.hpp"
#include "svi/implied_vol.hpp"
#include "svi/raw_svi.hpp"
#include "svi/surface.hpp"

namespace aadp::acceptance {
namespace {

using pricer::Contract;
using pricer::Market;
using pricer::Product;

constexpr std::uint64_t kSeed = 20261226;
constexpr std::size_t kMarkets = AADP_SMOKE_SIZE ? 1 : 6;
constexpr std::size_t kProducts = 6;
constexpr std::uint32_t kBatches = 64;
constexpr pricer::RunConfig kRun{
    .seed = kSeed, .paths = 1U << 18U, .batches = kBatches, .threads = 4};

// The integrated products are made calls, a barrier above the spot becoming one as far below.
Contract AsPriced(Contract c, const Market<double>& m) {
  const bool dates_only = c.barrier.monitoring == pricer::Monitoring::kDiscrete;
  if (c.product == Product::kAsianArithmetic || (c.product == Product::kBarrier && dates_only)) {
    c.type = pricer::OptionType::kCall;
    c.barrier.direction = pricer::Direction::kDown;
    c.barrier.level = m.spot - std::fabs(m.spot - c.barrier.level);
  }
  return c;
}

double IndependentPrice(const Contract& c, const Market<double>& m) {
  const MarketParams<double> x{
      .spot = m.spot, .sigma = m.sigma, .r = m.r, .q = m.q, .maturity = m.maturity};
  const bool call = c.type == pricer::OptionType::kCall;
  const OptionType type = call ? OptionType::kCall : OptionType::kPut;
  switch (c.product) {
    case Product::kEuropean:
      return BlackScholes(type, c.strike, x).value;
    case Product::kDigital:  // e^{-rT} N(+-d2), which is rho over +-K T
      return std::fabs(BlackScholes(type, c.strike, x).rho) / (c.strike * m.maturity);
    case Product::kAsianGeometric:
      return GeometricAsianValue(type, c.strike, c.steps, c.include_spot, x);
    case Product::kAsianArithmetic: {
      // The integration averages the spot in as well. Moving the strike takes it out again.
      const double n = c.steps;
      return (n + 1.0) / n *
             quadrature::ArithmeticAsianCall({.spot = m.spot,
                                              .strike = ((n * c.strike) + m.spot) / (n + 1.0),
                                              .r = m.r,
                                              .q = m.q,
                                              .sigma = m.sigma,
                                              .maturity = m.maturity,
                                              .steps = c.steps},
                                             {})
                 .value;
    }
    case Product::kBarrier:
      if (c.barrier.monitoring == pricer::Monitoring::kContinuous) {
        return BarrierOptionValue(call ? BarrierType::kDownOut : BarrierType::kUpOut, type,
                                  c.strike, c.barrier.level, 0.0, x);
      }
      return quadrature::DiscreteDownOutGaussLegendre({.spot = m.spot,
                                                       .strike = c.strike,
                                                       .barrier = c.barrier.level,
                                                       .r = m.r,
                                                       .q = m.q,
                                                       .sigma = m.sigma,
                                                       .maturity = m.maturity,
                                                       .monitors = c.steps},
                                                      quadrature::kFineGaussLegendre)
          .value;
  }
  return std::nan("");
}

TEST(AcceptancePrices, AgreeWithClosedFormsAndNumericalIntegration) {
  const double critical = CriticalValue(kFamilyWiseAlpha, kMarkets * kProducts, kBatches);
  Generator g(kSeed);
  std::size_t compared = 0;
  for (std::size_t market = 0; market < kMarkets; ++market) {
    const Market<double> m = AnyMarket(g);
    for (const Contract& generated : OneOfEach(g, m)) {
      const Contract c = AsPriced(generated, m);
      const auto price = pricer::Price(c, m, kRun);
      ASSERT_TRUE(price.has_value());
      const double reference = IndependentPrice(c, m);
      const ToleranceResult r = CheckAgainstReference(
          price->batch_means, reference,
          {.b = 1e-8 * m.spot, .se_ceiling = 0.01 * reference, .critical = critical});
      EXPECT_TRUE(r.passed()) << "market " << market << ", product " << static_cast<int>(c.product)
                              << ": price " << r.estimate << ", independent value " << reference
                              << ", bound " << r.bound << ", SE " << r.standard_error
                              << " of at most " << r.se_ceiling;
      ++compared;
    }
  }
  EXPECT_EQ(compared, kMarkets * kProducts);
}

TEST(AcceptancePrices, LocalVolatilityGivesTheSmileBack) {
  constexpr std::array<double, 3> kMoves = {-1.0, 0.0, 1.0};  // strikes, in standard deviations
  const svi::testing::Surface surface = svi::testing::SurfaceA();  // no arbitrage, so no floors
  const double critical =
      CriticalValue(kFamilyWiseAlpha, surface.terms.size() * kMoves.size(), kBatches);
  for (std::size_t j = 0; j < surface.terms.size(); ++j) {
    const svi::SliceTerms& slice = surface.terms[j];
    const double deviation = std::sqrt(svi::TotalVariance(surface.params[j], 0.0));
    for (const double move : kMoves) {
      const double strike = slice.forward * std::exp(move * deviation);
      pricer::LocalVolContract c;
      c.maturity = slice.expiry;
      c.contract.strike = strike;
      c.contract.steps = 16;
      const auto coarse = pricer::PriceLocalVol(c, surface.terms, surface.params, kRun);
      c.substeps = 2;
      const auto fine = pricer::PriceLocalVol(c, surface.terms, surface.params, kRun);
      ASSERT_TRUE(coarse.has_value() && fine.has_value());
      std::array<double, kBatches> unbiased{};
      for (std::size_t b = 0; b < kBatches; ++b) {
        unbiased[b] = (2.0 * fine->value.batch_means[b]) - coarse->value.batch_means[b];
      }
      const double w = svi::TotalVariance(surface.params[j], std::log(strike / slice.forward));
      const double black = svi::Black76Price(slice.forward, slice.discount, strike, slice.expiry,
                                             std::sqrt(w / slice.expiry), svi::OptionType::kCall);
      const ToleranceResult r = CheckAgainstReference(
          unbiased, black, {.b = 0.0, .se_ceiling = 0.02 * black, .critical = critical});
      EXPECT_TRUE(r.passed()) << "expiry " << j << ", strike " << strike << ": local volatility "
                              << r.estimate << ", smile " << black << ", bound " << r.bound
                              << ", SE " << r.standard_error << " of at most " << r.se_ceiling;
    }
  }
}

}  // namespace
}  // namespace aadp::acceptance
