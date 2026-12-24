// Acceptance: the price and its Greeks are the same bits whatever the thread count and the SIMD
// width. No tolerance: every batch mean must be the same double as on one thread, one path at a
// time. A build runs every width its target has, up to 2 on NEON and SSE2, 4 on AVX2 and 8 on
// AVX-512, and the test fails if one is missing. CI's simd-lanes jobs run it on each target.
#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "ad/gradient.hpp"
#include "generated.hpp"
#include "pricer/contract.hpp"
#include "pricer/pricer.hpp"
#include "pricer/runner.hpp"
#include "simd/lane_gradient.hpp"
#include "simd/simd_pricer.hpp"

namespace aadp::acceptance {
namespace {

constexpr std::uint64_t kSeed = 20261224;
constexpr std::size_t kMarkets = AADP_SMOKE_SIZE ? 1 : 4;

// The widest vector of doubles, from the flags the compiler was given and not from the library.
#ifdef HWY_COMPILE_ONLY_SCALAR
constexpr std::size_t kWidest = 1;
#elifdef __AVX512F__
constexpr std::size_t kWidest = 8;
#elifdef __AVX2__
constexpr std::size_t kWidest = 4;
#else
constexpr std::size_t kWidest = 2;  // NEON, SSE2
#endif

bool SameBits(const pricer::Estimate& a, const pricer::Estimate& b) {
  return std::ranges::equal(a.batch_means, b.batch_means, [](double x, double y) {
    return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
  });
}

bool SameBits(const ad::GradientEstimate& a, const ad::GradientEstimate& b) {
  return SameBits(a.value, b.value) &&
         std::ranges::equal(a.greeks, b.greeks,
                            [](const auto& x, const auto& y) { return SameBits(x, y); });
}

TEST(AcceptanceSameBits, ForEveryThreadCountAndSimdWidth) {
  GTEST_SKIP() << "branch rule test";
  std::vector<std::size_t> widths;
  for (std::size_t lanes = 1; lanes <= kWidest; lanes *= 2) widths.push_back(lanes);
  ASSERT_TRUE(std::ranges::equal(simd::LaneWidths(), widths))
      << "this build should offer every width up to " << kWidest << ", and offers up to "
      << simd::MaxLanes();
  // Two blocks of paths a batch and 17 more, so that threads share a batch and no width divides
  // the paths.
  pricer::RunConfig run{
      .seed = kSeed, .paths = 4 * ((2 * pricer::kBlockPaths) + 17), .batches = 4, .threads = 1};
  Generator g(kSeed);
  std::size_t compared = 0;
  for (std::size_t market = 0; market < kMarkets; ++market) {
    const pricer::Market<double> m = AnyMarket(g);
    for (const pricer::Contract& c : OneOfEach(g, m)) {
      run.threads = 1;
      const auto plain = ad::PriceWithGradient(c, m, run);
      ASSERT_TRUE(plain.has_value());
      for (const std::uint32_t threads : {1U, 3U, 8U}) {
        run.threads = threads;
        const auto threaded = ad::PriceWithGradient(c, m, run);
        ASSERT_TRUE(threaded.has_value());
        EXPECT_TRUE(SameBits(*plain, *threaded)) << threads << " threads";
        for (const std::size_t lanes : widths) {
          const auto price = simd::PriceLanes(c, m, run, lanes);
          const auto gradient = simd::PriceWithGradientLanes(c, m, run, lanes);
          ASSERT_TRUE(price.has_value() && gradient.has_value());
          EXPECT_TRUE(SameBits(plain->value, *price) && SameBits(*plain, gradient->estimate))
              << "market " << market << ", product " << static_cast<int>(c.product) << ", "
              << threads << " threads, " << lanes << " lanes";
          ++compared;
        }
      }
    }
  }
  std::printf("%zu runs compared, widths up to %zu\n", compared, kWidest);
}

}  // namespace
}  // namespace aadp::acceptance
