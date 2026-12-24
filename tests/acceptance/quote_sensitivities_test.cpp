// Acceptance: from option quotes to the sensitivity of a price to each quote, end to end.
//
// Quotes of three expiries are made up from generated volatility smiles and rounded to the
// exchange's tick. The library fits an SVI smile to each expiry, prices three path-dependent
// contracts off the fitted surface, and gives d price / d quote by the chain rule: the tape's
// d price / d parameter times the calibration adjoint's d parameter / d quote. The check does what
// a trader would do instead: move one quote, calibrate again, price again on the same paths.
// Forwards and discounts are held on purpose, as in the library's "market fixed" reading: a quote's
// second route, through the parity regression that gives them, is not seen here. It is checked on
// the fitted parameters by ChainAdjoint.BumpAndRefitAgreesThroughParityToo in
// tests/svi/calibration_adjoint_test.cpp.
//
// The tolerance is the one of the registered check (docs/NOTES.md, "Stage 7b"), fixed before the
// first run and not changed since. The difference quotient at bump h is off by three things:
//   truncation  what the quotients still move by as h is halved five times, measured;
//   refit / h   two calibrations of the same quotes from other start grids differ by eps in each
//               parameter, so a price can be off by sum |d price / d parameter| eps, plus its own
//               rounding, 2^-44 of it;
//   floor       the adjoint solves a linear system of condition kappa: kappa 2^-52 of its largest
//               entry.
// JudgeByHalving passes a quote at 4 (truncation + refit / h) + floor. Two more conditions keep it
// honest: that tolerance is at most 1% of the contract's largest sensitivity, since a wide one
// would hide an error, and no path meets the local-volatility floor, which is a kink in the price.
// Such kinks are the expected cause of the 20 barrier prices on which the registered check on the
// captured chain fails; no published run establishes it (WRITEUP.md, "Open").
//
// Both sides are taken at the exact optimum of the fit, one Newton step from where its search
// stops. The first version differentiated at the stopping point, as the library does unasked, and
// 9 of its 144 comparisons failed, at up to 3.6 times the tolerance: the sensitivities there are
// off by up to 7 parts in 100,000.
//
// What this does not cover: a fit that ends on a bound. The test needs every fit free of its
// bounds, while every slice of the captured chain has the slope bound active (BENCHMARKS.md,
// SVI-10). On that bound the parameters' sensitivities are checked on hand-made slices only, by
// ChainAdjoint.BumpAndRefitAgreesWithTheExactHessianOnly, and the prices' on the captured chain
// only, by the registered check, which fails as above.
//
// The seed is the first one written down and was never changed. Seeds 1 to 40 were run too: 30
// pass, 8 have no answer because the 5-day fit ends on a bound, and 2 fail because the tolerance
// is wider than 1% of the largest sensitivity. None fails on a sensitivity.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "../svi/synthetic_chain.hpp"
#include "ad/local_vol_gradient.hpp"
#include "data/forwards.hpp"
#include "data/taifex_options.hpp"
#include "generated.hpp"
#include "pricer/local_vol.hpp"
#include "pricer/runner.hpp"
#include "svi/arbitrage.hpp"
#include "svi/calibration_adjoint.hpp"
#include "svi/chain_adjoint.hpp"
#include "svi/chain_fit.hpp"
#include "svi/chain_surface.hpp"
#include "svi/fit.hpp"

namespace aadp::acceptance {
namespace {

using svi::Vector5;

constexpr std::uint64_t kSeed = 20261225;
constexpr std::size_t kLevels = 6;
constexpr std::size_t kContracts = 3;
constexpr std::size_t kStride = AADP_SMOKE_SIZE ? 9 : 3;  // 1 quote in 3 is bumped
constexpr pricer::RunConfig kRun{.seed = kSeed, .paths = 1U << 11U, .batches = 16, .threads = 4};

// Smiles of one shape whose variance grows with time, so the surface has no arbitrage.
std::vector<taifex::OptionRow> GeneratedQuotes(Generator& g) {
  const double vol = g.Between(0.18, 0.24);
  const double b = g.Between(2.0, 4.0);
  const double rho = g.Between(-0.4, -0.1);
  const double sigma = g.Between(0.08, 0.12);
  std::vector<testing::SyntheticExpiry> expiries;
  for (const auto expiry : svi::kCalibrationExpiries) {
    const double years = txo_years_to_expiry(expiry).value_or(0.0);
    const double variance = vol * vol * years;
    expiries.push_back({.expiry = std::string(expiry),
                        .forward = 22800.0 * std::exp(0.01 * years),
                        .discount = std::exp(-0.015 * years),
                        .params = {.a = variance * (1.0 - (b * sigma)),
                                   .b = variance * b,
                                   .rho = rho,
                                   .m = 0.0,
                                   .sigma = sigma}});
  }
  return testing::SyntheticRows(expiries, 20500.0, 25000.0, 250.0);
}

struct Calibration {
  svi::SviParams params;
  svi::CalibrationAdjoint adjoint;
};

// Fits the slice, then takes one Newton step from where the fit stopped, about 1e-9 short, to the
// exact optimum, and differentiates there. Nothing for a fit that ends on a bound.
std::optional<Calibration> Calibrate(const svi::FitSlice& slice,
                                     const svi::FitOptions& options = {}) {
  const auto fit = svi::FitRawSvi(slice, options);
  if (!fit || !fit->converged || !fit->ActiveBounds().empty()) return std::nullopt;
  const auto stopped = svi::CalibrationAdjointOf(slice, *fit);
  if (!stopped) return std::nullopt;
  svi::SviParams p = fit->params;
  p.a += stopped->newton_step[0];
  p.b += stopped->newton_step[1];
  p.rho += stopped->newton_step[2];
  p.m += stopped->newton_step[3];
  p.sigma += stopped->newton_step[4];
  const auto adjoint = svi::CalibrationAdjointAt(slice, p, {});
  if (!adjoint) return std::nullopt;
  return Calibration{.params = p, .adjoint = *adjoint};
}

Vector5 AsVector(const svi::SviParams& p) { return {p.a, p.b, p.rho, p.m, p.sigma}; }

// How far apart two calibrations of the same quotes can end.
Vector5 RefitError(const svi::FitSlice& slice, const svi::SviParams& params) {
  Vector5 eps{};
  for (const svi::FitOptions& other :
       {svi::FitOptions{.grid_m = 8}, svi::FitOptions{.grid_sigma = 8}}) {
    const auto again = Calibrate(slice, other);
    EXPECT_TRUE(again.has_value());
    if (!again) continue;
    for (std::size_t p = 0; p < eps.size(); ++p) {
      eps[p] = std::max(eps[p], std::fabs(AsVector(again->params)[p] - AsVector(params)[p]));
    }
  }
  return eps;
}

// The adjoint's own rounding in each parameter: the floor above.
Vector5 AdjointRounding(const svi::CalibrationAdjoint& adjoint) {
  Vector5 out{};
  for (const Vector5& d : adjoint.exact.quote) {
    for (std::size_t p = 0; p < d.size(); ++p) {
      out[p] = std::max(out[p], adjoint.exact.condition * 0x1p-52 * std::fabs(d[p]));
    }
  }
  return out;
}

// The fitted surface, and each contract's price on it with its slope in every parameter.
struct Model {
  std::vector<svi::FitSlice> quotes;  // per expiry
  std::vector<Calibration> calibrations;
  svi::ChainSurface surface;
  std::array<svi::NamedContract, kContracts> contracts;
  std::vector<ad::LocalVolGradientEstimate> prices;
};

void Build(Model& model) {
  Generator g(kSeed);
  const auto slices = svi::BuildChainSlices(GeneratedQuotes(g), {}, svi::kCalibrationExpiries);
  ASSERT_TRUE(slices.has_value());
  for (const svi::ChainSlice& slice : *slices) {
    const auto calibration = Calibrate(slice.quotes);
    if (!calibration) FAIL() << "no calibration for " << slice.expiry;
    model.quotes.push_back(slice.quotes);
    model.calibrations.push_back(*calibration);
    model.surface.params.push_back(calibration->params);
    model.surface.terms.push_back({.expiry = slice.years,
                                   .forward = slice.parity.forward,
                                   .discount = slice.parity.discount});
  }
  model.contracts = svi::SurfaceContracts(model.surface.terms.back().expiry);
  for (const svi::NamedContract& c : model.contracts) {
    const auto price =
        ad::PriceLocalVolWithGradient(c.contract, model.surface.terms, model.surface.params, kRun);
    ASSERT_TRUE(price.has_value()) << c.name;
    EXPECT_EQ(price->floors.Floored() + price->floors.Capped(), 0U) << c.name;
    model.prices.push_back(*price);
  }
}

// The library's answer for one quote and contract, by the chain rule, and the two errors of the
// check that do not come from the quotients themselves.
struct Answer {
  double sensitivity = 0.0;
  double refit = 0.0;
  double floor = 0.0;
};

Answer ChainRule(const Model& model, std::size_t expiry, std::size_t quote, std::size_t contract,
                 const Vector5& eps, const Vector5& rounding) {
  const ad::LocalVolGradientEstimate& price = model.prices[contract];
  const Vector5& moved = model.calibrations[expiry].adjoint.exact.quote[quote];
  Answer out{.refit = 0x1p-44 * std::fabs(price.value.mean)};
  for (std::size_t p = 0; p < moved.size(); ++p) {
    const double slope = price.gradient[(expiry * moved.size()) + p].mean;
    out.sensitivity += slope * moved[p];
    out.refit += std::fabs(slope) * eps[p];
    out.floor += std::fabs(slope) * rounding[p];
  }
  return out;
}

// The other way: move the quote up and down by h, calibrate again, price again.
struct Bumps {
  std::array<double, kLevels> h{};
  std::array<bool, kLevels> usable{};
  std::array<std::array<double, kLevels>, kContracts> quotient{};
};

// Every contract's price with one quote moved, or nothing if the moved quotes do not calibrate.
std::optional<std::array<double, kContracts>> PricesWith(const Model& model, std::size_t expiry,
                                                         std::size_t quote, double move) {
  svi::FitSlice moved = model.quotes[expiry];
  moved.quotes[quote].price += move;
  const auto calibration = Calibrate(moved);
  if (!calibration) return std::nullopt;
  std::vector<svi::SviParams> params = model.surface.params;
  params[expiry] = calibration->params;
  std::array<double, kContracts> out{};
  for (std::size_t c = 0; c < kContracts; ++c) {
    const auto price =
        pricer::PriceLocalVol(model.contracts[c].contract, model.surface.terms, params, kRun);
    if (!price) return std::nullopt;
    out[c] = price->value.mean;
  }
  return out;
}

Bumps BumpAndCalibrateAgain(const Model& model, std::size_t expiry, std::size_t quote) {
  const svi::FitQuote& q = model.quotes[expiry].quotes[quote];
  Bumps out;
  for (std::size_t level = 0; level < kLevels; ++level) {
    const double h = std::ldexp(std::min(q.noise, q.price / 2.0), -static_cast<int>(level));
    const auto up = PricesWith(model, expiry, quote, h);
    const auto down = PricesWith(model, expiry, quote, -h);
    out.h[level] = h;
    if (!up || !down) continue;
    out.usable[level] = true;
    for (std::size_t c = 0; c < kContracts; ++c) {
      out.quotient[c][level] = ((*up)[c] - (*down)[c]) / (2.0 * h);
    }
  }
  return out;
}

TEST(AcceptanceQuotes, SensitivitiesAgreeWithBumpingAQuoteAndCalibratingAgain) {
  Model model;
  ASSERT_NO_FATAL_FAILURE(Build(model));
  std::array<double, kContracts> largest{};  // sensitivity
  std::array<double, kContracts> widest{};   // tolerance
  double worst = 0.0;                        // error / tolerance
  std::size_t compared = 0;
  for (std::size_t expiry = 0; expiry < model.quotes.size(); ++expiry) {
    const Vector5 eps = RefitError(model.quotes[expiry], model.surface.params[expiry]);
    const Vector5 rounding = AdjointRounding(model.calibrations[expiry].adjoint);
    for (std::size_t quote = 0; quote < model.quotes[expiry].quotes.size(); quote += kStride) {
      const Bumps bumps = BumpAndCalibrateAgain(model, expiry, quote);
      for (std::size_t c = 0; c < kContracts; ++c) {
        const Answer library = ChainRule(model, expiry, quote, c, eps, rounding);
        const svi::HalvingJudgement j =
            svi::JudgeByHalving(bumps.h, bumps.quotient[c], bumps.usable, library.refit,
                                library.sensitivity, library.floor);
        EXPECT_TRUE(j.pass) << model.contracts[c].name << ", expiry " << expiry << ", quote "
                            << quote << ": library " << library.sensitivity << ", bumped "
                            << j.estimate << ", tolerance " << j.tolerance;
        largest[c] = std::max(largest[c], std::fabs(library.sensitivity));
        widest[c] = std::max(widest[c], j.tolerance);
        worst = std::max(worst, j.error / j.tolerance);
        ++compared;
      }
    }
  }
  for (std::size_t c = 0; c < kContracts; ++c) {
    EXPECT_LE(widest[c], 0.01 * largest[c])
        << "too wide to show an error: " << model.contracts[c].name;
  }
  std::printf("%zu sensitivities compared, worst error %.2g of its tolerance\n", compared, worst);
}

}  // namespace
}  // namespace aadp::acceptance
