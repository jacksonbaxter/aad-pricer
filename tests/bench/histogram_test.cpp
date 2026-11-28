#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "harness.hpp"
#include "latency.hpp"

namespace aadp::bench {
namespace {

TEST(BatchGate, FloorsAt100Nanoseconds) {
  EXPECT_DOUBLE_EQ(min_batch_span_ns(0.1), 100.0);
  EXPECT_DOUBLE_EQ(target_batch_span_ns(0.1), 100.0);
}

// Linux: about 10 ns granularity and about 20 ns between reads. Mac: 41.67 ns ticks.
TEST(BatchGate, ScalesWithMeasuredResolution) {
  EXPECT_DOUBLE_EQ(min_batch_span_ns(20.0), 200.0);
  EXPECT_DOUBLE_EQ(min_batch_span_ns(41.67), 416.7);
  EXPECT_GT(min_batch_span_ns(41.67), 3 * 41.67) << "a few 42 ns ticks is not enough";
  EXPECT_DOUBLE_EQ(target_batch_span_ns(41.67), 4167.0);
}

TEST(Histogram, RefusesWhenAnyBatchIsBelowTheGate) {
  const std::vector<std::int64_t> batches = {5000, 5000, 400, 5000};
  const auto histogram = LatencyHistogram::from_batches(batches, 416.7);
  ASSERT_FALSE(histogram.has_value());
  EXPECT_NE(histogram.error().find("refusing to produce a histogram"), std::string::npos);
}

TEST(Histogram, RefusesAtTheFloorOnAFineTimer) {
  const std::vector<std::int64_t> batches = {99, 99, 99};
  EXPECT_FALSE(LatencyHistogram::from_batches(batches, min_batch_span_ns(1.0)).has_value());
}

TEST(Histogram, RefusesNoBatchesAndNoGate) {
  EXPECT_FALSE(LatencyHistogram::from_batches({}, 100.0).has_value());
  const std::vector<std::int64_t> batches = {500};
  EXPECT_FALSE(LatencyHistogram::from_batches(batches, 0.0).has_value());
}

TEST(Histogram, RefusesAValueItCannotHold) {
  const std::vector<std::int64_t> batches = {7'200'000'000'000};
  EXPECT_FALSE(LatencyHistogram::from_batches(batches, 100.0).has_value());
}

TEST(Histogram, PublishesPercentilesOfBatchesAtOrAboveTheGate) {
  std::vector<std::int64_t> batches;
  for (std::int64_t i = 1; i <= 1000; ++i) {
    batches.push_back(1000 + i);
  }
  const auto histogram = LatencyHistogram::from_batches(batches, 417.0);
  ASSERT_TRUE(histogram.has_value()) << histogram.error();
  EXPECT_EQ(histogram->count(), 1000);
  const auto values = histogram->values();
  std::vector<std::string> labels;
  for (const PublishedValue& value : values) {
    labels.push_back(value.label);
    if (!value.ns) FAIL() << value.label;
    EXPECT_GE(*value.ns, 1000) << value.label;
    EXPECT_LE(*value.ns, 2010) << value.label;
  }
  EXPECT_EQ(labels,
            (std::vector<std::string>{"min", "p50", "p90", "p99", "p99.9", "p99.99", "max"}));
}

// The published values themselves, worked out by hand. At 3 significant figures HdrHistogram
// holds every value below 2048 exactly, and its value at percentile q is the smallest recorded
// value whose count reaches q / 100 x 1000 + 0.5, rounded down: of 1001 to 2000, the 500th
// (1500), the 900th, the 990th, the 999th and the 1000th.
TEST(Histogram, PublishesThePercentilesOfItsBatches) {
  std::vector<std::int64_t> batches;
  for (std::int64_t i = 1; i <= 1000; ++i) {
    batches.push_back(1000 + i);
  }
  const auto histogram = LatencyHistogram::from_batches(batches, 417.0);
  ASSERT_TRUE(histogram.has_value()) << histogram.error();
  const std::vector<std::int64_t> expected = {1001, 1500, 1900, 1990, 1999, 2000, 2000};
  const auto values = histogram->values();
  ASSERT_EQ(values.size(), expected.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    EXPECT_EQ(values[i].ns, std::optional<std::int64_t>(expected[i])) << values[i].label;
  }
}

TEST(Publishable, WithholdsAValueTheTimerCannotResolve) {
  EXPECT_FALSE(publishable(416, 416.7).has_value());
  EXPECT_EQ(publishable(417, 416.7), 417);
}

TEST(Render, WritesEveryFieldTheTableReads) {
  const std::vector<std::int64_t> batches = {1000, 1000, 1000};
  const auto histogram = LatencyHistogram::from_batches(batches, 500.0);
  ASSERT_TRUE(histogram.has_value());
  const std::string body = render_histogram(4, *histogram, 41.67);
  EXPECT_NE(body.find("batch_units 4\n"), std::string::npos);
  EXPECT_NE(body.find("batches 3\n"), std::string::npos);
  EXPECT_NE(body.find("gate_ns 500.0\n"), std::string::npos);
  EXPECT_NE(body.find("timer_resolution_ns 41.670\n"), std::string::npos);
  EXPECT_NE(body.find("p50 1000\n"), std::string::npos);
  EXPECT_NE(body.find("p99 1000\n"), std::string::npos);
  EXPECT_NE(body.find("max 1000\n"), std::string::npos);
}

TEST(SizeBatch, GrowsUntilTheTargetIsReached) {
  const auto timed = [](std::uint64_t units) { return static_cast<double>(units) * 30.0; };
  const auto sizing = size_batch(timed, 4167.0);
  ASSERT_TRUE(sizing.has_value()) << sizing.error();
  EXPECT_EQ(sizing->units, 256U);
  EXPECT_DOUBLE_EQ(sizing->median_span_ns, 7680.0);
}

TEST(SizeBatch, UsesTheMedianSoOneSlowTrialDoesNotDecide) {
  int calls = 0;
  const auto timed = [&calls](std::uint64_t units) {
    return ++calls == 1 ? 1e9 : static_cast<double>(units);
  };
  const auto sizing = size_batch(timed, 64.0);
  ASSERT_TRUE(sizing.has_value());
  EXPECT_EQ(sizing->units, 64U);
}

TEST(SizeBatch, RefusesAWorkloadThatNeverReachesTheTarget) {
  const auto timed = [](std::uint64_t) { return 0.0; };
  EXPECT_FALSE(size_batch(timed, 100.0).has_value());
}

}  // namespace
}  // namespace aadp::bench
