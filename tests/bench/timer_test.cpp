#include "platform/timer.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

namespace aadp::platform {
namespace {

TEST(ReadStats, FindsGranularityFromMultiples) {
  // Reads that only land on multiples of 20, as a TSC with a coarse update does.
  const std::array<std::uint64_t, 6> reads = {1000, 1040, 1060, 1060, 1140, 1180};
  const ReadStats stats = analyse_reads(reads);
  EXPECT_EQ(stats.reads, 6U);
  EXPECT_EQ(stats.repeats, 1U);
  EXPECT_EQ(stats.backward, 0U);
  EXPECT_EQ(stats.granularity, 20U);
  EXPECT_EQ(stats.min_nonzero_delta, 20U);
}

TEST(ReadStats, SeparatesGranularityFromReadCost) {
  // The counter steps by 20 but two reads are never closer than 40.
  const std::array<std::uint64_t, 4> reads = {0, 60, 100, 160};
  const ReadStats stats = analyse_reads(reads);
  EXPECT_EQ(stats.granularity, 20U);
  EXPECT_EQ(stats.min_nonzero_delta, 40U);
}

TEST(ReadStats, CountsBackwardSteps) {
  const std::array<std::uint64_t, 3> reads = {100, 90, 120};
  EXPECT_EQ(analyse_reads(reads).backward, 1U);
}

TEST(ReadStats, AFrozenTimerHasNoResolution) {
  const std::array<std::uint64_t, 3> reads = {7, 7, 7};
  const ReadStats stats = analyse_reads(reads);
  EXPECT_EQ(stats.granularity, 0U);
  EXPECT_EQ(stats.min_nonzero_delta, 0U);
}

TEST(ReadStats, HandlesTooFewReads) {
  EXPECT_EQ(analyse_reads(std::span<const std::uint64_t>{}).granularity, 0U);
  const std::array<std::uint64_t, 1> one = {5};
  EXPECT_EQ(analyse_reads(one).reads, 1U);
}

TEST(Timer, ReportsAnObservedResolution) {
  const TimerReport report = calibrate_timer();
  EXPECT_EQ(timer_problem(report), "");
  EXPECT_GT(report.ticks_per_second, 0.0);
  EXPECT_GT(report.tick_reads.granularity, 0U);
  EXPECT_GT(report.tick_resolution_ns, 0.0);
  EXPECT_GE(report.tick_resolution_ns, report.tick_granularity_ns);
  EXPECT_GE(report.tick_resolution_ns, report.tick_min_delta_ns);
  EXPECT_GT(report.tick_read_cost_ns, 0.0);
  EXPECT_GT(report.clock_resolution_ns, 0.0);
  EXPECT_GT(report.clock_getres_ns, 0.0);
  EXPECT_STRNE(report.tick_source, "");
  EXPECT_STREQ(report.clock_source, "CLOCK_MONOTONIC_RAW");
}

TEST(Timer, ResolutionFollowsFromTheDeltasAndTheCalibratedRate) {
  const TimerReport report = calibrate_timer();
  const double expected =
      static_cast<double>(report.tick_reads.min_nonzero_delta) * 1e9 / report.ticks_per_second;
  EXPECT_DOUBLE_EQ(report.tick_min_delta_ns, expected);
}

// The limit is the one timer_problem enforces, because a wider spread would make every
// nanosecond figure in a results file unreliable.
TEST(Timer, TwoCalibrationsAgreeToOnePercent) {
  const double first = calibrate_timer().ticks_per_second;
  const double second = calibrate_timer().ticks_per_second;
  EXPECT_NEAR(first / second, 1.0, 0.01);
}

// The clock read between two tick reads, from the tightest of several tries, so that an
// interrupt between the reads cannot skew one end of the interval.
struct Bracket {
  double ticks = 0;
  std::uint64_t ns = 0;
};

Bracket ReadBracket() {
  Bracket best;
  std::uint64_t best_width = ~std::uint64_t{0};
  for (int i = 0; i < 16; ++i) {
    const std::uint64_t before = read_ticks();
    const std::uint64_t ns = clock_ns();
    const std::uint64_t after = read_ticks();
    if (after >= before && after - before < best_width) {
      best_width = after - before;
      best.ticks = (static_cast<double>(before) + static_cast<double>(after)) / 2.0;
      best.ns = ns;
    }
  }
  return best;
}

// Both sides: the ticks over 20 ms of the clock, at the calibrated rate, must give those 20 ms
// to within the 1% that timer_problem allows the calibration's spread. A rate off by any factor
// fails, whichever way.
TEST(Timer, TicksAdvanceAgainstTheClock) {
  const TimerReport report = calibrate_timer();
  const Bracket start = ReadBracket();
  while (clock_ns() - start.ns < 20'000'000) {
  }
  const Bracket end = ReadBracket();
  const double tick_ns = (end.ticks - start.ticks) * 1e9 / report.ticks_per_second;
  const auto clock_elapsed_ns = static_cast<double>(end.ns - start.ns);
  EXPECT_GT(clock_elapsed_ns, 19'000'000.0);
  EXPECT_NEAR(tick_ns / clock_elapsed_ns, 1.0, 0.01);
}

TEST(TimerProblem, FlagsUnusableReports) {
  TimerReport report;
  EXPECT_NE(timer_problem(report), "");
  report.ticks_per_second = 1e6;
  EXPECT_NE(timer_problem(report), "");
  report.tick_reads.granularity = 1;
  EXPECT_EQ(timer_problem(report), "");
  report.tick_reads.backward = 1;
  EXPECT_NE(timer_problem(report), "");
  report.tick_reads.backward = 0;
  report.calibration_spread = 0.02;
  EXPECT_NE(timer_problem(report), "");
}

}  // namespace
}  // namespace aadp::platform
