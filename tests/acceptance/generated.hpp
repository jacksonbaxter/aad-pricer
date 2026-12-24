// Generated market inputs for the acceptance tests. The seed fixes them on every host and is
// printed, so a failure can be run again.
#ifndef AADP_TESTS_ACCEPTANCE_GENERATED_HPP_
#define AADP_TESTS_ACCEPTANCE_GENERATED_HPP_

#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

#include "pricer/contract.hpp"

namespace aadp::acceptance {

class Generator {
 public:
  explicit Generator(std::uint64_t seed) : engine_(seed) {
    std::printf("generated inputs: seed %llu\n", static_cast<unsigned long long>(seed));
  }
  // Not std::uniform_real_distribution, whose numbers differ between standard libraries.
  double Between(double low, double high) {
    return low + ((high - low) * static_cast<double>(engine_() >> 11U) * 0x1p-53);
  }

 private:
  std::mt19937_64 engine_;
};

inline pricer::Market<double> AnyMarket(Generator& g) {
  return {.spot = g.Between(50.0, 150.0),
          .sigma = g.Between(0.15, 0.5),
          .r = g.Between(-0.02, 0.08),
          .q = g.Between(0.0, 0.05),
          .maturity = g.Between(0.25, 2.0)};
}

// One contract of each kind on that market, struck within 10% of the spot, with barriers 3% to 25%
// away, so that some paths pass close by: call or put, 2 to 12 dates.
inline std::vector<pricer::Contract> OneOfEach(Generator& g, const pricer::Market<double>& m) {
  using pricer::Product;
  std::vector<pricer::Contract> contracts;
  for (const Product product : {Product::kEuropean, Product::kDigital, Product::kAsianArithmetic,
                                Product::kAsianGeometric, Product::kBarrier, Product::kBarrier}) {
    pricer::Contract c;
    c.product = product;
    c.type = g.Between(0.0, 1.0) < 0.5 ? pricer::OptionType::kCall : pricer::OptionType::kPut;
    c.strike = m.spot * g.Between(0.9, 1.1);
    c.steps = static_cast<std::uint32_t>(g.Between(2.0, 13.0));
    if (product == Product::kBarrier) {
      const bool down = c.type == pricer::OptionType::kCall;
      c.barrier.direction = down ? pricer::Direction::kDown : pricer::Direction::kUp;
      c.barrier.level = m.spot * (down ? g.Between(0.75, 0.97) : g.Between(1.03, 1.25));
    }
    contracts.push_back(c);
  }
  // The first barrier is watched all the time (the bridge), the second only at its dates.
  contracts.back().barrier.monitoring = pricer::Monitoring::kDiscrete;
  contracts.back().barrier.treatment = pricer::Treatment::kOneStep;
  return contracts;
}

}  // namespace aadp::acceptance

#endif  // AADP_TESTS_ACCEPTANCE_GENERATED_HPP_
