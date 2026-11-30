// The bias of each barrier treatment under exact GBM steps, with its SE, as a report file: an
// accuracy table, not a benchmark. The same contract, rows, references, expectations and
// judgement as tools/pricer_bias (which prints the development table in docs/NOTES.md), with one
// difference on purpose: value and delta come from the production pricer and its tape,
// ad::PriceWithGradient (the value is Price()'s, bit for bit; the delta is the tape's pathwise
// delta), not from the test-side forward-mode type, so a published figure rests on the code a
// reader runs.
//
//   aadp_barrier_bias_report [run flags] [--paths <N>] [--seed <s>] [--threads <n>]
//                            [--references <file>] [--require-holds]
//
// The run flags are results/run_header.hpp's: --source-root=, --reportable, --pin-cpu= and
// --meant-idle-cpus=. Everything goes to stdout as one raw results file, for
// scripts/run_bench.sh to stamp.
//
// One contract, BGK's down-and-out call (S0 = K = 100, H = 95, sigma 0.3, r 0.1, q 0, T 0.2, 50
// dates), each treatment judged against the reference for the contract it prices
// (references/oracle_values.csv). Expectations, each judged by |bias| against t SE with t the
// Bonferroni critical value over the expectation rows (alpha_F 0.01, B 64):
//   unbiased   bridge and sampled crossing values against the continuous value, one-step and
//              hard values against the discrete value, the bridge and one-step deltas against
//              theirs, and the hard delta against the naive limit of tools/quadrature
//   biased     the bridge priced on the continuous contract against the discrete value, and the
//              hard delta against the true discrete delta
//   measured   the sampled crossing's delta, the bridge-on-discrete delta, and smoothing at
//              widths 0.005, 0.01 and 0.02 of S0, value and delta: nothing asserted
// The verdict is a cell, and the exit is 0 whatever it says, unless --require-holds (for the
// smoke test) makes a failed expectation exit 1 after the file is written; 2 is a usage error or
// a missing reference, and the run flags' refusals keep their own codes.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ad/gradient.hpp"
#include "oracle/references.hpp"
#include "oracle/tolerance.hpp"
#include "pricer/contract.hpp"
#include "pricer/pricer.hpp"
#include "pricer/runner.hpp"
#include "results/report.hpp"
#include "results/report_run.hpp"
#include "results/run_header.hpp"

namespace aadp::pricer {
namespace {

using results::CellKind;
using results::integer_cell;
using results::real_cell;
using results::ReportTable;

enum class Expect : std::uint8_t { kUnbiased, kBiased, kMeasured };

constexpr int kExitUsage = 2;

struct Options {
  std::uint64_t paths = std::uint64_t{1} << 22;
  // A development seed, never 1729 or 271828; a registered run names its own.
  std::uint64_t seed = 20261130;
  std::uint32_t threads = 2;
  std::string references = "references/oracle_values.csv";
  bool require_holds = false;
};

constexpr std::uint32_t kBatches = 64;
constexpr std::uint32_t kDates = 50;
constexpr double kLevel = 95.0;
constexpr Market<double> kMarket{.spot = 100.0, .sigma = 0.3, .r = 0.1, .q = 0.0, .maturity = 0.2};

struct Leg {
  const char* reference_id;
  Expect expect;
};

struct Row {
  std::string key;
  std::string against;
  Contract contract;
  Leg value;
  Leg delta;
};

Contract DownOut(Monitoring monitoring, Treatment treatment, double width = 0.0) {
  Contract c;
  c.product = Product::kBarrier;
  c.type = OptionType::kCall;
  c.strike = 100.0;
  c.steps = kDates;
  c.barrier = {.direction = Direction::kDown,
               .knock = Knock::kOut,
               .monitoring = monitoring,
               .treatment = treatment,
               .level = kLevel,
               .smoothing_width = width};
  return c;
}

Row MakeRow(std::string key, std::string against, const Contract& contract, const char* value_id,
            Expect value_expect, const char* delta_id, Expect delta_expect) {
  return {.key = std::move(key),
          .against = std::move(against),
          .contract = contract,
          .value = {.reference_id = value_id, .expect = value_expect},
          .delta = {.reference_id = delta_id, .expect = delta_expect}};
}

// tools/pricer_bias's rows, in its order.
std::vector<Row> Rows() {
  using enum Monitoring;
  using enum Treatment;
  using enum Expect;
  std::vector<Row> rows = {
      MakeRow("bridge", "continuous", DownOut(kContinuous, kBridge), "O7", kUnbiased, "CB095.delta",
              kUnbiased),
      MakeRow("sampled-crossing-hard", "continuous", DownOut(kContinuous, kHard), "O7", kUnbiased,
              "CB095.delta", kMeasured),
      MakeRow("one-step-survival", "discrete", DownOut(kDiscrete, kOneStep), "O5", kUnbiased, "O6",
              kUnbiased),
      MakeRow("hard-indicator", "discrete", DownOut(kDiscrete, kHard), "O5", kUnbiased, "O6",
              kBiased),
      MakeRow("hard-indicator-naive-delta-limit", "discrete", DownOut(kDiscrete, kHard), "O5",
              kMeasured, "DB095.naive", kUnbiased),
      // Priced as the continuous contract, judged against the discrete one: the refused misuse.
      MakeRow("bridge-on-the-discrete-contract", "discrete", DownOut(kContinuous, kBridge), "O5",
              kBiased, "O6", kMeasured),
  };
  for (const double width : {0.005, 0.01, 0.02}) {
    std::array<char, 64> name{};
    std::snprintf(name.data(), name.size(), "smoothed-width-%.3f-S0", width);
    rows.push_back(MakeRow(name.data(), "discrete", DownOut(kDiscrete, kSmoothed, width), "O5",
                           kMeasured, "O6", kMeasured));
  }
  return rows;
}

std::size_t ExpectationCount(const std::vector<Row>& rows) {
  std::size_t count = 0;
  for (const Row& row : rows) {
    count += row.value.expect != Expect::kMeasured ? 1 : 0;
    count += row.delta.expect != Expect::kMeasured ? 1 : 0;
  }
  return count;
}

const char* ExpectName(Expect e) {
  switch (e) {
    case Expect::kUnbiased:
      return "unbiased";
    case Expect::kBiased:
      return "biased";
    case Expect::kMeasured:
      return "measured";
  }
  return "";
}

// True when the leg meets its expectation.
bool Judge(const Estimate& s, double reference, Expect expect, double critical) {
  const bool within = std::fabs(s.mean - reference) <= critical * s.standard_error;
  switch (expect) {
    case Expect::kUnbiased:
      return within;
    case Expect::kBiased:
      return !within;
    case Expect::kMeasured:
      return true;
  }
  return false;
}

bool ParseUnsigned(std::string_view text, std::uint64_t& out) {
  if (text.empty() || text.size() > 19) return false;
  std::uint64_t value = 0;
  for (const char ch : text) {
    if (ch < '0' || ch > '9') return false;
    value = (value * 10) + static_cast<std::uint64_t>(ch - '0');
  }
  out = value;
  return true;
}

int Usage(const char* message) {
  std::fprintf(stderr,
               "aadp_barrier_bias_report: %s\nusage: aadp_barrier_bias_report [run flags] "
               "[--paths <N>] [--seed <s>] [--threads <n>] [--references <file>] "
               "[--require-holds]\n",
               message);
  return kExitUsage;
}

// The exit code of a usage error, or 0 when the options are good.
int Parse(std::vector<std::string> args, Options& options) {
  if (const auto at = std::ranges::find(args, "--require-holds"); at != args.end()) {
    options.require_holds = true;
    args.erase(at);
  }
  for (std::size_t i = 0; i < args.size(); i += 2) {
    if (i + 1 >= args.size()) return Usage("an option has no value");
    std::uint64_t number = 0;
    if (args[i] == "--references") {
      options.references = args[i + 1];
    } else if (!ParseUnsigned(args[i + 1], number)) {
      return Usage("not a whole number");
    } else if (args[i] == "--paths") {
      options.paths = number;
    } else if (args[i] == "--seed") {
      options.seed = number;
    } else if (args[i] == "--threads") {
      if (number > kMaxThreads) return Usage("too many threads");
      options.threads = static_cast<std::uint32_t>(number);
    } else {
      return Usage("unknown option");
    }
  }
  if (options.seed == 1729) return Usage("1729 is reserved for the oracle runs");
  if (ValidateRun({.seed = options.seed,
                   .paths = options.paths,
                   .batches = kBatches,
                   .threads = options.threads}) != RunError::kNone) {
    return Usage("paths must be a positive multiple of 64, threads 1 to 256");
  }
  return 0;
}

struct LegResult {
  Estimate estimate;
  double reference = 0.0;
  bool ok = false;
};

void AddLegColumns(ReportTable& table, std::string_view leg) {
  const std::string l(leg);
  table.columns.push_back({.name = l, .kind = CellKind::kReal, .unit = "none"});
  table.columns.push_back({.name = l + "_se", .kind = CellKind::kReal, .unit = "none"});
  table.columns.push_back({.name = l + "_reference_id", .kind = CellKind::kText, .unit = "none"});
  table.columns.push_back({.name = l + "_reference", .kind = CellKind::kReal, .unit = "none"});
  table.columns.push_back({.name = l + "_bias", .kind = CellKind::kReal, .unit = "none"});
  table.columns.push_back({.name = l + "_bias_over_se", .kind = CellKind::kReal, .unit = "none"});
  table.columns.push_back({.name = l + "_expected", .kind = CellKind::kText, .unit = "none"});
  table.columns.push_back({.name = l + "_ok", .kind = CellKind::kText, .unit = "none"});
}

void AddLegCells(std::vector<std::string>& cells, const LegResult& r, const Leg& leg) {
  const double bias = r.estimate.mean - r.reference;
  cells.push_back(real_cell(r.estimate.mean));
  cells.push_back(real_cell(r.estimate.standard_error));
  cells.emplace_back(leg.reference_id);
  cells.push_back(real_cell(r.reference));
  cells.push_back(real_cell(bias));
  cells.push_back(real_cell(bias / r.estimate.standard_error));
  cells.emplace_back(ExpectName(leg.expect));
  cells.emplace_back(r.ok ? "yes" : "no");
}

// One row's cells, value and delta by the tape, each leg judged; adds its failed expectations to
// `failed`. Nothing when the pricer refuses the contract.
std::optional<std::vector<std::string>> RowCells(const Row& row, const ReferenceTable& references,
                                                 const RunConfig& config, double critical,
                                                 std::size_t& failed) {
  const auto estimate = ad::PriceWithGradient(row.contract, kMarket, config);
  if (!estimate) {
    std::fprintf(stderr, "aadp_barrier_bias_report: the pricer refused row %s\n", row.key.c_str());
    return std::nullopt;
  }
  std::vector<std::string> cells = {row.against};
  const std::array<std::pair<const Estimate*, const Leg*>, 2> legs = {
      {{&estimate->value, &row.value}, {&estimate->Of(ad::Greek::kDelta), &row.delta}}};
  for (const auto& [e, leg] : legs) {
    LegResult r{.estimate = *e, .reference = references.Find(leg->reference_id)->value};
    r.ok = Judge(r.estimate, r.reference, leg->expect, critical);
    failed += r.ok ? 0 : 1;
    if (!r.ok) {
      std::fprintf(stderr, "aadp_barrier_bias_report: expectation failed: %s, %s\n",
                   row.key.c_str(), leg == &row.value ? "value" : "delta");
    }
    AddLegCells(cells, r, *leg);
  }
  return cells;
}

int Main(int argc, char* const* argv) {
  results::RunOptions run;
  auto rest = results::take_run_flags(argc, argv, run);
  if (!rest) {
    std::fprintf(stderr, "aadp_barrier_bias_report: %s\n", rest.error().c_str());
    return results::kRunExitUsage;
  }
  Options options;
  if (const int usage = Parse(*rest, options); usage != 0) return usage;

  std::ifstream in(options.references);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const auto references = DecodeReferences(text);
  if (!in || !references) return Usage("cannot read the references");
  const std::vector<Row> rows = Rows();
  for (const Row& row : rows) {
    if (references->Find(row.value.reference_id) == nullptr ||
        references->Find(row.delta.reference_id) == nullptr) {
      return Usage("a reference id is missing");
    }
  }

  auto session = results::ReportRun::begin(run);
  if (!session) {
    std::fprintf(stderr, "aadp_barrier_bias_report: %s\n", session.error().message.c_str());
    return session.error().exit_code;
  }

  const std::size_t expectations = ExpectationCount(rows);
  const double critical = CriticalValue(kFamilyWiseAlpha, expectations, kBatches);
  ReportTable table{.name = "barrier_bias",
                    .title =
                        "Bias of each barrier treatment under exact GBM steps, value and "
                        "pathwise delta by the production tape, against the oracle values",
                    .targets = {},
                    .timing = false,
                    .uses_chain = false,
                    .columns = {{.name = "against", .kind = CellKind::kText, .unit = "none"}},
                    .rows = {}};
  AddLegColumns(table, "value");
  AddLegColumns(table, "delta");
  const RunConfig config{.seed = options.seed,
                         .paths = options.paths,
                         .batches = kBatches,
                         .threads = options.threads};
  std::size_t failed = 0;
  for (const Row& row : rows) {
    auto cells = RowCells(row, *references, config, critical, failed);
    if (!cells) return results::kRunExitFailure;
    table.rows.push_back({.key = row.key, .cells = std::move(*cells)});
  }

  ReportTable verdict{
      .name = "barrier_bias_verdict",
      .title =
          "Verdict: every expectation of the bias table, judged by the absolute bias against t SE",
      .targets = {},
      .timing = false,
      .uses_chain = false,
      .columns = {{.name = "expectations", .kind = CellKind::kInteger, .unit = "count"},
                  {.name = "failed", .kind = CellKind::kInteger, .unit = "count"},
                  {.name = "critical_t", .kind = CellKind::kReal, .unit = "none"},
                  {.name = "alpha_f", .kind = CellKind::kReal, .unit = "none"},
                  {.name = "batches", .kind = CellKind::kInteger, .unit = "count"},
                  {.name = "verdict", .kind = CellKind::kText, .unit = "none"}},
      .rows = {{.key = "all",
                .cells = {integer_cell(static_cast<std::int64_t>(expectations)),
                          integer_cell(static_cast<std::int64_t>(failed)), real_cell(critical),
                          real_cell(kFamilyWiseAlpha), integer_cell(kBatches),
                          failed == 0 ? "every-expectation-holds" : "an-expectation-FAILED"}}}};

  const std::string described =
      "seed " + std::to_string(options.seed) + ", paths " + std::to_string(options.paths) +
      ", batches " + std::to_string(kBatches) + ", threads " + std::to_string(options.threads) +
      "; down-and-out call S0 100, K 100, H 95, sigma 0.3, r 0.1, q 0, T 0.2, " +
      std::to_string(kDates) + " dates; references " + options.references;
  const results::ReportShape shape{
      .run = {.claim = "result", .repetitions = 1, .batches_per_repetition = 1, .warmup = "none"},
      .header = {{.key = "barrier_bias_run", .value = described}}};
  const std::vector<ReportTable> tables = {table, verdict};
  auto out = session->finish(shape, tables, std::nullopt);
  if (!out) {
    std::fprintf(stderr, "aadp_barrier_bias_report: %s\n", out.error().message.c_str());
    return out.error().exit_code;
  }
  std::cout << *out;
  std::cout.flush();
  if (!std::cout) return results::kRunExitFailure;
  return options.require_holds && failed != 0 ? 1 : 0;
}

}  // namespace
}  // namespace aadp::pricer

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) {
  try {
    return aadp::pricer::Main(argc, argv);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "aadp_barrier_bias_report: %s\n", error.what());
    return aadp::results::kRunExitFailure;
  }
}
