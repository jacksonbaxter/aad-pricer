// The markdown results table. It and results/docs.hpp, which builds RESULTS.md and the README's
// headline from it, are the only way numbers reach the docs. One table per host, because a Mac
// number and a Linux number must never sit side by side.
#ifndef AADP_RESULTS_TABLE_HPP_
#define AADP_RESULTS_TABLE_HPP_

#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "results/json_lite.hpp"
#include "results/results_file.hpp"

namespace aadp::results {

struct TableOptions {
  // Admit files that are not reportable, under a banner that says the numbers are iteration only.
  // For looking at a run while working on it; such a table never goes in the README or RESULTS.md.
  bool iteration = false;
  // A `### <host>` line first. RESULTS.md puts the table under its own host heading.
  bool host_heading = true;
  // A paragraph under the heading of each AAD workload named here, in every file that has it.
  std::map<std::string, std::string, std::less<>> workload_notes;
  // The registration of each file equal to one given here, a Markdown link to its heading in
  // docs/REGISTERED-RUNS.md: one line under the line of the file's first report table, or one
  // item of the list that opens its AAD tables. Nothing else is said of it.
  std::vector<std::pair<ResultsFile, std::string>> registrations;
  // A mark after the benchmark name of each row named here, by file and benchmark name, such as
  // "(R5a)", and the words of the marks, under the benchmark table and before any AAD table.
  std::vector<std::pair<ResultsFile, std::map<std::string, std::string, std::less<>>>> row_marks;
  std::string benchmark_note;
  // Words after the benchmark name of each row named here, by file and benchmark name, after a
  // comma and before any mark: "simd-european.scalar, as built".
  std::vector<std::pair<ResultsFile, std::map<std::string, std::string, std::less<>>>> row_words;
};

using RowMarks =
    std::vector<std::pair<ResultsFile, std::map<std::string, std::string, std::less<>>>>;

// One table. Refuses files from more than one host, and any file that is not reportable unless
// options.iteration. Files with AAD sections get the AAD tables after it (results/aad_table.hpp),
// and report files their tables after those (render_report_tables), with no benchmark table if
// every file is a report file.
std::expected<std::string, std::string> render_host_table(std::span<const ResultsFile> files,
                                                          const TableOptions& options = {});

// The report sections of report files (results/report.hpp), each a table under `#### <title>`
// with its commit, claim, targets and units, then the option chain's attribution, once for each
// text the files carry, if a section is derived from the chain. Admits files as above.
std::expected<std::string, std::string> render_report_tables(std::span<const ResultsFile> files,
                                                             const TableOptions& options = {});

// One table per host, in host-label order.
std::expected<std::string, std::string> render_tables(std::span<const ResultsFile> files,
                                                      const TableOptions& options = {});

// Google Benchmark's mean real time of `name` in ns: its mean aggregate, or the run's own time
// when there is one run and no aggregate. Refuses an entry whose time_unit is not "ns", and
// several runs with no mean aggregate.
std::expected<std::string, std::string> benchmark_mean_time(const JsonValue& root,
                                                            std::string_view name);

// A timing row is unsteady when Google Benchmark's cv of its real time (the "cv" aggregate, a
// fraction of the mean) is at or above this. The line was set after the published rows were
// seen. It is a display rule: a mark withdraws no row and changes no verdict.
inline constexpr double kUnsteadyCv = 0.05;

// The cv aggregate of `name`'s real time, or none if the run wrote none (one repetition).
// Refuses a cv that is not a number, and two cv aggregates.
std::expected<std::optional<double>, std::string> benchmark_cv(const JsonValue& root,
                                                               std::string_view name);

// "unsteady, cv 13.8%" for a cv at or above kUnsteadyCv; empty for a steady row or none.
std::string unsteady_words(std::optional<double> cv);

}  // namespace aadp::results

#endif  // AADP_RESULTS_TABLE_HPP_
