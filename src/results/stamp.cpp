#include "results/stamp.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "results/json_lite.hpp"
#include "results/measure_line.hpp"
#include "results/privacy.hpp"
#include "results/report.hpp"
#include "results/results_file.hpp"

namespace aadp::results {
namespace {

constexpr std::array<std::string_view, 2> kDroppedJsonKeys = {"host_name", "executable"};
constexpr std::string_view kAbsent = "absent";

std::unexpected<StampRefusal> refuse(StampError error, std::string detail) {
  return std::unexpected(StampRefusal{.error = error, .detail = std::move(detail)});
}

std::string short_lower(std::string_view name) {
  std::string out(name.substr(0, name.find('.')));
  std::ranges::transform(out, out.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::expected<void, StampRefusal> check_measure_lines(const MeasureScan& scan) {
  if (!scan.malformed.empty()) {
    return refuse(StampError::kBadMeasureLine, scan.malformed.front());
  }
  if (scan.starts.empty()) {
    return refuse(StampError::kNoStartLine, "no measure.sh start line in the capture");
  }
  if (scan.ends.empty()) {
    return refuse(StampError::kNoEndLine, "no measure.sh end line in the capture");
  }
  if (scan.starts.size() > 1 || scan.ends.size() > 1) {
    return refuse(StampError::kRepeatedLine, "more than one start or end line in the capture");
  }
  return {};
}

std::expected<void, StampRefusal> check_host(const ResultsFile& run, const MeasureLine& start,
                                             const StampRequest& request) {
  const std::string_view label = run.required("host_label");
  if (label == "other") {
    return refuse(StampError::kOtherHost, "host other is never reportable");
  }
  if (label != request.current_host_label) {
    return refuse(StampError::kWrongHost, "file is from " + std::string(label) + ", stamping on " +
                                              request.current_host_label);
  }
  if (!start.host) {
    return refuse(StampError::kWrongHost, "start line has no host");
  }
  // Short forms, because hostname -s and gethostname differ on macOS. Neither value goes into
  // the message.
  if (short_lower(*start.host) != short_lower(request.current_hostname)) {
    return refuse(StampError::kWrongHost, "start line names another machine");
  }
  return {};
}

std::expected<void, StampRefusal> check_build(const ResultsFile& run, const MeasureLine& start,
                                              const MeasureLine& end) {
  const std::string_view tree = run.required("tree_state");
  if (tree != "clean" && tree != "exported") {
    return refuse(StampError::kDirtyTree, "working tree is " + std::string(tree));
  }
  if (!is_commit_hash(run.required("commit"))) {
    return refuse(StampError::kNoCommit, "no commit recorded");
  }
  if (run.required("build_type") != "Release") {
    return refuse(StampError::kNotRelease,
                  "build type is " + std::string(run.required("build_type")));
  }
  const std::string_view at = run.required("run_started_at");
  if (at < std::string_view(start.at) || at > std::string_view(end.at)) {
    return refuse(StampError::kStaleCapture, "the binary did not run between the two lines");
  }
  if (run.required("process_nice") != "0") {
    return refuse(StampError::kNiced, "ran at nice " + std::string(run.required("process_nice")));
  }
  return {};
}

// The list before " (not enforced)". Absent, "none" or malformed gives no list.
std::optional<std::vector<int>> meant_idle_cpus(const ResultsFile& run) {
  std::string_view text = run.value(kMeantIdleCpusKey).value_or(std::string_view{});
  if (!text.ends_with(kNotEnforced)) {
    return std::nullopt;
  }
  text.remove_suffix(kNotEnforced.size());
  auto cpus = expand_cpu_list(text);
  if (!cpus) {
    return std::nullopt;
  }
  return std::move(*cpus);
}

// A linux-zen1 run names the CPUs it leaves idle (cpu5, the SMT sibling of cpu4), and pins none
// of them.
std::expected<void, StampRefusal> check_idle(const ResultsFile& run, std::span<const int> pinned) {
  const auto idle = meant_idle_cpus(run);
  if (!idle) {
    return refuse(StampError::kNoIdleCpu, "linux-zen1 run does not name the CPUs it leaves idle");
  }
  for (const int cpu : *idle) {
    if (std::ranges::find(pinned, cpu) != pinned.end()) {
      return refuse(StampError::kIdleCpuPinned,
                    "CPU " + std::to_string(cpu) + " is meant to be idle but is pinned");
    }
  }
  return {};
}

// The most threads the run says it ran: N of a section line "threads N", or of the words
// "threads N" in a header value (a report's run line, "threads 2;"). Zero when it says none.
std::size_t recorded_threads(const ResultsFile& run) {
  std::size_t most = 0;
  const auto scan = [&most](std::string_view text) {
    std::string_view previous;
    while (!text.empty()) {
      const std::size_t end = text.find_first_of(" \n");
      std::string_view word = text.substr(0, end);
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
      while (word.ends_with(';') || word.ends_with(',')) {
        word.remove_suffix(1);
      }
      if (previous == "threads" && !word.empty() && word.size() < 4 &&
          std::ranges::all_of(word, [](char c) { return c >= '0' && c <= '9'; })) {
        most = std::max(most, static_cast<std::size_t>(std::stoul(std::string(word))));
      }
      previous = word;
    }
  };
  for (const HeaderField& field : run.header) {
    scan(field.value);
  }
  for (const ResultsSection& section : run.sections) {
    scan(section.body);
  }
  return most;
}

// Every CPU of the mask the process read back must be one measure.sh reported its governor and
// frequency on. A two-CPU pin is checked CPU by CPU, and only a run that says it ran as many
// threads may have one: one thread on two CPUs can move between them. A linux-zen1 run must
// name its idle CPUs when `idle_named` is required; otherwise the rule is held where it names them.
enum class IdleNamed : std::uint8_t { kRequired, kIfNamed };

std::expected<void, StampRefusal> check_pinning(const ResultsFile& run, const MeasureLine& start,
                                                IdleNamed idle_named) {
  const std::string_view pinning = run.required("pinning_state");
  const bool zen1 = run.required("host_label") == "linux-zen1";
  if (zen1 && pinning != "pinned") {
    return refuse(StampError::kNotPinned, "linux-zen1 run is not pinned");
  }
  if (pinning != "pinned") {
    return {};
  }
  const auto pinned = expand_cpu_list(run.required("pinned_cpus"));
  if (!pinned) {
    return refuse(StampError::kPinMismatch,
                  "pinned_cpus " + std::string(run.required("pinned_cpus")) + " is not a CPU list");
  }
  if (pinned->size() > kMaxPinnedCpus) {
    return refuse(StampError::kPinTooWide, "pinned to " + std::to_string(pinned->size()) +
                                               " CPUs, at most " + std::to_string(kMaxPinnedCpus));
  }
  const bool named = run.value(kMeantIdleCpusKey).has_value();
  if (zen1 && (named || idle_named == IdleNamed::kRequired)) {
    if (auto idle = check_idle(run, *pinned); !idle) {
      return idle;
    }
  }
  if (const std::size_t threads = recorded_threads(run);
      pinned->size() > threads && pinned->size() > 1) {
    return refuse(StampError::kPinTooWide, "pinned to " + std::to_string(pinned->size()) +
                                               " CPUs, and the run records at most " +
                                               std::to_string(threads) +
                                               (threads == 1 ? " thread" : " threads"));
  }
  if (!start.cpus) {
    return {};
  }
  const auto cpus = expand_cpu_list(*start.cpus);
  if (!cpus) {
    return refuse(StampError::kBadMeasureLine, cpus.error());
  }
  for (const int cpu : *pinned) {
    if (std::ranges::find(*cpus, cpu) == cpus->end()) {
      return refuse(StampError::kPinMismatch, "pinned CPU " + std::to_string(cpu) +
                                                  " is not in the measure.sh CPU list " +
                                                  *start.cpus);
    }
  }
  return {};
}

}  // namespace

std::expected<void, StampRefusal> check_stamped_rules(const ResultsFile& file) {
  const auto start = parse_measure_line(file.required("measure_start"));
  const auto end = parse_measure_line(file.required("measure_end"));
  if (!start || !end) {
    return refuse(StampError::kBadMeasureLine, "a measure line of the stamped file is malformed");
  }
  if (auto build = check_build(file, *start, *end); !build) {
    return build;
  }
  return check_pinning(file, *start, IdleNamed::kIfNamed);
}

namespace {

// The checks that only a reportable run has to pass. The start and end lines are returned to
// the caller through the scan.
std::expected<void, StampRefusal> check_reportable(const ResultsFile& run, const MeasureScan& scan,
                                                   const StampRequest& request) {
  if (auto lines = check_measure_lines(scan); !lines) {
    return lines;
  }
  const MeasureLine& start = scan.starts.front();
  const MeasureLine& end = scan.ends.front();
  if (end.exit_status != 0) {
    return refuse(StampError::kNonZeroExit,
                  "end line has exit=" + std::to_string(end.exit_status.value_or(-1)));
  }
  if (auto host = check_host(run, start, request); !host) {
    return host;
  }
  if (auto build = check_build(run, start, end); !build) {
    return build;
  }
  return check_pinning(run, start, IdleNamed::kRequired);
}

std::optional<std::string> clean_benchmark_json(std::string_view body, std::string& error) {
  auto json = parse_json(body);
  if (!json) {
    error = json.error();
    return std::nullopt;
  }
  drop_json_keys(*json, kDroppedJsonKeys);
  return write_json(*json);
}

}  // namespace

namespace {

std::expected<void, StampRefusal> check_raw_run(const ResultsFile& run) {
  for (const std::string_view key : kStampHeaderKeys) {
    if (run.value(key)) {
      return refuse(StampError::kMalformedRun, "raw output already has " + std::string(key));
    }
  }
  for (const auto keys : {std::span<const std::string_view>(kRunHeaderKeys),
                          std::span<const std::string_view>(kPerfHeaderKeys)}) {
    const auto missing = missing_keys(run, keys);
    if (!missing.empty()) {
      return refuse(StampError::kIncompleteHeader,
                    "header is missing " + std::string(missing.front()));
    }
  }
  const auto kind = file_kind(run);
  if (!kind) {
    return refuse(StampError::kFileKind, kind.error().detail);
  }
  if (*kind == FileKind::kReport) {
    if (auto report = read_report(run); !report) {
      return refuse(report.error().problem == ReportProblem::kNoAttribution
                        ? StampError::kNoAttribution
                        : StampError::kMalformedReport,
                    report.error().detail);
    }
  }
  return {};
}

std::expected<ResultsFile, StampRefusal> build_stamped(const ResultsFile& run,
                                                       const MeasureScan& scan,
                                                       const StampRequest& request) {
  ResultsFile out;
  out.header.push_back({.key = "claim", .value = std::string(run.required("claim"))});
  out.header.push_back({.key = "reportable", .value = request.reportable ? "yes" : "no"});
  out.header.push_back({.key = "reportable_reason",
                        .value = request.reportable ? "none" : request.not_reportable_reason});
  for (const HeaderField& field : run.header) {
    if (field.key != "claim") {
      out.header.push_back(field);
    }
  }
  out.header.push_back({.key = "measure_start",
                        .value = scan.starts.empty()
                                     ? std::string(kAbsent)
                                     : sanitized_measure_line(scan.starts.front())});
  out.header.push_back({.key = "measure_end",
                        .value = scan.ends.empty() ? std::string(kAbsent)
                                                   : sanitized_measure_line(scan.ends.back())});

  for (const ResultsSection& section : run.sections) {
    if (section.name != kBenchmarkSection) {
      out.sections.push_back(section);
      continue;
    }
    std::string error;
    auto json = clean_benchmark_json(section.body, error);
    if (!json) {
      return refuse(StampError::kMalformedRun, "benchmark JSON: " + error);
    }
    out.sections.push_back({.name = section.name, .body = std::move(*json)});
  }
  return out;
}

std::expected<void, StampRefusal> check_private_text(const std::string& text,
                                                     const MeasureScan& scan,
                                                     const StampRequest& request) {
  PrivacyConfig privacy = request.privacy;
  privacy.hostnames.push_back(request.current_hostname);
  for (const MeasureLine& start : scan.starts) {
    if (start.host) {
      privacy.hostnames.push_back(*start.host);
    }
  }
  const auto hits = scan_private_text(text, privacy);
  if (hits.empty()) {
    return {};
  }
  std::string detail = "refusing to write:";
  for (const PrivacyHit& hit : hits) {
    detail += " line " + std::to_string(hit.line) + " has a " + std::string(hit.kind) + ";";
  }
  return refuse(StampError::kPrivateData, std::move(detail));
}

}  // namespace

std::expected<std::string, StampRefusal> stamp_results(const StampRequest& request) {
  auto run = parse_results_file(request.raw_output);
  if (!run) {
    return refuse(StampError::kMalformedRun, run.error());
  }
  if (auto raw = check_raw_run(*run); !raw) {
    return std::unexpected(raw.error());
  }

  const MeasureScan scan = scan_measure_stderr(request.captured_stderr);
  if (request.reportable) {
    if (auto checked = check_reportable(*run, scan, request); !checked) {
      return std::unexpected(checked.error());
    }
  } else if (request.not_reportable_reason.empty()) {
    return refuse(StampError::kNoReason, "not reportable, and no reason given");
  }

  auto out = build_stamped(*run, scan, request);
  if (!out) {
    return std::unexpected(out.error());
  }
  if (request.reportable) {
    if (auto valid = validate_stamped(*out); !valid) {
      return refuse(StampError::kMalformedRun, valid.error());
    }
  }
  auto text = write_results_file(*out);
  if (!text) {
    return refuse(StampError::kMalformedRun, text.error());
  }
  if (auto clean = check_private_text(*text, scan, request); !clean) {
    return std::unexpected(clean.error());
  }
  return std::move(*text);
}

}  // namespace aadp::results
