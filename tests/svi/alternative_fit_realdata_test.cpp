// The alternative start fits behind the bump-and-recalibrate check of
// aadp_quote_sensitivity_report, on the chain fitted to the pinned captures. The tool's check mode
// takes each slice's refit error from two more fits of the same quotes, from default FitOptions
// with grid_m = 8 and then with grid_sigma = 8, and uses them whenever a value comes back. These
// tests run those six fits exactly so (the chain built and fitted as the tool's Load does) and
// assert what the tool does not: each converged, and each found the base fit's active bounds.
// Each prints its slice's refit error at full precision, the figure the check's results file
// carries. The files are never committed. With no file the tests skip, visibly, and say how to
// get it.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "data/taifex_csv.hpp"
#include "data/taifex_futures.hpp"
#include "data/taifex_options.hpp"
#include "svi/arbitrage.hpp"
#include "svi/chain_fit.hpp"
#include "svi/fit.hpp"

namespace aadp::svi {
namespace {

namespace fs = std::filesystem;

// Tests run with the repo root as working directory.
fs::path data_dir() {
  const char* override_dir = std::getenv("AADP_DATA_DIR");
  return override_dir != nullptr ? fs::path(override_dir) : fs::path("data");
}

std::optional<std::string> load(std::string_view name) {
  const fs::path path = data_dir() / name;
  if (!fs::exists(path)) {
    return std::nullopt;
  }
  auto bytes = taifex::read_binary_file(path);
  EXPECT_TRUE(bytes.has_value()) << bytes.error();
  return bytes ? std::optional<std::string>(std::move(*bytes)) : std::nullopt;
}

// A macro because GTEST_SKIP has to return from the test body itself.
// NOLINTBEGIN(cppcoreguidelines-macro-usage,bugprone-macro-parentheses): declares a named variable.
#define AADP_LOAD_OR_SKIP(variable, name)                                            \
  const std::optional<std::string> variable = load(name);                            \
  if (!variable) {                                                                   \
    GTEST_SKIP() << "SKIPPED: " << (data_dir() / (name)).string()                    \
                 << " is absent, so this real-file test did not run. Fetch it with " \
                    "scripts/fetch_data.sh.";                                        \
  }
// NOLINTEND(cppcoreguidelines-macro-usage,bugprone-macro-parentheses)

constexpr std::string_view kOptionsFile = "DailyMarketReportOpt.csv";
constexpr std::string_view kFuturesFile = "DailyMarketReportFut.csv";

// The check's three slices, and its two alternative grids per slice.
constexpr std::size_t kSlices = 3;
constexpr std::size_t kGrids = 2;

std::array<FitOptions, kGrids> AlternativeGrids() {
  FitOptions alt1;
  alt1.grid_m = 8;
  FitOptions alt2;
  alt2.grid_sigma = 8;
  return {alt1, alt2};
}

std::array<double, 5> AsArray(const SviParams& p) { return {p.a, p.b, p.rho, p.m, p.sigma}; }

struct Chain {
  std::vector<ChainSlice> slices;
  SurfaceFit fit;
};

std::optional<Chain> Fitted(const std::string& option_bytes, const std::string& future_bytes) {
  const auto options = taifex::read_options(option_bytes);
  const auto futures = taifex::read_futures(future_bytes);
  EXPECT_TRUE(options.has_value() && futures.has_value());
  if (!options || !futures) return std::nullopt;
  auto slices = BuildChainSlices(options->rows, futures->rows, kCalibrationExpiries);
  EXPECT_TRUE(slices.has_value());
  if (!slices) return std::nullopt;
  Chain out{.slices = std::move(*slices), .fit = {}};
  out.fit = FitChain(out.slices);
  return out;
}

TEST(RealAlternativeFits, EveryAlternativeStartFitOfTheCheckConverges) {
  AADP_LOAD_OR_SKIP(option_bytes, kOptionsFile);
  AADP_LOAD_OR_SKIP(future_bytes, kFuturesFile);
  const std::optional<Chain> chain = Fitted(*option_bytes, *future_bytes);
  if (!chain) GTEST_FAIL() << "the chain did not build";
  ASSERT_EQ(chain->slices.size(), kSlices);
  std::size_t fits = 0;
  std::size_t converged = 0;
  for (std::size_t j = 0; j < kSlices; ++j) {
    const ChainSlice& slice = chain->slices[j];
    ASSERT_TRUE(chain->fit.slices[j].fit.has_value()) << slice.expiry;
    const std::array<double, 5> base = AsArray(chain->fit.slices[j].fit->params);
    std::array<double, 5> refit{};
    for (const FitOptions& alt : AlternativeGrids()) {
      const auto fit = FitRawSvi(slice.quotes, alt);
      ++fits;
      ASSERT_TRUE(fit.has_value()) << slice.expiry << ": " << FitErrorName(fit.error().code);
      EXPECT_TRUE(fit->converged) << slice.expiry << " grid_m " << alt.grid_m << " grid_sigma "
                                  << alt.grid_sigma << ": did not converge";
      converged += fit->converged ? 1U : 0U;
      const std::array<double, 5> got = AsArray(fit->params);
      for (std::size_t p = 0; p < 5; ++p) refit[p] = std::max(refit[p], std::abs(got[p] - base[p]));
    }
    std::printf("refit error %s a %.17g b %.17g rho %.17g m %.17g sigma %.17g\n",
                slice.expiry.c_str(), refit[0], refit[1], refit[2], refit[3], refit[4]);
  }
  std::printf("alternative start fits: %zu, converged: %zu\n", fits, converged);
  EXPECT_EQ(fits, kSlices * kGrids);
  EXPECT_EQ(converged, kSlices * kGrids);
}

TEST(RealAlternativeFits, EveryAlternativeStartFitKeepsTheActiveBounds) {
  AADP_LOAD_OR_SKIP(option_bytes, kOptionsFile);
  AADP_LOAD_OR_SKIP(future_bytes, kFuturesFile);
  const std::optional<Chain> chain = Fitted(*option_bytes, *future_bytes);
  if (!chain) GTEST_FAIL() << "the chain did not build";
  ASSERT_EQ(chain->slices.size(), kSlices);
  std::size_t same = 0;
  for (std::size_t j = 0; j < kSlices; ++j) {
    const ChainSlice& slice = chain->slices[j];
    ASSERT_TRUE(chain->fit.slices[j].fit.has_value()) << slice.expiry;
    const std::vector<Bound> base = chain->fit.slices[j].fit->ActiveBounds();
    for (const FitOptions& alt : AlternativeGrids()) {
      const auto fit = FitRawSvi(slice.quotes, alt);
      ASSERT_TRUE(fit.has_value()) << slice.expiry;
      const std::vector<Bound> got = fit->ActiveBounds();
      EXPECT_EQ(got, base) << slice.expiry << " grid_m " << alt.grid_m << " grid_sigma "
                           << alt.grid_sigma << ": the active bounds differ from the fit's";
      same += got == base ? 1U : 0U;
    }
  }
  std::printf("alternative start fits with the fit's active bounds: %zu of %zu\n", same,
              kSlices * kGrids);
  EXPECT_EQ(same, kSlices * kGrids);
}

}  // namespace
}  // namespace aadp::svi
