// The readers behind RESULTS.md and the README's headline (results/docs.hpp). Properties, beyond
// not crashing: a measured run's counts agree with its rows, a verdicts row not counted names no
// headline row, a fault report's lines by verdict add up to its faults, splicing the same block or
// fault count twice changes nothing, and two texts differ exactly when a difference line is found.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "results/docs.hpp"

#define FUZZ_ASSERT(condition) \
  do {                         \
    if (!(condition)) {        \
      __builtin_trap();        \
    }                          \
  } while (false)

namespace r = aadp::results;

namespace {

// The input as results/stated.csv: every row has a target, a host and at least one quote, no
// quote is empty or holds the separator, and no two rows share a target, host and condition.
void check_stated(std::string_view text) {
  const auto stated = r::parse_stated(text);
  if (!stated) {
    return;
  }
  for (std::size_t i = 0; i < stated->size(); ++i) {
    const r::StatedRow& a = (*stated)[i];
    FUZZ_ASSERT(!a.target.empty() && !a.host.empty() && !a.quotes.empty());
    for (const std::string& quote : a.quotes) {
      FUZZ_ASSERT(!quote.empty() && !quote.contains(r::kQuoteSeparator));
    }
    for (std::size_t j = 0; j < i; ++j) {
      const r::StatedRow& b = (*stated)[j];
      FUZZ_ASSERT(a.target != b.target || a.host != b.host || a.condition != b.condition);
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view text(reinterpret_cast<const char*>(data), size);

  if (const auto run = r::parse_measured_run(text)) {
    FUZZ_ASSERT(!run->rows.empty() && run->passed <= run->rows.size());
  }
  if (const auto report = r::parse_fault_report(text)) {
    FUZZ_ASSERT(report->header.contains("host_label"));
    std::size_t lines = 0;
    for (const auto& [verdict, count] : report->verdicts) {
      lines += count;
    }
    FUZZ_ASSERT(lines == report->faults && report->run() + report->other_system() == lines);
  }
  // The input as faults/manifest.json: a count read from it is a sentence that says the total.
  if (const auto count = r::fault_count_sentence(text)) {
    FUZZ_ASSERT(count->starts_with("There are ") && !count->contains('\n'));
  }
  (void)r::target_heading(text, "AAD-1");

  // The input as results/verdicts.csv: every row has a target and a verdict, a row not counted
  // names no headline row, a split row carries both runs, and a waiting row no file and no run.
  if (const auto verdicts = r::parse_verdicts(text)) {
    for (const r::VerdictRow& row : *verdicts) {
      FUZZ_ASSERT(!row.target.empty() && !row.verdict.empty());
      const bool counted =
          row.verdict != "split" && row.verdict != "marked" && row.verdict != "waiting";
      FUZZ_ASSERT(counted || row.headline.empty());
      FUZZ_ASSERT(row.verdict != "split" || (!row.withdrawn.empty() && !row.rerun.empty()));
      FUZZ_ASSERT(row.verdict != "waiting" ||
                  (row.files.empty() && row.withdrawn.empty() && row.rerun.empty()));
    }
  }
  // The input as results/run_conditions.csv: every row has a host, a run and its conditions, its
  // span runs forward, and no two rows of one host overlap or share a name.
  if (const auto runs = r::parse_run_conditions(text)) {
    for (std::size_t i = 0; i < runs->size(); ++i) {
      const r::RunConditions& a = (*runs)[i];
      FUZZ_ASSERT(!a.host.empty() && !a.run.empty() && !a.conditions.empty() && a.from <= a.to);
      for (std::size_t j = 0; j < i; ++j) {
        const r::RunConditions& b = (*runs)[j];
        FUZZ_ASSERT(a.host != b.host || (a.run != b.run && (a.to < b.from || b.to < a.from)));
      }
    }
  }
  check_stated(text);
  // The input as BENCHMARKS.md: every "Measured" line has a target and a line number in it, and
  // a line not counted, or waiting, states no verdict word as a verdict.
  for (const r::MeasuredLine& line : r::measured_lines(text)) {
    FUZZ_ASSERT(!line.target.empty() && line.line >= 1);
    FUZZ_ASSERT(!line.not_counted || (!line.met && !line.missed));
    FUZZ_ASSERT(!line.waiting || (!line.met && !line.missed && !line.not_counted));
  }

  // The input as a README. A block with no marker in it splices the same way twice; the input
  // itself as the block may hold markers, so only its length is checked.
  constexpr std::string_view kBlock = "| a | b |\n";
  if (const auto once = r::splice_headline(text, kBlock)) {
    const auto twice = r::splice_headline(*once, kBlock);
    FUZZ_ASSERT(twice.has_value() && *twice == *once);
  }
  const auto self = r::splice_headline(text, text);
  FUZZ_ASSERT(!self || self->size() >= text.size());
  constexpr std::string_view kSentence = "There are 2 faults.";
  if (const auto once = r::splice_fault_count(text, kSentence)) {
    const auto twice = r::splice_fault_count(*once, kSentence);
    FUZZ_ASSERT(twice.has_value() && *twice == *once);
  }
  const std::string copy = std::string(text) + "x";
  FUZZ_ASSERT(r::first_difference_line(text, text) == 0);
  FUZZ_ASSERT(r::first_difference_line(text, copy) != 0);

  // The input as the spec, as BENCHMARKS.md and as every run it names, with no results files.
  if (const auto spec = r::parse_headline_spec(text)) {
    r::DocsInputs inputs;
    inputs.spec = std::string(text);
    inputs.verdicts = std::string(text);
    inputs.benchmarks = std::string(text);
    inputs.faults_manifest = R"({"faults": [{"kind": "oracle"}]})";
    for (const r::HeadlineRow& row : spec->measured_runs) {
      inputs.measured_runs[row.source] = std::string(text);
    }
    const auto docs = r::render_docs(inputs);
    FUZZ_ASSERT(!docs || docs->results_md.starts_with("<!-- Generated by"));
  }
  return 0;
}
