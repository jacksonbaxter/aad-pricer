// The AAD tables (results/aad_table.hpp) and the iteration mode of the results table.
#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "results/results_file.hpp"
#include "results/table.hpp"

namespace aadp::results {
namespace {

constexpr std::string_view kSection =
    "workload w\ntargets AAD-4\ndescription an Asian\ndifferences none\nkind pricer\n"
    "paths 1000\nbatches 50\nthreads 1\nseed 20261104\nsteps 12\ninputs 5\n"
    "tape_statements_per_path 63\ntape_bytes_per_path 1239\nnonzero_payoff_fraction 0.5\n"
    "valid yes\n"
    "check value-bits pass 0\ncheck central-vs-tape pass 0.25\n"
    "peak_rss price 2097152\npeak_rss tape 4194304\n"
    "variant price w.price\nvariant tape w.tape\nvariant tape-record w.tape-record\n"
    "variant bump-central w.bump-central\n"
    "estimate price value 5.5 0.25\n"
    "estimate tape delta 0.5 0.01\n"
    "estimate bump-central delta 0.5 0.01\n"
    "step central delta 0.0001 0.001 1e-05 0.002\n";

using Times = std::vector<std::pair<std::string_view, std::string_view>>;

// The benchmark JSON of the section's variants, the extra means given, and a cv aggregate
// for each row of `cvs`.
std::string benchmark_json(const Times& extra = {}, const Times& cvs = {}) {
  std::string entries = R"({"run_name": "harness_selftest/manual_time", "aggregate_name": "mean", )"
                        R"("time_unit": "ns", "real_time": 4100.5})";
  Times times = {
      {"w.price", "1e6"}, {"w.tape", "4e6"}, {"w.tape-record", "3e6"}, {"w.bump-central", "11e6"}};
  times.insert(times.end(), extra.begin(), extra.end());
  for (const auto& [name, ns] : times) {
    entries += R"(, {"run_name": ")" + std::string(name) +
               R"(/iterations:1/repeats:3/manual_time", "aggregate_name": "mean", )"
               R"("time_unit": "ns", "real_time": )" +
               std::string(ns) + "}";
  }
  for (const auto& [name, cv] : cvs) {
    entries += R"(, {"run_name": ")" + std::string(name) +
               R"(/iterations:1/repeats:3/manual_time", "aggregate_name": "cv", )"
               R"("time_unit": "ns", "real_time": )" +
               std::string(cv) + "}";
  }
  return "{\n  \"context\": {\"date\": \"2026-01-02T03:04:06+00:00\"},\n  \"benchmarks\": [" +
         entries + "]\n}\n";
}

ResultsFile aad_file(std::string_view section, bool reportable = true, bool through_measure = true,
                     const Times& extra = {}, const Times& cvs = {}) {
  ResultsFile raw = testing::raw_file();
  testing::set_field(raw, "claim", "result");
  for (ResultsSection& s : raw.sections) {
    if (s.name == kBenchmarkSection) s.body = benchmark_json(extra, cvs);
  }
  raw.sections.push_back({.name = "aad_w", .body = std::string(section)});
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  if (!through_measure) test_case.captured.clear();
  test_case.request.reportable = reportable;
  test_case.request.not_reportable_reason = reportable ? "" : "iteration run";
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return *parse_results_file(*stamped);
}

TEST(AadTable, RendersEachVariantAgainstTheScalarPrimal) {
  const std::vector<ResultsFile> files = {aad_file(kSection)};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  // time 4 ms, 1000 paths in 4 ms, 4 times the primal, the SIMD slot, 4 MiB, twice the primal's.
  EXPECT_NE(table->find("| tape | 4 | 2.5e+05 | 4 | no lane primal | 4.0 | 2.00 | 1239 |"),
            std::string::npos)
      << *table;
  EXPECT_NE(table->find("reverse sweep (tape - tape-record) 1 ms, 1 x primal"), std::string::npos);
  EXPECT_NE(table->find("| price | 1 | 1e+06 | 1 |"), std::string::npos);
  EXPECT_NE(table->find("11 pricings expected (2N + 1)"), std::string::npos);
  EXPECT_NE(table->find("nonzero-payoff fraction 0.5"), std::string::npos);
  EXPECT_EQ(table->find("ITERATION ONLY"), std::string::npos);
}

// The lane primal at 0.5 ms is the fastest, so the tape's 4 ms is 8 times it; the vector tape's
// row carries its own bytes per path, the ceiling and the fallback count.
TEST(AadTable, RendersTheLaneVariantsAgainstTheFastestPrimal) {
  std::string section(kSection);
  section +=
      "lane_count 4\nlane_target AVX2\nlane_ceiling 4 double lanes on AVX2; Zen 1: 128-bit FP "
      "datapath\nlane_tape_bytes_per_path 950.5\nlane_fallback_groups 0\nlane_fallback_paths 0\n"
      "variant price-lanes w.price-lanes\nvariant tape-lanes w.tape-lanes\n";
  const std::vector<ResultsFile> files = {
      aad_file(section, true, true, {{"w.price-lanes", "5e5"}, {"w.tape-lanes", "2e6"}})};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_NE(table->find("| tape | 4 | 2.5e+05 | 4 | 8 | 4.0 | 2.00 | 1239 |"), std::string::npos)
      << *table;
  EXPECT_NE(table->find("| price-lanes | 0.5 | 2e+06 | 0.5 | 1 |"), std::string::npos);
  EXPECT_NE(table->find("price / price-lanes 2 x, lane ceiling: 4 double lanes on AVX2; Zen 1: "
                        "128-bit FP datapath"),
            std::string::npos);
  EXPECT_NE(table->find("| tape-lanes | 2 | 5e+05 | 2 | 4 | absent | absent | 950.5 |"),
            std::string::npos);
  EXPECT_NE(table->find("tape / tape-lanes 2 x, lane ceiling: 4 double lanes on AVX2; Zen 1: "
                        "128-bit FP datapath; fallbacks to the scalar tape: 0 groups, 0 paths"),
            std::string::npos);
}

// The section with the second-order variants on the conditional kernels, at 2, 6, 12 and 18 ms.
std::string second_order_section() {
  return std::string(kSection) +
         "variant cond-price w.cond-price\nvariant cond-tape w.cond-tape\n"
         "variant for-spot w.for-spot\nvariant for-spot-vol w.for-spot-vol\n";
}

const Times kSecondOrderTimes = {{"w.cond-price", "2e6"},
                                 {"w.cond-tape", "6e6"},
                                 {"w.for-spot", "12e6"},
                                 {"w.for-spot-vol", "18e6"}};

// The vector tape's note gives tape / tape-lanes: an unsteady tape's mark stands in it.
TEST(AadTable, TheVectorTapesNoteCarriesAnUnsteadyTapesMark) {
  std::string section(kSection);
  section +=
      "lane_count 4\nlane_target AVX2\nlane_ceiling 4 double lanes on AVX2\n"
      "lane_tape_bytes_per_path 950.5\nlane_fallback_groups 0\nlane_fallback_paths 0\n"
      "variant price-lanes w.price-lanes\nvariant tape-lanes w.tape-lanes\n";
  const std::vector<ResultsFile> files = {
      aad_file(section, true, true, {{"w.price-lanes", "5e5"}, {"w.tape-lanes", "2e6"}},
               {{"w.tape", "0.2"}})};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_NE(table->find("tape / tape-lanes 2 x, lane ceiling: 4 double lanes on AVX2; fallbacks "
                        "to the scalar tape: 0 groups, 0 paths (tape unsteady, cv 20.0%) |"),
            std::string::npos)
      << *table;
}

// cond-tape's note gives its multiple of cond-price: an unsteady cond-price's mark stands in it.
TEST(AadTable, TheConditionalTapesNoteCarriesAnUnsteadyConditionalPrimalsMark) {
  const std::vector<ResultsFile> files = {
      aad_file(second_order_section(), true, true, kSecondOrderTimes, {{"w.cond-price", "0.2"}})};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_NE(table->find("one reverse sweep per path, 3 x cond-price (cond-price unsteady, cv "
                        "20.0%) |"),
            std::string::npos)
      << *table;
}

// for-spot's and for-spot-vol's notes give their multiples of cond-tape and cond-price: the mark
// of each of the two that is unsteady stands in them.
TEST(AadTable, TheForwardOverReverseNotesCarryTheirBasesMarks) {
  const std::vector<ResultsFile> files = {
      aad_file(second_order_section(), true, true, kSecondOrderTimes,
               {{"w.cond-tape", "0.1"}, {"w.cond-price", "0.2"}})};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_NE(table->find("1 tangent lane, 2 x cond-tape, 6 x cond-price (cond-tape unsteady, cv "
                        "10.0%) (cond-price unsteady, cv 20.0%) |"),
            std::string::npos)
      << *table;
  EXPECT_NE(table->find("2 tangent lanes, 3 x cond-tape, 9 x cond-price (cond-tape unsteady, cv "
                        "10.0%) (cond-price unsteady, cv 20.0%) |"),
            std::string::npos)
      << *table;
}

TEST(AadTable, PutsTheStudyBiasAndRmseTimesTimeBesideEachGreek) {
  const std::vector<ResultsFile> files = {aad_file(kSection)};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  // (0.01^2 + 0.001^2) 0.011 s and 0.01^2 0.004 s.
  EXPECT_NE(
      table->find("| delta | bump-central | 0.5 | 0.01 | 0.001 | 1e-05 | 0.0001 | 1.11e-06 |"),
      std::string::npos)
      << *table;
  EXPECT_NE(table->find("| delta | tape | 0.5 | 0.01 | 0 (pathwise) | - | - | 4e-07 |"),
            std::string::npos);
}

TEST(AadTable, MarksAWorkloadWhoseCheckFailedInvalid) {
  std::string section(kSection);
  section.replace(section.find("check central-vs-tape pass"), 26, "check central-vs-tape fail");
  const std::vector<ResultsFile> files = {aad_file(section)};
  const auto table = render_host_table(files);
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_NE(table->find("##### w (AAD-4): INVALID"), std::string::npos) << *table;
  EXPECT_NE(table->find("central-vs-tape FAIL"), std::string::npos);
  EXPECT_NE(table->find("| tape | 4 | 2.5e+05 | INVALID | INVALID |"), std::string::npos);
}

TEST(AadTable, ASectionThatSaysInvalidIsInvalidWhateverItsChecksSay) {
  std::string section(kSection);
  section.replace(section.find("valid yes"), 9, "valid no");
  const std::vector<ResultsFile> files = {aad_file(section)};
  EXPECT_NE(render_host_table(files)->find(": INVALID"), std::string::npos);
}

TEST(AadTable, RefusesAVariantWithNoBenchmarkEntry) {
  std::string section(kSection);
  section += "variant hand w.hand\n";
  const std::vector<ResultsFile> files = {aad_file(section)};
  const auto table = render_host_table(files);
  ASSERT_FALSE(table.has_value());
  EXPECT_NE(table.error().find("no benchmark entry for w.hand"), std::string::npos);
}

TEST(AadTable, RefusesAMalformedLine) {
  std::string section(kSection);
  section += "estimate tape vega x 0.1\n";
  const std::vector<ResultsFile> files = {aad_file(section)};
  EXPECT_FALSE(render_host_table(files).has_value());
}

TEST(IterationTable, AdmitsAFileThatIsNotReportableUnderABanner) {
  const std::vector<ResultsFile> files = {aad_file(kSection, false, false)};
  EXPECT_FALSE(render_host_table(files).has_value());
  const auto table = render_host_table(files, {.iteration = true,
                                               .workload_notes = {},
                                               .registrations = {},
                                               .row_marks = {},
                                               .benchmark_note = {},
                                               .row_words = {}});
  ASSERT_TRUE(table.has_value()) << table.error();
  EXPECT_LT(table->find("**ITERATION ONLY: not results.** Not reportable: iteration run."),
            table->find("| benchmark |"))
      << *table;
  EXPECT_NE(table->find("#### AAD cost and accuracy (ITERATION ONLY: not results)"),
            std::string::npos);
  // No measure.sh, so no load.
  EXPECT_NE(table->find("| 90000 | absent | absent |"), std::string::npos);
}

TEST(IterationTable, AReportableFileRendersAsWithoutIt) {
  const std::vector<ResultsFile> files = {aad_file(kSection)};
  EXPECT_EQ(*render_host_table(files, {.iteration = true,
                                       .workload_notes = {},
                                       .registrations = {},
                                       .row_marks = {},
                                       .benchmark_note = {},
                                       .row_words = {}}),
            *render_host_table(files));
}

}  // namespace
}  // namespace aadp::results
