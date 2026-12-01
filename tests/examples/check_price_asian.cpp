// Judges the output of the usage example, examples/price_asian.cpp, read on standard input, by
// the tolerance rule of BENCHMARKS.md section 10 (src/oracle/tolerance.hpp):
//   |mean - ref| <= t(1 - alpha_F / (2K), B - 1) SE + b,   and   SE <= ceiling
//
//   aadp_example_price_asian | aadp_example_price_asian_check     (from the repository root)
//
// Two comparisons, so K = 2: the price against the closed form O4 and delta against GA.delta,
// with their b, from references/oracle_values.csv. alpha_F is the plan's. N and B are what the
// example prints. Each ceiling is the one references/comparison_plan.csv fixed for the same
// comparison, row GA.value or GA.delta, carried to N as the plan's ceilings scale with N,
// se_ceiling * sqrt(N_plan / N). That holds for the plan's B only, so another B is refused.
//
// Echoes its input, then one line per comparison. Exit 0 both pass, 1 one fails, 2 the input or a
// reference file cannot be read.
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "oracle/plan.hpp"
#include "oracle/references.hpp"
#include "oracle/tolerance.hpp"

namespace aadp {
namespace {

constexpr std::size_t kComparisons = 2;

std::vector<std::string> Words(const std::string& line) {
  std::istringstream stream(line);
  return {std::istream_iterator<std::string>(stream), std::istream_iterator<std::string>()};
}

template <class Number>
std::optional<Number> Parse(std::string_view text) {
  Number value{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size()) return std::nullopt;
  return value;
}

struct Output {
  std::uint64_t paths = 0;
  std::uint32_t batches = 0;
  std::optional<BatchStatistics> price;
  std::optional<BatchStatistics> delta;
};

std::optional<BatchStatistics> Row(const std::vector<std::string>& words) {
  if (words.size() != 3) return std::nullopt;
  const auto mean = Parse<double>(words[1]);
  const auto standard_error = Parse<double>(words[2]);
  if (!mean || !standard_error) return std::nullopt;
  return BatchStatistics{.mean = *mean, .standard_error = *standard_error};
}

Output ReadOutput(std::istream& input) {
  Output output;
  std::string line;
  while (std::getline(input, line)) {
    std::printf("| %s\n", line.c_str());
    const std::vector<std::string> words = Words(line);
    if (words.size() >= 5 && words[1] == "paths" && words[2] == "in" && words[4] == "batches,") {
      output.paths = Parse<std::uint64_t>(words[0]).value_or(0);
      output.batches = Parse<std::uint32_t>(words[3]).value_or(0);
    } else if (!words.empty() && words[0] == "price") {
      output.price = Row(words);
    } else if (!words.empty() && words[0] == "delta") {
      output.delta = Row(words);
    }
  }
  return output;
}

std::optional<std::string> ReadFile(const char* path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return std::nullopt;
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

const PlanRow* FindRow(const Plan& plan, std::string_view id) {
  for (const PlanRow& row : plan.rows) {
    if (row.id == id) return &row;
  }
  return nullptr;
}

// One comparison. Returns 0 pass, 1 fail, 2 cannot judge.
int Judge(const char* name, const std::optional<BatchStatistics>& stats, const Output& output,
          const Plan& plan, const ReferenceTable& references, std::string_view plan_id) {
  const PlanRow* row = FindRow(plan, plan_id);
  const Reference* reference = row != nullptr ? references.Find(row->reference) : nullptr;
  if (!stats) {
    std::printf("%s: cannot judge, no row in the output\n", name);
    return 2;
  }
  if (reference == nullptr || output.paths == 0) {
    std::printf("%s: cannot judge, no %s\n", name,
                reference == nullptr ? "plan row or reference" : "path count in the output");
    return 2;
  }
  if (output.batches != row->batches) {
    std::printf("%s: B is %u, the plan's is %u\n", name, output.batches, row->batches);
    return 2;
  }
  const double ceiling = row->se_ceiling * std::sqrt(static_cast<double>(row->paths) /
                                                     static_cast<double>(output.paths));
  const ToleranceLimits limits{
      .b = reference->b,
      .se_ceiling = ceiling,
      .critical = CriticalValue(plan.header.alpha_f, kComparisons, output.batches)};
  const ToleranceResult result = ApplyTolerance(*stats, reference->value, limits);
  std::printf(
      "%s against %s: estimate %.6f, reference %.12f, SE %.6f, bound %.6f (t %.4f), "
      "ceiling %.6f: %s\n",
      name, reference->id.c_str(), result.estimate, result.reference, result.standard_error,
      result.bound, limits.critical, result.se_ceiling,
      result.passed() ? "pass" : result.failed_condition());
  return result.passed() ? 0 : 1;
}

int Main() {
  const Output output = ReadOutput(std::cin);
  const auto plan_text = ReadFile("references/comparison_plan.csv");
  const auto reference_text = ReadFile("references/oracle_values.csv");
  if (!plan_text || !reference_text) {
    std::printf("cannot read references/ (run from the repository root)\n");
    return 2;
  }
  const auto plan = DecodePlan(*plan_text);
  const auto references = DecodeReferences(*reference_text);
  if (!plan || !references) {
    std::printf("cannot decode references/comparison_plan.csv or references/oracle_values.csv\n");
    return 2;
  }
  const int price = Judge("price", output.price, output, *plan, *references, "GA.value");
  const int delta = Judge("delta", output.delta, output, *plan, *references, "GA.delta");
  if (price == 2 || delta == 2) return 2;
  return price + delta == 0 ? 0 : 1;
}

}  // namespace
}  // namespace aadp

int main() {
  try {
    return aadp::Main();
  } catch (const std::exception& error) {
    std::printf("aadp_example_price_asian_check: %s\n", error.what());
    return 2;
  }
}
