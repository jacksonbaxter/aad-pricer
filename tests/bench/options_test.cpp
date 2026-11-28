#include <gtest/gtest.h>

#include <expected>
#include <string>
#include <vector>

#include "harness.hpp"

namespace aadp::bench {
namespace {

std::expected<HarnessOptions, std::string> parse(std::vector<std::string> args) {
  args.insert(args.begin(), "bench");
  std::vector<char*> argv;
  argv.reserve(args.size());
  for (std::string& arg : args) {
    argv.push_back(arg.data());
  }
  return parse_harness_options(static_cast<int>(argv.size()), argv.data());
}

TEST(HarnessOptions, TakesItsOwnFlagsAndPassesTheRestOn) {
  const auto options =
      parse({"--pin-cpu=4", "--reportable", "--source-root=.", "--batches=10", "--repetitions=2",
             "--warmup-ms=1", "--gb-warmup-s=0.5", "--batch-units=8", "--benchmark_filter=x"});
  ASSERT_TRUE(options.has_value()) << options.error();
  EXPECT_EQ(options->pin_cpu, 4);
  EXPECT_TRUE(options->reportable);
  EXPECT_EQ(options->batches, 10);
  EXPECT_EQ(options->repetitions, 2);
  EXPECT_EQ(options->warmup_ms, 1);
  EXPECT_DOUBLE_EQ(options->gb_warmup_s, 0.5);
  EXPECT_EQ(options->batch_units, 8U);
  EXPECT_EQ(options->passthrough, (std::vector<std::string>{"bench", "--benchmark_filter=x"}));
}

TEST(HarnessOptions, TakesTheCpusMeantToBeIdle) {
  const auto none = parse({});
  ASSERT_TRUE(none.has_value()) << none.error();
  EXPECT_TRUE(none->meant_idle_cpus.empty());
  const auto options = parse({"--meant-idle-cpus=5,7"});
  ASSERT_TRUE(options.has_value()) << options.error();
  EXPECT_EQ(options->meant_idle_cpus, (std::vector<int>{5, 7}));
  EXPECT_EQ(options->passthrough, (std::vector<std::string>{"bench"}));
}

TEST(HarnessOptions, RefusesBadValues) {
  for (const std::string arg :
       {"--pin-cpu=", "--pin-cpu=-1", "--pin-cpu=x", "--meant-idle-cpus=", "--meant-idle-cpus=none",
        "--meant-idle-cpus=5-", "--batches=0", "--batches=1x", "--repetitions=0", "--warmup-ms=-1",
        "--gb-warmup-s=0", "--gb-warmup-s=x", "--batch-units=0"}) {
    EXPECT_FALSE(parse({arg}).has_value()) << arg;
  }
}

// Whole numbers the option's type cannot hold, beyond 2^64 and beyond 2^31, and one far too
// long: the parser must refuse them, not keep a default or a wrapped value.
TEST(HarnessOptions, RefusesValuesOutOfRange) {
  const std::string too_long(400, '7');
  for (const std::string& arg : {std::string("--batches=99999999999999999999"),
                                 std::string("--repetitions=99999999999999999999"),
                                 std::string("--warmup-ms=99999999999999999999"),
                                 std::string("--batch-units=99999999999999999999"),
                                 std::string("--pin-cpu=99999999999"), "--batches=" + too_long}) {
    EXPECT_FALSE(parse({arg}).has_value()) << arg;
  }
}

}  // namespace
}  // namespace aadp::bench
