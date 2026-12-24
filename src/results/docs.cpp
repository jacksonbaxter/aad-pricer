#include "results/docs.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "results/aad_table.hpp"
#include "results/json_lite.hpp"
#include "results/report.hpp"
#include "results/results_file.hpp"
#include "results/stamp.hpp"
#include "results/table.hpp"
#include "results/writeup.hpp"

namespace aadp::results {
namespace {

constexpr double kNanosecondsPerSecond = 1e9;
constexpr std::size_t kShortCommit = 7;
constexpr std::size_t kSpecFields = 14;
constexpr int kMaxScreenRows = 12;
constexpr std::size_t kMeasuredFields = 6;
constexpr std::size_t kGroupDigits = 3;
constexpr double kGroupFrom = 1000.0;
constexpr double kGroupBelow = 1e15;
constexpr std::string_view kMeasuredRunKind = "measured_run";
constexpr std::string_view kOracleRunKind = "oracle_run";
constexpr std::string_view kReportCellKind = "report_cell";

std::vector<std::string_view> split(std::string_view text, char separator) {
  std::vector<std::string_view> out;
  while (true) {
    const std::size_t at = text.find(separator);
    out.push_back(text.substr(0, at));
    if (at == std::string_view::npos) {
      return out;
    }
    text.remove_prefix(at + 1);
  }
}

// The lines of a text, without a last empty one after its final newline.
std::vector<std::string_view> lines(std::string_view text) {
  std::vector<std::string_view> out = split(text, '\n');
  if (!out.empty() && out.back().empty()) {
    out.pop_back();
  }
  return out;
}

// strtod, not std::from_chars: libc++ keeps the double overload in a dylib that older macOS
// releases lack (src/data/decimal.hpp).
std::optional<double> parse_number(std::string_view text) {
  if (text.empty() || text.size() > 64) {
    return std::nullopt;
  }
  const std::string copy(text);
  char* end = nullptr;
  const double value = std::strtod(copy.c_str(), &end);
  if (end != copy.c_str() + copy.size() || !std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

std::optional<std::size_t> parse_count(std::string_view text) {
  std::size_t value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size() || text.empty()) {
    return std::nullopt;
  }
  return value;
}

std::string format(const char* spec, double x) {
  std::array<char, 64> buffer{};
  std::snprintf(buffer.data(), buffer.size(), spec, x);
  return buffer.data();
}

// Four significant figures, with thousands separated from 1,000 on: 61,450.
std::string grouped(double x) {
  if (!(x >= kGroupFrom) || !(x < kGroupBelow)) {
    return format("%.4g", x);
  }
  const auto rounded = parse_number(format("%.3e", x));
  std::string digits = format("%.0f", rounded.value_or(x));
  for (std::size_t end = digits.size(); end > kGroupDigits; end -= kGroupDigits) {
    digits.insert(end - kGroupDigits, ",");
  }
  return digits;
}

std::string cell(std::string_view text) {
  std::string out(text);
  std::ranges::replace(out, '|', '/');
  std::ranges::replace(out, '\n', ' ');
  return out;
}

std::string short_commit(std::string_view commit) {
  return std::string(commit.substr(0, kShortCommit));
}

bool is_plain_name(std::string_view text) {
  return !text.empty() && std::ranges::all_of(text, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
  });
}

// A path under references/ that cannot leave it.
bool is_reference_path(std::string_view path) {
  constexpr std::string_view kPrefix = "references/";
  return path.starts_with(kPrefix) && path.ends_with(".csv") && !path.contains("..") &&
         is_plain_name(path.substr(kPrefix.size()));
}

// --- results/headline.csv ---

bool is_workload_kind(std::string_view kind) {
  return kind == "multiple" || kind == "paths_per_second";
}

// A workload row's source: the workload, then optionally `@` and a build's simd_cmake_target.
// The build picks one preset's files where a host ran the workload under two (linux-zen1 runs
// the first-order workloads in its release and release-avx2 presets).
struct WorkloadSource {
  std::string_view workload;
  std::string_view build;  // empty: every build
};

WorkloadSource workload_source(std::string_view source) {
  const std::size_t at = source.find('@');
  if (at == std::string_view::npos) {
    return {.workload = source, .build = {}};
  }
  return {.workload = source.substr(0, at), .build = source.substr(at + 1)};
}

bool is_plain_source(const HeadlineRow& row) {
  if (!is_workload_kind(row.kind) || !row.source.contains('@')) {
    return is_plain_name(row.source);
  }
  const WorkloadSource source = workload_source(row.source);
  return is_plain_name(source.workload) && is_plain_name(source.build);
}

std::expected<void, std::string> check_headline_kind(const HeadlineRow& row,
                                                     std::string_view target,
                                                     std::string_view scale) {
  if (row.kind == kOracleRunKind) {
    if (!is_reference_path(row.source)) {
      return std::unexpected("an oracle run must name a CSV under references/");
    }
  } else if (row.target_text.empty()) {
    return std::unexpected("a BENCHMARKS.md target needs its target_text");
  }
  if (row.kind == "multiple" && split(row.detail, '/').size() != 2) {
    return std::unexpected("a multiple's detail is <variant>/<base>");
  }
  if (row.kind == "paths_per_second" && !is_plain_name(row.detail)) {
    return std::unexpected("paths_per_second's detail is one variant");
  }
  if (row.kind == kReportCellKind) {
    const std::vector<std::string_view> parts = split(row.detail, '/');
    if (parts.size() != 2 || parts.front().empty() || parts.back().empty()) {
      return std::unexpected("a report cell's detail is <row key>/<column>");
    }
  }
  if (row.kind != kOracleRunKind && !is_plain_source(row)) {
    return std::unexpected("the source must be a workload, workload@build, or a section key");
  }
  if (row.kind != kOracleRunKind && row.better != "below" && row.better != "at_most" &&
      row.better != "at_least") {
    return std::unexpected("better must be below, at_most or at_least");
  }
  const auto scale_value = parse_number(scale);
  if (row.kind != kOracleRunKind &&
      (!parse_number(target) || !scale_value || !(*scale_value > 0.0))) {
    return std::unexpected("the target and a positive scale must be numbers");
  }
  return {};
}

bool is_target_id(std::string_view id);

// The words of a text that are target ids, such as AAD-1 or B34.
std::vector<std::string_view> target_ids_in(std::string_view text) {
  std::vector<std::string_view> out;
  std::size_t at = 0;
  while (at < text.size()) {
    const auto part = [&text](std::size_t i) {
      const char c = text[i];
      return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    };
    if (!part(at)) {
      ++at;
      continue;
    }
    const std::size_t begin = at;
    while (at < text.size() && part(at)) {
      ++at;
    }
    const std::string_view word = text.substr(begin, at - begin);
    if (word.size() > 1 && is_target_id(word) &&
        word.find_first_of("0123456789") != std::string_view::npos) {
      out.push_back(word);
    }
  }
  return out;
}

// A headline row's words for the README: reader text with no id and no '|', whose bar from
// whom, and its place on the first screen.
std::expected<void, std::string> check_reader_fields(HeadlineRow& row, std::string_view screen) {
  if (row.reader_text.empty()) {
    return std::unexpected("a headline row needs its reader text, what it measures in plain words");
  }
  if (const auto ids = target_ids_in(row.reader_text); !ids.empty()) {
    return std::unexpected("the reader text names " + std::string(ids.front()) +
                           "; the first screen keeps ids off its rows");
  }
  if (row.reader_text.contains('|') || row.bar_source.contains('|')) {
    return std::unexpected("the reader text or bar source holds a '|'");
  }
  if (!screen.empty()) {
    const auto n = parse_number(screen);
    if (!n || *n < 1 || *n > kMaxScreenRows || *n != static_cast<double>(static_cast<int>(*n))) {
      return std::unexpected("screen is empty or a row number from 1 to " +
                             std::to_string(kMaxScreenRows));
    }
    row.screen = static_cast<std::size_t>(*n);
  }
  if (row.kind == kOracleRunKind ? !row.bar_source.empty()
                                 : row.screen > 0 && row.bar_source.empty()) {
    return std::unexpected(
        "a row on the first screen names whose bar it is, from its \"Source:\" line; an oracle "
        "run names none");
  }
  return {};
}

std::expected<HeadlineRow, std::string> parse_spec_row(std::string_view line) {
  const std::vector<std::string_view> f = split(line, ',');
  // The reader text may hold commas: it is every field between the label and the bar source.
  if (f.size() < kSpecFields) {
    return std::unexpected("a row needs " + std::to_string(kSpecFields) + " fields");
  }
  std::string reader;
  for (std::size_t i = kSpecFields - 3; i + 2 < f.size(); ++i) {
    reader += (reader.empty() && i == kSpecFields - 3 ? "" : ",") + std::string(f[i]);
  }
  HeadlineRow row{.kind = std::string(f[0]),
                  .id = std::string(f[1]),
                  .host = std::string(f[2]),
                  .source = std::string(f[3]),
                  .detail = std::string(f[4]),
                  .target_text = std::string(f[6]),
                  .better = std::string(f[7]),
                  .unit = std::string(f[9]),
                  .label = std::string(f[10]),
                  .reader_text = reader,
                  .bar_source = std::string(f[f.size() - 2])};
  constexpr std::array<std::string_view, 6> kKinds = {
      kMeasuredRunKind, "multiple", "paths_per_second", "largest", kOracleRunKind, kReportCellKind};
  if (std::ranges::find(kKinds, row.kind) == kKinds.end()) {
    return std::unexpected("unknown kind " + row.kind);
  }
  if (row.id.empty() || !is_plain_name(row.host)) {
    return std::unexpected("a row needs an id and a host label");
  }
  if (row.kind == kMeasuredRunKind) {
    const bool rest_empty =
        std::all_of(f.begin() + 4, f.end(), [](std::string_view field) { return field.empty(); });
    if (!is_reference_path(row.source) || !rest_empty) {
      return std::unexpected("a measured run names a CSV under references/ and nothing else");
    }
    return row;
  }
  if (auto checked = check_headline_kind(row, f[5], f[8]); !checked) {
    return std::unexpected(checked.error());
  }
  if (auto checked = check_reader_fields(row, f.back()); !checked) {
    return std::unexpected(checked.error());
  }
  row.target = parse_number(f[5]).value_or(0.0);
  row.scale = parse_number(f[8]).value_or(1.0);
  return row;
}

// --- shared readers ---

// The value after `key` in a comment, up to a space, comma or full stop, if the key starts a word.
std::optional<std::string_view> token_value(std::string_view text, std::string_view key) {
  for (std::size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + 1)) {
    if (at != 0 && text[at - 1] != ' ') {
      continue;
    }
    std::string_view rest = text.substr(at + key.size());
    rest = rest.substr(0, rest.find_first_of(" ,"));
    while (rest.ends_with('.')) {
      rest.remove_suffix(1);
    }
    return rest;
  }
  return std::nullopt;
}

std::expected<void, std::string> check_run_summary(const MeasuredRun& run,
                                                   std::string_view comment) {
  const std::size_t failed = run.rows.size() - run.passed;
  const std::array<std::pair<std::string_view, std::size_t>, 3> expected = {
      {{"run=", run.rows.size()}, {"passed=", run.passed}, {"failed=", failed}}};
  for (const auto& [key, count] : expected) {
    const auto value = token_value(comment, key);
    if (!value) {
      return std::unexpected("a summary comment has no " + std::string(key));
    }
    if (parse_count(*value) != count) {
      return std::unexpected("the summary comment says " + std::string(key) + std::string(*value) +
                             " but the rows give " + std::to_string(count));
    }
  }
  return {};
}

bool is_commit_text(std::string_view text) {
  constexpr std::size_t kShortest = 7;
  constexpr std::size_t kLongest = 40;
  return text.size() >= kShortest && text.size() <= kLongest &&
         std::ranges::all_of(
             text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// The host and the commit a comment names, and the summary counts, checked against the rows.
std::expected<void, std::string> read_run_comments(MeasuredRun& run) {
  for (const std::string& comment : run.comments) {
    if (run.host.empty()) {
      run.host = std::string(token_value(comment, "Host ").value_or(""));
    }
    if (const auto commit = token_value(comment, "run at commit "); commit && run.commit.empty()) {
      if (!is_commit_text(*commit)) {
        return std::unexpected("a `run at commit` comment does not name a commit");
      }
      run.commit = std::string(*commit);
    }
    if (!token_value(comment, "run=")) {
      continue;
    }
    if (auto checked = check_run_summary(run, comment); !checked) {
      return std::unexpected(checked.error());
    }
  }
  return {};
}

std::expected<MeasuredRow, std::string> parse_measured_row(std::string_view line) {
  const std::vector<std::string_view> f = split(line, ',');
  if (f.size() != kMeasuredFields || f[0].empty()) {
    return std::unexpected("a row needs " + std::to_string(kMeasuredFields) + " fields and an id");
  }
  if (f[5] != "pass" && f[5] != "FAIL") {
    return std::unexpected("a verdict is pass or FAIL");
  }
  return MeasuredRow{.id = std::string(f[0]),
                     .estimate = std::string(f[1]),
                     .reference = std::string(f[2]),
                     .se = std::string(f[3]),
                     .bound = std::string(f[4]),
                     .verdict = std::string(f[5])};
}

// --- results/verdicts.csv and BENCHMARKS.md's "Measured" lines ---

constexpr std::size_t kVerdictFieldsBeforeNote = 9;
constexpr std::array<std::string_view, 2> kHostLabels = {"linux-zen1", "mac-m4max"};

bool all_in(std::string_view text, char low, char high) {
  return !text.empty() &&
         std::ranges::all_of(text, [low, high](char c) { return c >= low && c <= high; });
}

// AAD-1, SVI-11: capitals, a hyphen and digits; or a code-quality bar item, B34.
bool is_target_id(std::string_view id) {
  const std::size_t hyphen = id.find('-');
  if (hyphen == std::string_view::npos) {
    return id.starts_with('B') && all_in(id.substr(1), '0', '9');
  }
  return all_in(id.substr(0, hyphen), 'A', 'Z') && all_in(id.substr(hyphen + 1), '0', '9');
}

bool is_known_host(std::string_view host) {
  return host == kAnyHost || std::ranges::find(kHostLabels, host) != kHostLabels.end();
}

// 2026-11-26T08:00:12Z: UTC to the second, the form of a results file's run_started_at, so that
// two of them compare as text.
bool is_utc_time(std::string_view text) {
  constexpr std::string_view kForm = "dddd-dd-ddTdd:dd:ddZ";
  if (text.size() != kForm.size()) {
    return false;
  }
  for (std::size_t i = 0; i < kForm.size(); ++i) {
    const bool ok = kForm[i] == 'd' ? text[i] >= '0' && text[i] <= '9' : text[i] == kForm[i];
    if (!ok) {
      return false;
    }
  }
  const auto field = [text](std::size_t at, std::size_t digits) {
    unsigned value = 0;
    for (const char c : text.substr(at, digits)) {
      value = value * 10 + static_cast<unsigned>(c - '0');
    }
    return value;
  };
  const std::chrono::year_month_day day{std::chrono::year{static_cast<int>(field(0, 4))},
                                        std::chrono::month{field(5, 2)},
                                        std::chrono::day{field(8, 2)}};
  return day.ok() && field(11, 2) < 24 && field(14, 2) < 60 && field(17, 2) < 60;
}

constexpr std::size_t kConditionsFieldsBeforeText = 5;

std::expected<RunConditions, std::string> parse_conditions_row(std::string_view line) {
  std::array<std::string_view, kConditionsFieldsBeforeText> f{};
  for (std::string_view& field : f) {
    const std::size_t comma = line.find(',');
    if (comma == std::string_view::npos) {
      return std::unexpected("a row needs 6 fields, the conditions last");
    }
    field = line.substr(0, comma);
    line.remove_prefix(comma + 1);
  }
  if (std::ranges::find(kHostLabels, f[0]) == kHostLabels.end()) {
    return std::unexpected("a row needs a host label");
  }
  if (!is_utc_time(f[1]) || !is_utc_time(f[2]) || f[2] < f[1]) {
    return std::unexpected("from and to are UTC times like 2026-11-26T08:00:12Z, from first");
  }
  const auto files = parse_count(f[3]);
  if (!files) {
    return std::unexpected("files is a count");
  }
  if (f[4].empty() || line.empty() || f[4].contains('|') || line.contains('|')) {
    return std::unexpected("a row names its run and its conditions, with no |");
  }
  return RunConditions{.host = std::string(f[0]),
                       .from = std::string(f[1]),
                       .to = std::string(f[2]),
                       .files = *files,
                       .run = std::string(f[4]),
                       .conditions = std::string(line)};
}

// GitHub's anchor for a heading: lower case, spaces to hyphens, every other character but
// letters, digits, hyphens and underscores dropped. Empty for a heading with a byte outside
// ASCII, whose anchor that rule does not settle.
std::string anchor_of(std::string_view heading) {
  std::string out;
  for (const char c : heading) {
    if (static_cast<unsigned char>(c) >= 0x80U) {
      return {};
    }
    if (c >= 'A' && c <= 'Z') {
      out += static_cast<char>(c - 'A' + 'a');
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
      out += c;
    } else if (c == ' ') {
      out += '-';
    }
  }
  return out;
}

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_alnum(char c) { return is_letter(c) || is_digit(c); }

char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// A clause of a "Measured" line ends at any of , ; : . ! ? ( ) and at an em dash.
bool ends_clause(std::string_view text, std::size_t at) {
  return std::string_view(",;:.!?()").contains(text[at]) ||
         text.substr(at).starts_with("\xE2\x80\x94");
}

// Words for a target's outcome that are no verdict word, the last word read being `word`:
// "unmet", "short of", or fail, fails, failed or failing just before "the target", "its
// target" or "a target", with no letter between the words.
bool other_outcome_words(const std::string& before_previous, const std::string& previous,
                         const std::string& word) {
  const bool fail_form = before_previous == "fail" || before_previous == "fails" ||
                         before_previous == "failed" || before_previous == "failing";
  const bool article = previous == "the" || previous == "its" || previous == "a";
  return word == "unmet" || (word == "of" && previous == "short") ||
         (word == "target" && article && fail_form);
}

// Sets met or missed for each verdict word in the text; negated for a verdict word just after
// "not" or "never", with no letter between them, or after one earlier in its clause; and
// other_words for words of a target's outcome that are no verdict word (other_outcome_words).
void read_verdict_words(std::string_view text, bool& met, bool& missed, bool& negated,
                        bool& other_words) {
  std::size_t at = 0;
  std::string previous;
  std::string before_previous;
  bool clause_negated = false;  // a "not" or "never" earlier in this clause
  while (at < text.size()) {
    if (!is_letter(text[at])) {
      clause_negated = clause_negated && !ends_clause(text, at);
      ++at;
      continue;
    }
    std::size_t end = at;
    std::string word;
    for (; end < text.size() && is_letter(text[end]); ++end) {
      word += ascii_lower(text[end]);
    }
    met = met || word == "met" || word == "meets" || word == "meeting";
    missed = missed || word == "missed" || word == "misses" || word == "missing";
    const bool verdict_word = word == "met" || word == "meets" || word == "meeting" ||
                              word == "missed" || word == "misses" || word == "missing";
    negated = negated || (verdict_word && (previous == "not" || previous == "never"));
    negated = negated || (verdict_word && clause_negated);
    other_words = other_words || other_outcome_words(before_previous, previous, word);
    clause_negated = clause_negated || word == "not" || word == "never";
    before_previous = std::move(previous);
    previous = std::move(word);
    at = end;
  }
}

// "- B34. ..." at the top level: the bar item's id.
std::optional<std::string> bar_item(std::string_view line) {
  if (!line.starts_with("- B")) {
    return std::nullopt;
  }
  const std::size_t dot = line.find(". ");
  if (dot == std::string_view::npos || !is_target_id(line.substr(2, dot - 2))) {
    return std::nullopt;
  }
  return std::string(line.substr(2, dot - 2));
}

// A heading's text, without its hashes and the spaces and tabs after them.
std::string_view heading_text(std::string_view line) {
  while (line.starts_with('#')) {
    line.remove_prefix(1);
  }
  while (line.starts_with(' ') || line.starts_with('\t')) {
    line.remove_prefix(1);
  }
  return line;
}

// A heading's level: 1 to 6 for a line that begins in the first column with that many '#' and
// then a space, a tab or its end; 0 for any other line, such as "#2", "#hashtag" or seven '#'.
int heading_level(std::string_view line) {
  const std::size_t hashes = std::min(line.find_first_not_of('#'), line.size());
  const bool ended = hashes == line.size() || line[hashes] == ' ' || line[hashes] == '\t';
  return hashes >= 1 && hashes <= 6 && ended ? static_cast<int>(hashes) : 0;
}

// A "Measured" or "Waiting" line's hosts and verdict words; `body` starts at either word.
MeasuredLine read_measured_line(std::string_view body, std::size_t number,
                                const std::string& target, const std::string& anchor) {
  MeasuredLine measured{.line = number,
                        .target = target,
                        .anchor = anchor,
                        .hosts = {},
                        .met = false,
                        .missed = false,
                        .not_counted = false,
                        .waiting = body.starts_with("Waiting"),
                        .negated = false,
                        .other_words = false,
                        .text = std::string(body)};
  for (const std::string_view host : kHostLabels) {
    if (body.contains("`" + std::string(host) + "`")) {
      measured.hosts.emplace_back(host);
    }
  }
  if (measured.waiting) {
    return measured;  // a step that has not run states no verdict
  }
  std::string lower(body);
  std::ranges::transform(lower, lower.begin(), ascii_lower);
  // A verdict not counted: its verdict words are the outcomes of its runs.
  measured.not_counted = lower.contains("not counted");
  if (!measured.not_counted) {
    read_verdict_words(body, measured.met, measured.missed, measured.negated, measured.other_words);
  }
  return measured;
}

// results/<host>/<name>.txt, the name of letters, digits, '-', '_' and '.', and no "..": a
// stamped file's name holds its UTC time, 20261117T070836Z.
bool is_results_path(std::string_view path, std::string_view host) {
  const std::string prefix = "results/" + std::string(host) + "/";
  if (!path.starts_with(prefix) || !path.ends_with(".txt") || path.contains("..")) {
    return false;
  }
  const std::string_view name = path.substr(prefix.size());
  return std::ranges::all_of(name, [](char c) {
    return is_plain_name(std::string_view(&c, 1)) || (c >= 'A' && c <= 'Z');
  });
}

bool is_counted(const VerdictRow& row) { return row.verdict != "split" && row.verdict != "marked"; }

bool is_waiting(const VerdictRow& row) { return row.verdict == "waiting"; }

// "met 1.05", "missed 1.12 times": a run's outcome, then its figure. Empty if `run` is empty.
std::expected<std::string_view, std::string> run_outcome(std::string_view run) {
  if (run.empty()) {
    return std::string_view();
  }
  const std::size_t space = run.find(' ');
  const std::string_view outcome = run.substr(0, space);
  if (space == std::string_view::npos || space + 1 == run.size() ||
      (outcome != "met" && outcome != "missed")) {
    return std::unexpected(std::string("a run is \"<met|missed> <figure>\": ") + std::string(run));
  }
  return outcome;
}

// The runs a verdict carries: split, both, with different outcomes; marked, its rerun; met or
// missed, both or neither, each the verdict; none, neither.
std::expected<void, std::string> check_verdict_runs(const VerdictRow& row) {
  const auto withdrawn = run_outcome(row.withdrawn);
  const auto rerun = run_outcome(row.rerun);
  if (!withdrawn || !rerun) {
    return std::unexpected(withdrawn ? rerun.error() : withdrawn.error());
  }
  if (is_waiting(row)) {
    if (!withdrawn->empty() || !rerun->empty()) {
      return std::unexpected("a waiting row gives no run: its step has not run");
    }
  } else if (row.verdict == "split") {
    if (withdrawn->empty() || rerun->empty() || *withdrawn == *rerun) {
      return std::unexpected(
          "a split row gives the withdrawn run and the rerun, with different outcomes");
    }
  } else if (row.verdict == "marked") {
    if (rerun->empty()) {
      return std::unexpected("a marked row gives the figure it publishes, as its rerun");
    }
  } else if (withdrawn->empty() != rerun->empty() ||
             (!withdrawn->empty() && (*withdrawn != row.verdict || *rerun != row.verdict))) {
    return std::unexpected("a " + row.verdict + " row gives both runs or neither, each " +
                           row.verdict + "; runs that differ make it split");
  }
  if ((!is_counted(row) || is_waiting(row)) && !row.headline.empty()) {
    return std::unexpected("a verdict not counted names no headline row");
  }
  return {};
}

// files cites results files and test none; pending, a waiting row's alone, cites none.
// "Suite.Name": two identifiers, as gtest names a TEST or TEST_F.
bool is_test_name(std::string_view name) {
  const std::size_t dot = name.find('.');
  const auto identifier = [](std::string_view part) {
    return !part.empty() && !(part[0] >= '0' && part[0] <= '9') &&
           std::ranges::all_of(part, [](char c) { return is_alnum(c) || c == '_'; });
  };
  return dot != std::string_view::npos && identifier(name.substr(0, dot)) &&
         identifier(name.substr(dot + 1));
}

std::expected<void, std::string> check_verdict_basis(const VerdictRow& row) {
  if (row.basis != "files" && row.basis != "test" && row.basis != "reference" &&
      row.basis != "pending") {
    return std::unexpected("a basis is files, test, reference or pending");
  }
  if (is_waiting(row) != (row.basis == "pending")) {
    return std::unexpected("a waiting row's basis is pending, and only a waiting row's");
  }
  if ((row.basis == "pending") != row.files.empty() ||
      (row.host == kAnyHost && row.basis != "test")) {
    return std::unexpected(
        "a files, test or reference row names what holds it and a pending row nothing; a row on "
        "any host is a test");
  }
  for (const std::string& name : row.files) {
    if (row.basis == "files" && !is_results_path(name, row.host)) {
      return std::unexpected(name + " is not results/" + row.host + "/<name>.txt");
    }
    if (row.basis == "test" && !is_test_name(name)) {
      return std::unexpected(name + " is not a test's name, Suite.Name");
    }
    if (row.basis == "reference" && !is_reference_path(name)) {
      return std::unexpected(name + " is not references/<name>.csv");
    }
  }
  return {};
}

std::expected<void, std::string> check_verdict_fields(const VerdictRow& row) {
  if (!is_target_id(row.target) || !is_known_host(row.host)) {
    return std::unexpected("a row needs a target id and a host label, or `any`");
  }
  if (row.verdict != "met" && row.verdict != "missed" && row.verdict != "none" &&
      !is_waiting(row) && is_counted(row)) {
    return std::unexpected("a verdict is met, missed, none, split, marked or waiting");
  }
  if (auto runs = check_verdict_runs(row); !runs) {
    return runs;
  }
  if (auto basis = check_verdict_basis(row); !basis) {
    return basis;
  }
  const std::vector<std::string_view> headline = split(row.headline, ' ');
  if (!row.headline.empty() && (row.basis != "files" || headline.size() > 2 ||
                                std::ranges::any_of(headline, &std::string_view::empty))) {
    return std::unexpected(R"(a headline is "<source> <detail>" or "<source>", on a files row)");
  }
  if (row.condition.contains('|') || row.withdrawn.contains('|') || row.rerun.contains('|') ||
      row.note.contains('|')) {
    return std::unexpected("a condition, run or note holds a |");
  }
  return {};
}

std::expected<VerdictRow, std::string> parse_verdict_row(std::string_view line) {
  std::array<std::string_view, kVerdictFieldsBeforeNote> f{};
  for (std::string_view& field : f) {
    const std::size_t comma = line.find(',');
    if (comma == std::string_view::npos) {
      return std::unexpected("a row needs 10 fields, the note last");
    }
    field = line.substr(0, comma);
    line.remove_prefix(comma + 1);
  }
  VerdictRow row{.target = std::string(f[0]),
                 .host = std::string(f[1]),
                 .condition = std::string(f[2]),
                 .verdict = std::string(f[3]),
                 .basis = std::string(f[4]),
                 .files = {},
                 .headline = std::string(f[6]),
                 .withdrawn = std::string(f[7]),
                 .rerun = std::string(f[8]),
                 .note = std::string(line)};
  if (!f[5].empty()) {
    for (const std::string_view file : split(f[5], ' ')) {
      row.files.emplace_back(file);
    }
  }
  if (auto checked = check_verdict_fields(row); !checked) {
    return std::unexpected(checked.error());
  }
  return row;
}

}  // namespace

namespace {

// The first screen holds one figure a row, all of one machine, named once above the table.
std::expected<void, std::string> check_screen_places(const HeadlineSpec& spec) {
  const HeadlineRow* placed = nullptr;
  for (std::size_t i = 0; i < spec.rows.size(); ++i) {
    const HeadlineRow& row = spec.rows[i];
    if (row.screen == 0) {
      continue;
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (spec.rows[j].screen == row.screen) {
        return std::unexpected("headline.csv: " + row.id + " on " + row.host +
                               " takes first-screen row " + std::to_string(row.screen) +
                               ", which " + spec.rows[j].id + " on " + spec.rows[j].host +
                               " has: a row there holds one figure");
      }
    }
    if (placed != nullptr && placed->host != row.host) {
      return std::unexpected("headline.csv: the first screen holds " + placed->host + "'s " +
                             placed->id + " and " + row.host + "'s " + row.id +
                             ": its rows are all of one machine");
    }
    placed = &row;
  }
  return {};
}

// A row whose reader text begins "The same" follows the same measurement on another host.
std::expected<void, std::string> check_the_same(const HeadlineSpec& spec) {
  for (std::size_t i = 0; i < spec.rows.size(); ++i) {
    const HeadlineRow& row = spec.rows[i];
    if (!row.reader_text.starts_with("The same")) {
      continue;
    }
    const HeadlineRow* above = i == 0 ? nullptr : &spec.rows[i - 1];
    const bool same =
        above != nullptr && above->kind == row.kind && above->id == row.id &&
        above->detail == row.detail && above->host != row.host &&
        workload_source(above->source).workload == workload_source(row.source).workload;
    if (!same) {
      return std::unexpected("headline.csv: " + row.id + " on " + row.host + ": \"" +
                             row.reader_text +
                             "\" begins \"The same\", and the row above is not the same "
                             "measurement on another host");
    }
  }
  return {};
}

}  // namespace

std::expected<HeadlineSpec, std::string> parse_headline_spec(std::string_view text) {
  HeadlineSpec spec;
  bool header_seen = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header_seen) {
      if (line != kHeadlineSpecHeader) {
        return std::unexpected("headline.csv: line " + std::to_string(number) +
                               " is not the header");
      }
      header_seen = true;
      continue;
    }
    auto row = parse_spec_row(line);
    if (!row) {
      return std::unexpected("headline.csv: line " + std::to_string(number) + ": " + row.error());
    }
    (row->kind == kMeasuredRunKind ? spec.measured_runs : spec.rows).push_back(std::move(*row));
  }
  if (spec.rows.empty()) {
    return std::unexpected("headline.csv: no headline rows");
  }
  if (std::ranges::none_of(spec.rows, [](const HeadlineRow& r) { return r.screen > 0; })) {
    return std::unexpected("headline.csv: no row is on the README's first screen");
  }
  for (const auto& checked : {check_screen_places(spec), check_the_same(spec)}) {
    if (!checked) {
      return std::unexpected(checked.error());
    }
  }
  for (const HeadlineRow& row : spec.rows) {
    const bool listed = std::ranges::any_of(spec.measured_runs, [&row](const HeadlineRow& run) {
      return run.source == row.source && run.host == row.host;
    });
    if (row.kind == kOracleRunKind && !listed) {
      return std::unexpected("headline.csv: " + row.source +
                             " is not a measured_run row on the same host");
    }
  }
  return spec;
}

std::expected<MeasuredRun, std::string> parse_measured_run(std::string_view text) {
  MeasuredRun run;
  bool header_seen = false;
  std::set<std::string, std::less<>> ids;
  for (const std::string_view line : lines(text)) {
    if (line.starts_with('#') && !header_seen) {
      std::string_view comment = line.substr(1);
      if (comment.starts_with(' ')) {
        comment.remove_prefix(1);
      }
      run.comments.emplace_back(comment);
    } else if (!header_seen) {
      if (line != kMeasuredRunHeader) {
        return std::unexpected("the first line after the comments is not the header");
      }
      header_seen = true;
    } else {
      auto row = parse_measured_row(line);
      if (!row) {
        return std::unexpected(row.error());
      }
      if (!ids.insert(row->id).second) {
        return std::unexpected("a repeated id: " + row->id);
      }
      if (row->verdict == "pass") {
        ++run.passed;
      }
      run.rows.push_back(std::move(*row));
    }
  }
  if (run.rows.empty()) {
    return std::unexpected("no rows");
  }
  if (auto read = read_run_comments(run); !read) {
    return std::unexpected(read.error());
  }
  return run;
}

namespace {

bool is_fault_verdict(std::string_view word) {
  return std::ranges::find(kFaultVerdicts, word) != kFaultVerdicts.end();
}

// The fault lines counted by verdict, each line's verdict the text after its last " | ".
std::expected<void, std::string> count_fault_verdicts(std::span<const std::string_view> rows,
                                                      FaultReport& report) {
  constexpr std::string_view kSeparator = " | ";
  for (const std::string_view row : rows) {
    const std::size_t at = row.rfind(kSeparator);
    if (at == std::string_view::npos) {
      return std::unexpected("a fault's line has no verdict: " + std::string(row));
    }
    const std::string_view verdict = row.substr(at + kSeparator.size());
    if (!is_fault_verdict(verdict)) {
      return std::unexpected("a fault's verdict is not one the tool knows: " +
                             std::string(verdict));
    }
    ++report.verdicts[std::string(verdict)];
  }
  return {};
}

// The summary's `<verdict>=<count>` pairs against the lines: each count is its verdict's lines,
// and every verdict some line has is named.
std::expected<void, std::string> check_fault_summary(const FaultReport& report) {
  std::set<std::string, std::less<>> named;
  for (const std::string_view pair : split(report.summary, ' ')) {
    const std::size_t equals = pair.find('=');
    const std::string_view verdict = pair.substr(0, equals);
    // No '=' leaves no count: parse_count refuses the empty text.
    const auto count = parse_count(equals == std::string_view::npos ? std::string_view()
                                                                    : pair.substr(equals + 1));
    if (!count || !is_fault_verdict(verdict) || !named.emplace(verdict).second) {
      return std::unexpected("the summary's \"" + std::string(pair) +
                             "\" is not a verdict the tool knows, once, and its count");
    }
    const auto lines_of = report.verdicts.find(verdict);
    const std::size_t found = lines_of == report.verdicts.end() ? 0 : lines_of->second;
    if (*count != found) {
      return std::unexpected("the summary says " + std::string(pair) + ", and " +
                             std::to_string(found) + " of its lines are " + std::string(verdict));
    }
  }
  for (const auto& [verdict, count] : report.verdicts) {
    if (!named.contains(verdict)) {
      return std::unexpected("the summary does not name " + verdict + ", the verdict of " +
                             std::to_string(count) + " of its lines");
    }
  }
  return {};
}

}  // namespace

std::size_t FaultReport::other_system() const {
  const auto found = verdicts.find(kOtherSystem);
  return found == verdicts.end() ? 0 : found->second;
}

std::size_t FaultReport::run() const { return faults - other_system(); }

std::expected<FaultReport, std::string> parse_fault_report(std::string_view text) {
  const std::vector<std::string_view> all = lines(text);
  if (all.empty() || all.front() != kFaultReportMagic) {
    return std::unexpected("the first line is not the fault-injection magic");
  }
  FaultReport report;
  std::size_t at = 1;
  for (; at < all.size() && !all[at].starts_with("columns: "); ++at) {
    const std::size_t colon = all[at].find(": ");
    if (colon == std::string_view::npos || colon == 0) {
      return std::unexpected("a header line is not `key: value`");
    }
    if (!report.header.emplace(all[at].substr(0, colon), all[at].substr(colon + 2)).second) {
      return std::unexpected("a repeated key: " + std::string(all[at].substr(0, colon)));
    }
  }
  if (at == all.size() || !all.back().starts_with("summary: ")) {
    return std::unexpected("no columns line, or the last line is not the summary");
  }
  report.faults = all.size() - at - 2;
  report.summary = std::string(all.back().substr(std::string_view("summary: ").size()));
  if (auto counted = count_fault_verdicts(std::span(all).subspan(at + 1, report.faults), report);
      !counted) {
    return std::unexpected(counted.error());
  }
  if (auto summed = check_fault_summary(report); !summed) {
    return std::unexpected(summed.error());
  }
  for (const std::string_view key : {"claim", "commit", "host_label", "utc_time", "selected"}) {
    if (!report.header.contains(key)) {
      return std::unexpected("the header has no " + std::string(key));
    }
  }
  return report;
}

namespace {

// A code fence's run at the start of `body`: three or more '`' or '~', or empty.
std::string_view fence_run(std::string_view body) {
  if (!body.starts_with("```") && !body.starts_with("~~~")) {
    return {};
  }
  return body.substr(0, std::min(body.find_first_not_of(body.front()), body.size()));
}

// Whether each line of a page, taken in turn, is in a code fence, its opening and closing lines
// among them: a run of three or more '`' or '~' indented at most three spaces, closed by a run of
// the same character at least as long, indented at most three spaces, with nothing after it but
// spaces, or by the page's end. A run indented deeper is a line of the fence it is in.
struct Fences {
  std::string_view open;  // the open fence's run, or empty

  bool fenced(std::string_view line) {
    const std::size_t indent = std::min(line.find_first_not_of(' '), line.size());
    const std::string_view body = indent <= 3 ? line.substr(indent) : std::string_view();
    const std::string_view run = fence_run(body);
    const bool in = !open.empty() || !run.empty();
    if (open.empty()) {
      open = run;
    } else if (run.starts_with(open) &&
               body.substr(run.size()).find_first_not_of(' ') == std::string_view::npos) {
      open = {};
    }
    return in;
  }
};

// A heading of `level` moves the section: a "### <id>:" heading opens its target's; any other
// heading of level 1 to 3 ends a section; a deeper heading is a line of the section it is in.
void enter_heading(std::string_view line, int level, bool& in_target_section, std::string& target) {
  const std::string_view text = heading_text(line);
  const std::size_t colon = text.find(':');
  const bool opens =
      level == 3 && colon != std::string_view::npos && is_target_id(text.substr(0, colon));
  if (opens || !in_target_section || level <= 3) {
    in_target_section = opens;
    target = opens ? std::string(text.substr(0, colon)) : std::string();
  }
}

// Where each line of BENCHMARKS.md stands, taken in turn, for both readers of its sections
// (measured_lines and target_bullets): in a code fence or not, a heading of which level
// (heading_level; a fenced line is none), and the target whose section or bar item holds it. A
// `### <id>:` target's section runs from that heading to the next heading of level 1 to 3 (a
// deeper heading is a line of it). Outside such a section, a top-level `- B<n>.` line opens a
// bar item, and any other top-level line that is no heading closes it.
struct BenchmarksSections {
  Fences fences;
  bool in_target_section = false;
  std::string target;   // the target of the section or bar item, or empty
  bool fenced = false;  // of the line taken last
  int level = 0;        // of the line taken last: its heading level, or 0

  void take(std::string_view line) {
    fenced = fences.fenced(line);
    level = fenced ? 0 : heading_level(line);
    if (level > 0) {
      enter_heading(line, level, in_target_section, target);
    } else if (!in_target_section && !line.empty() && !line.starts_with(' ')) {
      target = bar_item(line).value_or("");
    }
  }
};

}  // namespace

std::optional<std::string> target_heading(std::string_view benchmarks, std::string_view id) {
  BenchmarksSections sections;
  for (const std::string_view line : lines(benchmarks)) {
    sections.take(line);
    if (sections.level == 3 && sections.in_target_section && sections.target == id) {
      return std::string(heading_text(line));
    }
  }
  return std::nullopt;
}

// The first "- Source:" line, not in a code fence, of a target's section (BenchmarksSections); a
// target whose section says "- Source and quote: as `MC-1`." has MC-1's.
namespace {

std::optional<std::string> source_line(std::string_view benchmarks, std::string_view id) {
  constexpr std::string_view kAs = "- Source and quote: as `";
  std::string target(id);
  for (int depth = 0; depth < 2; ++depth) {
    BenchmarksSections sections;
    std::string as;
    for (const std::string_view line : lines(benchmarks)) {
      sections.take(line);
      const bool under =
          !sections.fenced && sections.in_target_section && sections.target == target;
      if (under && line.starts_with("- Source:")) {
        return std::string(line);
      }
      if (under && line.starts_with(kAs) && depth == 0) {
        const std::string_view rest = line.substr(kAs.size());
        as = std::string(rest.substr(0, rest.find('`')));
        break;
      }
    }
    if (as.empty()) {
      return std::nullopt;
    }
    target = as;
  }
  return std::nullopt;
}

}  // namespace

std::expected<std::vector<VerdictRow>, std::string> parse_verdicts(std::string_view text) {
  std::vector<VerdictRow> rows;
  bool header_seen = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string where = "verdicts.csv: line " + std::to_string(number);
    if (!header_seen) {
      if (line != kVerdictsHeader) {
        return std::unexpected(where + " is not the header");
      }
      header_seen = true;
      continue;
    }
    auto row = parse_verdict_row(line);
    if (!row) {
      return std::unexpected(where + ": " + row.error());
    }
    for (const VerdictRow& other : rows) {
      if (other.target == row->target && other.host == row->host &&
          (other.condition == row->condition || other.condition.empty() ||
           row->condition.empty())) {
        return std::unexpected(where + ": " + row->target + " on " + row->host +
                               " has two rows of one condition, or an empty condition beside "
                               "another row");
      }
    }
    rows.push_back(std::move(*row));
  }
  if (rows.empty()) {
    return std::unexpected("verdicts.csv: no rows");
  }
  return rows;
}

std::expected<std::vector<RunConditions>, std::string> parse_run_conditions(std::string_view text) {
  std::vector<RunConditions> rows;
  bool header_seen = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string where = "results/run_conditions.csv: line " + std::to_string(number);
    if (!header_seen) {
      if (line != kRunConditionsHeader) {
        return std::unexpected(where + " is not the header");
      }
      header_seen = true;
      continue;
    }
    auto row = parse_conditions_row(line);
    if (!row) {
      return std::unexpected(where + ": " + row.error());
    }
    for (const RunConditions& other : rows) {
      if (other.host != row->host) {
        continue;
      }
      if (other.run == row->run) {
        return std::unexpected(where + ": a second row named " + row->run + " on " + row->host);
      }
      if (!(row->to < other.from || other.to < row->from)) {
        return std::unexpected(where + ": " + row->run + " on " + row->host + " overlaps " +
                               other.run + " on " + other.host);
      }
    }
    rows.push_back(std::move(*row));
  }
  return rows;
}

namespace {

constexpr std::size_t kStatedFieldsBeforeQuotes = 3;

std::expected<StatedRow, std::string> parse_stated_row(std::string_view line) {
  std::array<std::string_view, kStatedFieldsBeforeQuotes> f{};
  for (std::string_view& field : f) {
    const std::size_t comma = line.find(',');
    if (comma == std::string_view::npos) {
      return std::unexpected("a row needs 4 fields, the quotes last");
    }
    field = line.substr(0, comma);
    line.remove_prefix(comma + 1);
  }
  if (!is_target_id(f[0]) || !is_known_host(f[1])) {
    return std::unexpected("a row needs a target id and a host label, or `any`");
  }
  StatedRow row{.target = std::string(f[0]),
                .host = std::string(f[1]),
                .condition = std::string(f[2]),
                .quotes = {}};
  while (true) {
    const std::size_t at = line.find(kQuoteSeparator);
    const std::string_view quote = line.substr(0, at);
    if (quote.empty()) {
      return std::unexpected("a quote is empty");
    }
    row.quotes.emplace_back(quote);
    if (at == std::string_view::npos) {
      break;
    }
    line.remove_prefix(at + kQuoteSeparator.size());
  }
  return row;
}

}  // namespace

std::expected<std::vector<StatedRow>, std::string> parse_stated(std::string_view text) {
  std::vector<StatedRow> rows;
  bool header_seen = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string where = "results/stated.csv: line " + std::to_string(number);
    if (!header_seen) {
      if (line != kStatedHeader) {
        return std::unexpected(where + " is not the header");
      }
      header_seen = true;
      continue;
    }
    auto row = parse_stated_row(line);
    if (!row) {
      return std::unexpected(where + ": " + row.error());
    }
    const bool repeated = std::ranges::any_of(rows, [&row](const StatedRow& other) {
      return other.target == row->target && other.host == row->host &&
             other.condition == row->condition;
    });
    if (repeated) {
      return std::unexpected(where + ": a second row for " + row->target + " on " + row->host +
                             " (" + row->condition + ")");
    }
    rows.push_back(std::move(*row));
  }
  return rows;
}

namespace {

bool word_letter(char c) { return is_letter(c) || c == '_'; }

// Where the number that starts at `begin` ends: its digits, joined across a '.' or ',' between
// digits, then an exponent "e6" or "e-6".
std::size_t number_end(std::string_view text, std::size_t begin) {
  std::size_t at = begin;
  while (at < text.size() &&
         (is_digit(text[at]) || ((text[at] == '.' || text[at] == ',') && at + 1 < text.size() &&
                                 is_digit(text[at + 1]) && is_digit(text[at - 1])))) {
    ++at;
  }
  if (at + 1 < text.size() && text[at] == 'e' &&
      (is_digit(text[at + 1]) ||
       (text[at + 1] == '-' && at + 2 < text.size() && is_digit(text[at + 2])))) {
    at += 2;
    while (at < text.size() && is_digit(text[at])) {
      ++at;
    }
  }
  return at;
}

// Whether text[begin, end) stands alone: no letter or '_' before it, nor "<letter>-", and no
// letter, digit or '_' after it.
bool stands_alone(std::string_view text, std::size_t begin, std::size_t end) {
  const bool before_ok =
      begin == 0 || (!word_letter(text[begin - 1]) &&
                     !(text[begin - 1] == '-' && begin >= 2 && word_letter(text[begin - 2])));
  return before_ok && (end == text.size() || (!word_letter(text[end]) && !is_digit(text[end])));
}

}  // namespace

std::vector<std::string> numbers_of(std::string_view text) {
  std::vector<std::string> out;
  std::size_t at = 0;
  while (at < text.size()) {
    if (!is_digit(text[at])) {
      ++at;
      continue;
    }
    const std::size_t begin = at;
    const std::size_t end = number_end(text, begin);
    at = end;
    while (at < text.size() && (is_alnum(text[at]) || text[at] == '_')) {
      ++at;  // the rest of a word that starts with a digit, like 8bb2116
    }
    if (stands_alone(text, begin, end)) {
      out.emplace_back(text.substr(begin, end - begin));
    }
  }
  return out;
}

namespace {

// A text as shown: each link's target left out.
std::string shown_text(std::string_view text) {
  std::string shown;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text.substr(i).starts_with("](")) {
      const std::size_t close = text.find(')', i);
      shown += ']';
      i = close == std::string_view::npos ? text.size() : close;
      continue;
    }
    shown += text[i];
  }
  return shown;
}

// Why a word of the first screen is refused there, if it is.
std::optional<std::string> screen_word_refusal(std::string_view word, bool bracketed) {
  constexpr std::string_view kWhere = "README.md's first screen ";
  const bool digits_colon =
      word.size() >= 5 && is_digit(word[0]) && word.contains(':') &&
      std::ranges::all_of(word, [](char c) { return is_digit(c) || c == ':'; });
  const bool stamp = word.size() == 16 && word[8] == 'T' && word.back() == 'Z' &&
                     std::ranges::all_of(word.substr(0, 8), is_digit);
  if (digits_colon || stamp) {
    return std::string(kWhere) + "holds the clock reading " + std::string(word);
  }
  const bool hex = word.size() >= 7 && word.size() <= 40 && std::ranges::all_of(word, [](char c) {
                     return is_digit(c) || (c >= 'a' && c <= 'f');
                   });
  if (hex && std::ranges::any_of(word, is_digit) &&
      std::ranges::any_of(word, [](char c) { return c >= 'a' && c <= 'f'; })) {
    return std::string(kWhere) + "holds the bare hash " + std::string(word);
  }
  // An id stands only in brackets after its words.
  if (is_target_id(word) && word.find_first_of("0123456789") != std::string_view::npos &&
      word.size() > 1 && !bracketed) {
    return std::string(kWhere) + "names " + std::string(word) +
           " with no gloss before it; an id goes in brackets after its words";
  }
  return std::nullopt;
}

}  // namespace

std::expected<void, std::string> check_first_screen(std::string_view text) {
  const std::string shown = shown_text(text);
  const std::string_view s = shown;
  for (std::size_t at = 0; at < s.size();) {
    if (!is_alnum(s[at])) {
      ++at;
      continue;
    }
    std::size_t end = at;
    while (end < s.size() && (is_alnum(s[end]) || s[end] == '-' || s[end] == ':')) {
      ++end;
    }
    std::string_view word = s.substr(at, end - at);
    while (word.ends_with(':') || word.ends_with('-')) {
      word.remove_suffix(1);
    }
    const bool bracketed = at > 0 && s[at - 1] == '(' && end < s.size() && s[end] == ')';
    if (auto refused = screen_word_refusal(word, bracketed)) {
      return std::unexpected(std::move(*refused));
    }
    at = end;
  }
  return {};
}

std::size_t count_numbers(std::string_view text) { return numbers_of(text).size(); }

std::vector<std::string> test_names(std::string_view source) {
  std::vector<std::string> out;
  for (std::string_view line : lines(source)) {
    if (line.starts_with("TEST(")) {
      line.remove_prefix(std::string_view("TEST(").size());
    } else if (line.starts_with("TEST_F(")) {
      line.remove_prefix(std::string_view("TEST_F(").size());
    } else {
      continue;
    }
    const std::size_t comma = line.find(',');
    const std::size_t close = line.find(')');
    if (comma == std::string_view::npos || close == std::string_view::npos || close < comma) {
      continue;
    }
    std::string_view name = line.substr(comma + 1, close - comma - 1);
    while (name.starts_with(' ')) {
      name.remove_prefix(1);
    }
    const std::string full = std::string(line.substr(0, comma)) + "." + std::string(name);
    if (is_test_name(full)) {
      out.push_back(full);
    }
  }
  return out;
}

std::vector<MeasuredLine> measured_lines(std::string_view benchmarks) {
  std::vector<MeasuredLine> out;
  BenchmarksSections sections;
  std::string anchor;
  std::string heading_anchor;
  std::size_t number = 0;
  for (const std::string_view line : lines(benchmarks)) {
    ++number;
    sections.take(line);
    if (sections.level > 0) {
      heading_anchor = anchor_of(heading_text(line));
      // A deeper heading in a target's section leaves its lines the target's anchor.
      if (sections.level <= 3 || !sections.in_target_section) {
        anchor = heading_anchor;
      }
      continue;
    }
    // A bar item's lines have the anchor of the heading above the item.
    if (!sections.in_target_section && !line.empty() && !line.starts_with(' ')) {
      anchor = heading_anchor;
    }
    std::string_view body = line;
    while (body.starts_with(' ')) {
      body.remove_prefix(1);
    }
    const bool read = !sections.fenced && !sections.target.empty();
    if (read && (body.starts_with("- Measured") || body.starts_with("- Waiting"))) {
      body.remove_prefix(2);
      out.push_back(read_measured_line(body, number, sections.target, anchor));
    }
  }
  return out;
}

std::expected<std::string, std::string> splice_headline(std::string_view readme,
                                                        std::string_view block) {
  std::size_t offset = 0;
  std::optional<std::size_t> begin_end;  // just after the begin marker's line
  std::optional<std::size_t> end_start;  // the start of the end marker's line
  for (const std::string_view line : split(readme, '\n')) {
    const bool is_begin = line == kHeadlineBegin;
    const bool is_end = line == kHeadlineEnd;
    if ((is_begin && begin_end) || (is_end && end_start) || (is_end && !begin_end)) {
      return std::unexpected("README.md: the headline markers are repeated or out of order");
    }
    if (is_begin) {
      begin_end = std::min(offset + line.size() + 1, readme.size());
    }
    if (is_end) {
      end_start = offset;
    }
    offset += line.size() + 1;
  }
  if (!begin_end || !end_start) {
    return std::unexpected("README.md: the headline markers are missing");
  }
  return std::string(readme.substr(0, *begin_end)) + std::string(block) +
         std::string(readme.substr(*end_start));
}

std::expected<std::string, std::string> splice_fault_count(std::string_view readme,
                                                           std::string_view sentence) {
  const std::size_t begin = readme.find(kFaultCountBegin);
  const std::size_t end = readme.find(kFaultCountEnd);
  if (begin == std::string_view::npos || end == std::string_view::npos) {
    return std::unexpected(std::string("README.md: the fault count's markers are missing"));
  }
  const std::size_t from = begin + kFaultCountBegin.size();
  if (readme.find(kFaultCountBegin, from) != std::string_view::npos ||
      readme.find(kFaultCountEnd, end + kFaultCountEnd.size()) != std::string_view::npos ||
      end < from || readme.substr(from, end - from).contains('\n')) {
    return std::unexpected(
        std::string("README.md: the fault count's markers are repeated, out of order or not on "
                    "one line"));
  }
  if (sentence.contains('\n')) {
    return std::unexpected(std::string("the fault count holds a line break"));
  }
  return std::string(readme.substr(0, from)) + std::string(sentence) +
         std::string(readme.substr(end));
}

namespace {

// A fault's kind and the words the count gives it, in the count's order.
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kFaultKinds = {{
    {"oracle", "against the oracles"},
    {"check", "against the checks"},
    {"fuzz", "against the fuzz targets"},
}};
// A system a fault may be marked for, as platform.system() names it, and its name in words.
constexpr std::array<std::pair<std::string_view, std::string_view>, 2> kFaultSystems = {{
    {"Linux", "Linux"},
    {"Darwin", "macOS"},
}};

// The value of a string member of a manifest's fault, or nothing if it has none; refused if it
// is there and not a string.
std::expected<std::optional<std::string>, std::string> fault_string(const JsonValue& fault,
                                                                    std::string_view key,
                                                                    std::string_view where) {
  const JsonValue* value = find_member(fault, key);
  if (value == nullptr) {
    return std::nullopt;
  }
  if (value->kind != JsonValue::Kind::kString) {
    return std::unexpected("faults/manifest.json: " + std::string(where) + "'s " +
                           std::string(key) + " is not a string");
  }
  return value->text;
}

// The manifest's faults by kind, and by system for those marked for one, each list in the order
// of kFaultKinds and kFaultSystems.
struct FaultTally {
  std::array<std::size_t, kFaultKinds.size()> kinds{};
  std::map<std::string, std::size_t, std::less<>> systems;  // by the manifest's name of it
};

bool is_fault_system(std::string_view system) {
  return std::ranges::find(kFaultSystems, system,
                           &std::pair<std::string_view, std::string_view>::first) !=
         kFaultSystems.end();
}

std::expected<void, std::string> tally_fault(const JsonValue& fault, std::string_view where,
                                             FaultTally& tally) {
  if (fault.kind != JsonValue::Kind::kObject) {
    return std::unexpected("faults/manifest.json: " + std::string(where) + " is not an object");
  }
  const auto kind = fault_string(fault, "kind", where);
  if (!kind) {
    return std::unexpected(kind.error());
  }
  const auto* const known = std::ranges::find(
      kFaultKinds, kind->value_or(""), &std::pair<std::string_view, std::string_view>::first);
  if (known == kFaultKinds.end()) {
    return std::unexpected("faults/manifest.json: " + std::string(where) + "'s kind \"" +
                           kind->value_or("") + "\" is not one the tool knows");
  }
  ++tally.kinds[static_cast<std::size_t>(known - kFaultKinds.begin())];
  const auto system = fault_string(fault, "system", where);
  if (!system) {
    return std::unexpected(system.error());
  }
  if (*system) {
    if (!is_fault_system(**system)) {
      return std::unexpected("faults/manifest.json: " + std::string(where) + "'s system \"" +
                             **system + "\" is not one the tool knows");
    }
    ++tally.systems[**system];
  }
  return {};
}

// "5 of them are marked for Linux and are not run on another system.", or with both systems "5 of
// them are marked for Linux and 2 for macOS, and none of them is run on a system other than its
// own."; empty with none. It states the runner's rule, not that any run was made.
std::string system_clause(const FaultTally& tally) {
  std::vector<std::string> parts;
  std::size_t first = 0;  // the faults of the first system named, which the verb agrees with
  for (const auto& [system, words] : kFaultSystems) {
    const auto found = tally.systems.find(system);
    const std::size_t marked = found == tally.systems.end() ? 0 : found->second;
    if (marked != 0) {
      if (parts.empty()) {
        first = marked;
      }
      parts.push_back(std::to_string(marked) + (parts.empty() ? " of them " : " ") + "for " +
                      std::string(words));
    }
  }
  if (parts.empty()) {
    return {};
  }
  const bool one = first == 1;
  std::string out = " " + parts.front();
  out.insert(out.find(" for "), one ? " is marked" : " are marked");
  if (parts.size() == 1) {
    return out + (one ? " and is" : " and are") + " not run on another system.";
  }
  for (std::size_t i = 1; i < parts.size(); ++i) {
    out += i + 1 == parts.size() ? " and " : ", ";
    out += parts.at(i);
  }
  return out + ", and none of them is run on a system other than its own.";
}

}  // namespace

std::expected<std::string, std::string> fault_count_sentence(std::string_view manifest) {
  const auto json = parse_json(manifest);
  if (!json) {
    return std::unexpected("faults/manifest.json: " + json.error());
  }
  const JsonValue* faults =
      json->kind == JsonValue::Kind::kObject ? find_member(*json, "faults") : nullptr;
  if (faults == nullptr || faults->kind != JsonValue::Kind::kArray || faults->items.empty()) {
    return std::unexpected(std::string("faults/manifest.json: no list of faults"));
  }
  FaultTally tally;
  for (std::size_t i = 0; i < faults->items.size(); ++i) {
    const std::string where = "fault " + std::to_string(i + 1);
    if (auto added = tally_fault(faults->items.at(i), where, tally); !added) {
      return std::unexpected(added.error());
    }
  }
  std::string out = "There are " + std::to_string(faults->items.size()) + " faults: ";
  for (std::size_t i = 0; i < kFaultKinds.size(); ++i) {
    if (i != 0) {
      out += i + 1 == kFaultKinds.size() ? " and " : ", ";
    }
    out += std::to_string(tally.kinds.at(i)) + " " + std::string(kFaultKinds.at(i).second);
  }
  return out + "." + system_clause(tally);
}

std::size_t first_difference_line(std::string_view a, std::string_view b) {
  if (a == b) {
    return 0;
  }
  const std::vector<std::string_view> left = split(a, '\n');
  const std::vector<std::string_view> right = split(b, '\n');
  std::size_t at = 0;
  while (at < left.size() && at < right.size() && left[at] == right[at]) {
    ++at;
  }
  return at + 1;
}

namespace {

// --- the files under results/ ---

struct ResultsEntry {
  std::string name;
  ResultsFile file;
  std::vector<AadWorkload> workloads;
  std::vector<ReportTable> reports;  // A report file's tables; empty for a benchmark file
  // The names in its benchmark section, each a run_name up to its first '/', sorted, each once;
  // empty for a report file.
  std::vector<std::string> benchmarks;
  // The cv of each of those names that has one, Google Benchmark's "cv" aggregate of its real
  // time; a row is unsteady at kUnsteadyCv or more (results/table.hpp).
  std::map<std::string, double, std::less<>> cv;
};

struct FaultEntry {
  std::string name;
  FaultReport report;
};

// The committed files under a host's folders that the pages take words or figures from, by path
// from the root -> what on the pages reads each.
using FileReads = std::map<std::string, std::string, std::less<>>;

struct FolderNote {
  std::string name;
  std::size_t files = 0;
  std::string what;
  std::string explained;
};

struct HostFiles {
  std::vector<ResultsEntry> results;
  std::vector<FaultEntry> faults;
  std::vector<FolderNote> folders;
  // The files of replaced/: a binary's files at the commit a registered run measured again, which
  // no table shows (results/remeasure-notes.csv, form replaced); whether the folder is there.
  std::vector<ResultsEntry> replaced;
  bool replaced_folder = false;
};

constexpr std::string_view kReplacedFolder = "replaced";

using Hosts = std::map<std::string, HostFiles, std::less<>>;

// The benchmark names of a file's benchmark section, as ResultsEntry keeps them; none for a file
// without one.
std::expected<std::vector<std::string>, std::string> benchmark_names(const ResultsFile& file) {
  std::vector<std::string> names;
  const ResultsSection* section = file.section(kBenchmarkSection);
  if (section == nullptr) {
    return names;
  }
  const auto json = parse_json(section->body);
  if (!json) {
    return std::unexpected("benchmark JSON: " + json.error());
  }
  if (const JsonValue* list = find_member(*json, "benchmarks"); list != nullptr) {
    for (const JsonValue& entry : list->items) {
      if (const JsonValue* run_name = find_member(entry, "run_name"); run_name != nullptr) {
        names.push_back(run_name->text.substr(0, run_name->text.find('/')));
      }
    }
  }
  std::ranges::sort(names);
  const auto repeated = std::ranges::unique(names);
  names.erase(repeated.begin(), repeated.end());
  return names;
}

// The cv of each of `names` that has one in the file's benchmark section.
std::expected<std::map<std::string, double, std::less<>>, std::string> benchmark_cvs(
    const ResultsFile& file, const std::vector<std::string>& names) {
  std::map<std::string, double, std::less<>> out;
  const ResultsSection* section = file.section(kBenchmarkSection);
  if (section == nullptr) {
    return out;
  }
  const auto json = parse_json(section->body);
  if (!json) {
    return std::unexpected("benchmark JSON: " + json.error());
  }
  for (const std::string& name : names) {
    const auto cv = benchmark_cv(*json, name);
    if (!cv) {
      return std::unexpected(cv.error());
    }
    if (*cv) {
      out[name] = **cv;
    }
  }
  return out;
}

// A file of results/<host>/ to its host's results, or one of results/<host>/replaced/ to its
// host's replaced files, which hold no fault report.
std::expected<void, std::string> add_file(const DocsFile& in, Hosts& hosts, bool replaced = false) {
  const std::string where =
      in.host_dir + "/" + (replaced ? std::string(kReplacedFolder) + "/" : std::string()) + in.name;
  HostFiles& host = hosts[in.host_dir];
  if (replaced && std::string_view(in.text).starts_with(kFaultReportMagic)) {
    return std::unexpected(where +
                           ": a fault-injection report in replaced/, which holds only "
                           "results files");
  }
  if (std::string_view(in.text).starts_with(kFaultReportMagic)) {
    auto report = parse_fault_report(in.text);
    if (!report) {
      return std::unexpected(where + ": " + report.error());
    }
    if (report->header.at("host_label") != in.host_dir) {
      return std::unexpected(where + " is under " + in.host_dir + " but its header says otherwise");
    }
    host.faults.push_back({.name = in.name, .report = std::move(*report)});
    return {};
  }
  auto file = parse_results_file(in.text);
  if (!file) {
    return std::unexpected(where + ": " + file.error());
  }
  if (file->required("host_label") != in.host_dir) {
    return std::unexpected(where + " is under " + in.host_dir + " but its header says otherwise");
  }
  if (auto valid = validate_stamped(*file); !valid) {
    return std::unexpected(where + ": " + valid.error());
  }
  if (file->required("reportable") == "yes") {
    if (auto rules = check_stamped_rules(*file); !rules) {
      return std::unexpected(
          where + ": reportable, and the stamp's rules refuse it: " + rules.error().detail);
    }
  }
  auto workloads = read_aad_workloads(*file);
  if (!workloads) {
    return std::unexpected(where + ": " + workloads.error());
  }
  std::vector<ReportTable> reports;
  if (file_kind(*file) == FileKind::kReport) {
    auto tables = read_report(*file);
    if (!tables) {
      return std::unexpected(where + ": " + tables.error().detail);
    }
    reports = std::move(*tables);
  }
  auto names = benchmark_names(*file);
  if (!names) {
    return std::unexpected(where + ": " + names.error());
  }
  auto cv = benchmark_cvs(*file, *names);
  if (!cv) {
    return std::unexpected(where + ": " + cv.error());
  }
  (replaced ? host.replaced : host.results)
      .push_back({.name = in.name,
                  .file = std::move(*file),
                  .workloads = std::move(*workloads),
                  .reports = std::move(reports),
                  .benchmarks = std::move(*names),
                  .cv = std::move(*cv)});
  return {};
}

// --- the conditions of each run ---

using Conditions = std::vector<RunConditions>;

bool in_span(const ResultsEntry& entry, const RunConditions& row) {
  const std::string_view started = entry.file.required("run_started_at");
  return row.from <= started && started <= row.to;
}

// The row of the host's run that a file belongs to, or nullptr if no row covers it.
const RunConditions* run_of(const ResultsEntry& entry, std::string_view host,
                            const Conditions& conditions) {
  const auto row = std::ranges::find_if(
      conditions, [&](const RunConditions& r) { return r.host == host && in_span(entry, r); });
  return row == conditions.end() ? nullptr : &*row;
}

std::string count_of(std::size_t n, std::string_view noun) {
  return std::to_string(n) + " " + std::string(noun) + (n == 1 ? "" : "s");
}

// How many of `files` started in the run's span.
std::size_t count_in_span(const std::vector<ResultsEntry>& files, const RunConditions& row) {
  return static_cast<std::size_t>(
      std::ranges::count_if(files, [&row](const ResultsEntry& e) { return in_span(e, row); }));
}

// Each row's span holds exactly the files it says, those its host moved to replaced/ among them,
// so a span cannot lose or gain a file unseen, and a placing moves files without changing a run.
std::expected<void, std::string> check_run_conditions(const Conditions& conditions,
                                                      const Hosts& hosts) {
  for (const RunConditions& row : conditions) {
    std::size_t count = 0;
    std::size_t replaced = 0;
    if (const auto host = hosts.find(row.host); host != hosts.end()) {
      replaced = count_in_span(host->second.replaced, row);
      count = count_in_span(host->second.results, row) + replaced;
    }
    if (count != row.files) {
      std::string why = "results/run_conditions.csv: " + row.run + " on " + row.host + " gives " +
                        count_of(row.files, "file") + ", and " + count_of(count, "results file") +
                        " of " + row.host + " started in its span";
      if (replaced > 0) {
        why += " (" + std::to_string(replaced) + " of them in replaced/)";
      }
      return std::unexpected(why);
    }
  }
  return {};
}

// Each file of a host's replaced/ folder started in the span of one of its host's runs, where the
// table of runs counts it: one outside every run is refused.
std::expected<void, std::string> check_replaced_in_runs(const Conditions& conditions,
                                                        const Hosts& hosts) {
  for (const auto& [label, host] : hosts) {
    for (const ResultsEntry& moved : host.replaced) {
      if (run_of(moved, label, conditions) == nullptr) {
        return std::unexpected("results/" + label + "/replaced/" + moved.name + " started at " +
                               std::string(moved.file.required("run_started_at")) +
                               ", in no run of results/run_conditions.csv: a file moved to "
                               "replaced/ is counted in the run it started in");
      }
    }
  }
  return {};
}

// The first word of the first results file's `os`: macOS or Linux.
std::string os_name(const HostFiles& host) {
  if (host.results.empty()) {
    return {};
  }
  const std::string_view os = host.results.front().file.required("os");
  return std::string(os.substr(0, os.find_first_of(" ,")));
}

// --- headline rows ---

struct Evaluated {
  std::string target;
  std::string measured;
  std::string host;  // a link to the source, the label and the OS
  std::string verdict;
  std::string how;
  std::string commit;       // the source file's, short
  double value = 0.0;       // the figure, as a number
  bool uses_chain = false;  // a report_cell row whose section is derived from the option chain
  const ResultsEntry* entry = nullptr;  // the source file; none for an oracle run
  // " (<variant> unsteady, cv X.X%)" for each unsteady row the figure reads, also in `measured`
  std::string unsteady;
};

std::string link(std::string_view path) {
  return "[" + std::string(path) + "](" + std::string(path) + ")";
}

std::string file_link(std::string_view host, std::string_view name) {
  return "[" + std::string(name) + "](results/" + std::string(host) + "/" + std::string(name) + ")";
}

std::string host_cell(std::string_view host, std::string_view path, const Hosts& hosts) {
  const auto found = hosts.find(host);
  const std::string os = found == hosts.end() ? std::string() : os_name(found->second);
  return "[" + std::string(host) + "](" + std::string(path) + ")" + (os.empty() ? "" : ", " + os);
}

bool names_target(std::string_view targets, std::string_view id) {
  return std::ranges::any_of(split(targets, ','), [id](std::string_view item) {
    while (item.starts_with(' ')) {
      item.remove_prefix(1);
    }
    return item.substr(0, item.find(' ')) == id;
  });
}

std::string verdict(const HeadlineRow& row, double value) {
  bool met = value >= row.target;
  if (row.better == "below") {
    met = value < row.target;
  } else if (row.better == "at_most") {
    met = value <= row.target;
  }
  std::string gap;
  if (row.kind == "paths_per_second") {
    const double ratio = row.better == "at_least" ? row.target / value : value / row.target;
    gap = format("%.1f", met ? 1.0 / ratio : ratio) + " times";
  } else {
    gap = format("%.2f", std::abs(row.target - value)) + (row.unit.empty() ? "" : " " + row.unit);
  }
  return (met ? "met, by " : "missed, by ") + gap;
}

std::string measured_text(const HeadlineRow& row, double value) {
  std::string out = row.kind == "paths_per_second" ? grouped(value) : format("%.3g", value);
  out += row.unit.empty() ? "" : " " + row.unit;
  return out + (row.label.empty() ? "" : " " + row.label);
}

struct Found {
  const ResultsEntry* entry = nullptr;
  const AadWorkload* workload = nullptr;
};

// The latest run of the workload on the host, by run_started_at, in the source's build if it
// names one. Two at the same time is refused.
std::expected<Found, std::string> find_workload(const HostFiles& host, std::string_view source) {
  const auto [name, build] = workload_source(source);
  Found found;
  for (const ResultsEntry& entry : host.results) {
    for (const AadWorkload& w : entry.workloads) {
      const auto field = w.fields.find("workload");
      if (field == w.fields.end() || field->second != name ||
          entry.file.required("claim") != "result" ||
          (!build.empty() && entry.file.required("simd_cmake_target") != build)) {
        continue;
      }
      const std::string_view started = entry.file.required("run_started_at");
      if (found.entry != nullptr && found.entry->file.required("run_started_at") == started) {
        return std::unexpected("two runs of " + std::string(name) + " started at " +
                               std::string(started));
      }
      if (found.entry == nullptr || found.entry->file.required("run_started_at") < started) {
        found = {.entry = &entry, .workload = &w};
      }
    }
  }
  if (found.entry == nullptr) {
    return std::unexpected("no result on this host has workload " + std::string(name) +
                           (build.empty() ? "" : " in build " + std::string(build)));
  }
  return found;
}

std::expected<double, std::string> workload_time(const AadWorkload& w, std::string_view variant) {
  const auto time = w.times_ns.find(variant);
  if (time == w.times_ns.end()) {
    return std::unexpected("the workload has no variant " + std::string(variant));
  }
  return time->second;
}

std::expected<Evaluated, std::string> evaluate_workload(const HeadlineRow& row,
                                                        const HostFiles& host, const Hosts& hosts) {
  auto found = find_workload(host, row.source);
  if (!found) {
    return std::unexpected(found.error());
  }
  const AadWorkload& w = *found->workload;
  if (!names_target(w.fields.at("targets"), row.id)) {
    return std::unexpected(std::string(workload_source(row.source).workload) +
                           "'s targets do not name " + row.id);
  }
  const std::vector<std::string_view> parts = split(row.detail, '/');
  auto numerator = workload_time(w, parts.front());
  auto denominator = parts.size() == 2 ? workload_time(w, parts.back()) : numerator;
  if (!numerator || !denominator) {
    return std::unexpected(!numerator ? numerator.error() : denominator.error());
  }
  const std::string path = "results/" + row.host + "/" + found->entry->name;
  const ResultsFile& file = found->entry->file;
  const std::string repetitions(file.required("repetitions"));
  const auto [name, build] = workload_source(row.source);
  const std::string on = "`" + std::string(name) + "`" +
                         (build.empty() ? std::string()
                                        : " in the `" + std::string(build) + "` build (" +
                                              std::string(file.required("simd_target")) + ")");
  Evaluated out;
  out.host = host_cell(row.host, path, hosts);
  out.commit = short_commit(file.required("commit"));
  out.entry = found->entry;
  double value = 0.0;
  if (row.kind == "multiple") {
    value = *numerator / *denominator / row.scale;
    out.how = "mean time of `" + std::string(parts.front()) + "` over mean time of `" +
              std::string(parts.back()) + "` on " + on + ", each the mean of " + repetitions +
              " repetitions";
  } else {
    value = w.paths * kNanosecondsPerSecond / *numerator / row.scale;
    out.how = "paths (" + format("%.0f", w.paths) + ") over mean time of `" + row.detail + "` on " +
              on + ", the mean of " + repetitions + " repetitions";
  }
  if (!w.valid) {
    out.measured = "INVALID";
    out.verdict = "INVALID: the run's in-run checks did not all pass";
    return out;
  }
  out.measured = measured_text(row, value);
  // The figure reads the times of the parts' rows: each unsteady one is marked beside it.
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto unsteady = w.unsteady.find(parts[i]);
    if (unsteady != w.unsteady.end() && (i == 0 || parts[i] != parts.front())) {
      out.unsteady += " (" + std::string(parts[i]) + " " + unsteady->second + ")";
    }
  }
  out.measured += out.unsteady;
  out.verdict = verdict(row, value);
  out.value = value;
  return out;
}

std::expected<Evaluated, std::string> evaluate_largest(const HeadlineRow& row,
                                                       const HostFiles& host, const Hosts& hosts) {
  const ResultsEntry* best_entry = nullptr;
  std::string best_workload;
  double best = 0.0;
  for (const ResultsEntry& entry : host.results) {
    for (const AadWorkload& w : entry.workloads) {
      const auto field = w.fields.find(row.source);
      if (!w.valid || entry.file.required("claim") != "result" || field == w.fields.end()) {
        continue;
      }
      const double value = parse_number(field->second).value_or(-1.0);
      // A tie goes to the file started later, which a row brought up to date cites.
      const bool tie_later =
          best_entry != nullptr && value == best &&
          entry.file.required("run_started_at") > best_entry->file.required("run_started_at");
      if (value >= 0.0 && (best_entry == nullptr || value > best || tie_later)) {
        best_entry = &entry;
        best = value;
        best_workload = w.fields.at("workload");
      }
    }
  }
  if (best_entry == nullptr) {
    return std::unexpected("no valid result on this host has " + row.source);
  }
  const std::string path = "results/" + row.host + "/" + best_entry->name;
  const double value = best / row.scale;
  Evaluated out;
  out.measured = measured_text(row, value) + " (`" + best_workload + "`)";
  out.host = host_cell(row.host, path, hosts);
  out.verdict = verdict(row, value);
  out.value = value;
  out.how = "the largest `" + row.source + "` of any valid AAD section on the host, divided by " +
            format("%g", row.scale);
  out.commit = short_commit(best_entry->file.required("commit"));
  out.entry = best_entry;
  return out;
}

struct FoundCell {
  const ResultsEntry* entry = nullptr;
  const ReportTable* table = nullptr;
};

// The latest run on the host, by run_started_at, of a result that has report section `name`.
// Two at that latest time is refused, as for a workload; a tie between earlier runs is not.
std::expected<FoundCell, std::string> find_report(const HostFiles& host, std::string_view name) {
  FoundCell found;
  bool tied = false;
  for (const ResultsEntry& entry : host.results) {
    const auto table = std::ranges::find(entry.reports, name, &ReportTable::name);
    if (table == entry.reports.end() || entry.file.required("claim") != "result") {
      continue;
    }
    const std::string_view started = entry.file.required("run_started_at");
    if (found.entry != nullptr && found.entry->file.required("run_started_at") == started) {
      tied = true;
    } else if (found.entry == nullptr || found.entry->file.required("run_started_at") < started) {
      found = {.entry = &entry, .table = &*table};
      tied = false;
    }
  }
  if (found.entry == nullptr) {
    return std::unexpected("no result on this host has report section " + std::string(name));
  }
  if (tied) {
    return std::unexpected("two runs of report section " + std::string(name) + " started at " +
                           std::string(found.entry->file.required("run_started_at")));
  }
  return found;
}

// One number cell of one report section: detail is "<row key>/<column>".
std::expected<Evaluated, std::string> evaluate_report_cell(const HeadlineRow& row,
                                                           const HostFiles& host,
                                                           const Hosts& hosts) {
  auto found = find_report(host, row.source);
  if (!found) {
    return std::unexpected(found.error());
  }
  const ReportTable& table = *found->table;
  if (std::ranges::find(table.targets, row.id) == table.targets.end()) {
    return std::unexpected("report section " + row.source + "'s targets do not name " + row.id);
  }
  const std::vector<std::string_view> parts = split(row.detail, '/');
  const ReportRow* entry = table.row(parts.front());
  const auto column = table.column(parts.back());
  if (entry == nullptr || !column) {
    return std::unexpected("report section " + row.source + " has no cell " + row.detail);
  }
  const auto number = read_number_cell(table.columns[*column], entry->cells[*column]);
  if (!number) {
    return std::unexpected("report cell " + row.detail + " of " + row.source + " is not a number");
  }
  const double value = *number / row.scale;
  const std::string path = "results/" + row.host + "/" + found->entry->name;
  Evaluated out;
  out.measured = measured_text(row, value);
  out.host = host_cell(row.host, path, hosts);
  out.verdict = verdict(row, value);
  out.value = value;
  out.how = "`" + std::string(parts.back()) + "` of row `" + std::string(parts.front()) +
            "` in report section `" + row.source + "`" + (table.timing ? ", a timing," : "") +
            " of the latest result on the host" +
            (row.scale == 1.0 ? std::string() : ", divided by " + format("%g", row.scale));
  out.commit = short_commit(found->entry->file.required("commit"));
  out.entry = found->entry;
  out.uses_chain = table.uses_chain;
  return out;
}

using Runs = std::map<std::string, MeasuredRun, std::less<>>;

std::expected<Evaluated, std::string> evaluate_oracle_run(const HeadlineRow& row,
                                                          const MeasuredRun& run,
                                                          const Hosts& hosts) {
  if (run.commit.empty()) {
    return std::unexpected(row.source + " names no commit it ran at (a `run at commit` comment)");
  }
  const std::string total = std::to_string(run.rows.size());
  std::string failures;
  for (const MeasuredRow& r : run.rows) {
    if (r.verdict != "pass") {
      failures += (failures.empty() ? "" : ", ") + r.id;
    }
  }
  const std::size_t failed = run.rows.size() - run.passed;
  Evaluated out;
  out.target = "Oracle plan, " + row.id + ": all " + total +
               " registered comparisons pass the tolerance rule (`BENCHMARKS.md` section 10)";
  out.measured = std::to_string(run.passed) + " of " + total + " pass";
  out.host = host_cell(row.host, row.source, hosts);
  out.verdict = failed == 0 ? std::string("met") : std::to_string(failed) + " failed: " + failures;
  out.how = "rows with verdict `pass`, of the file's rows";
  out.commit = short_commit(run.commit);
  return out;
}

// Whether `text` holds `words` with no letter or digit just before or after.
bool holds_words(std::string_view text, std::string_view words) {
  for (std::size_t at = text.find(words); !words.empty() && at != std::string_view::npos;
       at = text.find(words, at + 1)) {
    const std::size_t end = at + words.size();
    if ((at == 0 || !is_alnum(text[at - 1])) && (end == text.size() || !is_alnum(text[end]))) {
      return true;
    }
  }
  return false;
}

std::expected<Evaluated, std::string> evaluate(const HeadlineRow& row, const Hosts& hosts,
                                               const Runs& runs, std::string_view benchmarks) {
  if (row.kind == kOracleRunKind) {
    return evaluate_oracle_run(row, runs.at(row.source), hosts);
  }
  const auto heading = target_heading(benchmarks, row.id);
  if (!heading) {
    return std::unexpected("BENCHMARKS.md has no heading for " + row.id);
  }
  if (!heading->contains(row.target_text)) {
    return std::unexpected("the heading of " + row.id + " does not say " + row.target_text);
  }
  if (const auto source = source_line(benchmarks, row.id);
      !row.bar_source.empty() && (!source || !holds_words(*source, row.bar_source))) {
    return std::unexpected("the bar source `" + row.bar_source +
                           "` is not in the \"Source:\" line "
                           "under " +
                           row.id + "'s heading");
  }
  const auto host = hosts.find(row.host);
  if (host == hosts.end()) {
    return std::unexpected("no results files for host " + row.host);
  }
  std::expected<Evaluated, std::string> out;
  if (row.kind == "largest") {
    out = evaluate_largest(row, host->second, hosts);
  } else if (row.kind == kReportCellKind) {
    out = evaluate_report_cell(row, host->second, hosts);
  } else {
    out = evaluate_workload(row, host->second, hosts);
  }
  if (out) {
    out->target = *heading;
  }
  return out;
}

// --- rendering ---

// "a", "a and b", "a, b and c".
std::string joined(const std::vector<std::string>& items) {
  std::string out;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i > 0) {
      out += i + 1 == items.size() ? " and " : ", ";
    }
    out += items[i];
  }
  return out;
}

// Which rows were measured at which commit, each commit from the row's own source file, in the
// order the rows first name them.
std::string commits_note(const std::vector<HeadlineRow>& rows,
                         const std::vector<Evaluated>& cells) {
  std::vector<std::pair<std::string, std::vector<std::string>>> commits;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const std::string name =
        rows[i].kind == kOracleRunKind ? "the oracle plan's " + rows[i].id : rows[i].id;
    auto at = std::ranges::find(commits, cells[i].commit,
                                &std::pair<std::string, std::vector<std::string>>::first);
    if (at == commits.end()) {
      commits.push_back({cells[i].commit, {}});
      at = commits.end() - 1;
    }
    if (std::ranges::find(at->second, name) == at->second.end()) {
      at->second.push_back(name);
    }
  }
  if (commits.size() == 1) {
    return " Every row was measured at commit `" + commits.front().first +
           "`, as its source file says.";
  }
  std::string out = " Each row's commit, as its source file says:";
  std::string_view separator = " ";
  for (const auto& [commit, names] : commits) {
    out += separator;
    out += '`';
    out += commit;
    out += "` for ";
    out += joined(names);
    separator = "; ";
  }
  return out + ".";
}

// Which rows came from which run, with the run's conditions, and which rows' runs no row of
// results/run_conditions.csv covers. An oracle run has no results file and is left out.
std::string conditions_note(const std::vector<HeadlineRow>& rows,
                            const std::vector<Evaluated>& cells, const Conditions& conditions) {
  std::vector<std::pair<const RunConditions*, std::vector<std::string>>> runs;
  std::vector<std::string> uncovered;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (cells[i].entry == nullptr) {
      continue;
    }
    const RunConditions* run = run_of(*cells[i].entry, rows[i].host, conditions);
    std::vector<std::string>* names = &uncovered;
    if (run != nullptr) {
      auto at = std::ranges::find(
          runs, run, &std::pair<const RunConditions*, std::vector<std::string>>::first);
      if (at == runs.end()) {
        runs.push_back({run, {}});
        at = runs.end() - 1;
      }
      names = &at->second;
    }
    if (std::ranges::find(*names, rows[i].id) == names->end()) {
      names->push_back(rows[i].id);
    }
  }
  constexpr std::string_view kFile = "[`results/run_conditions.csv`](results/run_conditions.csv)";
  std::string out;
  if (!runs.empty()) {
    out += " Each row's run and its conditions, from " + std::string(kFile) + ":";
    std::string_view separator = " ";
    for (const auto& [run, names] : runs) {
      out += std::string(separator) + cell(run->run) + " on `" + run->host + "` (" +
             cell(run->conditions) + ") for " + joined(names);
      separator = "; ";
    }
    out += '.';
  }
  if (!uncovered.empty()) {
    out += " No row of " + std::string(kFile) + " covers the " +
           (uncovered.size() == 1 ? "run of " : "runs of ") + joined(uncovered) +
           (uncovered.size() == 1 ? ": what ran beside it" : ": what ran beside each") +
           " is only what its file's header records.";
  }
  return out;
}

// What an oracle run's row rests on: the committed file, counted as it stands.
std::string oracle_note(const std::vector<HeadlineRow>& rows, const std::vector<Evaluated>& cells) {
  std::string out;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i].kind != kOracleRunKind) {
      continue;
    }
    out += " The oracle plan's " + rows[i].id + " is " + cells[i].measured + ", counted from `" +
           rows[i].source +
           "` as committed, which records one run; no check reruns that run, so its figures "
           "are held by that file alone.";
  }
  return out;
}

std::string hosts_note(const std::vector<HeadlineRow>& rows, const std::vector<Evaluated>& cells,
                       const Hosts& hosts, const Conditions& conditions) {
  std::set<std::string, std::less<>> labels;
  bool any_chain = false;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    labels.insert(rows[i].host);
    any_chain = any_chain || cells[i].uses_chain;
  }
  std::string out = "Hosts:";
  std::string separator = " ";
  for (const std::string& label : labels) {
    const auto found = hosts.find(label);
    if (found == hosts.end() || found->second.results.empty()) {
      continue;
    }
    const ResultsFile& file = found->second.results.front().file;
    out += separator;
    out +=
        "`" + label + "` is " + cell(file.required("cpu_model")) + " on " + os_name(found->second);
    separator = "; ";
  }
  out +=
      ". Each row's host cell links its source file. A results file's header records the "
      "pinning, compiler and flags.";
  if (any_chain) {
    out +=
        " A row from a report section derived from the option chain keeps the chain's terms; "
        "the attribution is in [NOTICE](NOTICE) and beside the section in RESULTS.md.";
  }
  return out + conditions_note(rows, cells, conditions) + commits_note(rows, cells) +
         oracle_note(rows, cells) + "\n";
}

// A host's name for the reader.
std::string machine_name(std::string_view host) {
  if (host == "linux-zen1") {
    return "Zen 1";
  }
  return host == "mac-m4max" ? "M4 Max" : std::string(host);
}

// A measured cell's figure without its label: "2.18", "1.23 bp of F", "145 of 147 pass".
std::string figure_of(const HeadlineRow& row, const Evaluated& e) {
  const std::size_t label =
      row.label.empty() ? std::string::npos : e.measured.find(" " + row.label);
  return label == std::string::npos ? e.measured : e.measured.substr(0, label);
}

// "met", or "missed, by 0.47": the verdict cell's outcome and margin.
std::string outcome_of(const Evaluated& e) {
  if (e.verdict.starts_with("met")) {
    return "met";
  }
  return e.verdict;
}

// The rows the spec puts on the README's first screen, in its order, all of one machine, which
// the line above the table names: what, the source's bar and whose, the figure linked to its
// file, the outcome.
std::string first_screen(const std::vector<HeadlineRow>& rows,
                         const std::vector<Evaluated>& cells) {
  std::map<std::size_t, std::size_t> places;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i].screen > 0) {
      places[rows[i].screen] = i;
    }
  }
  const std::string& host = rows[places.begin()->second].host;
  std::string out = "Every figure in this table is from " + machine_name(host) +
                    ", and each links its results file.\n\n"
                    "| what | the source's bar | measured | verdict |\n|---|---|---|---|\n";
  for (const auto& [place, i] : places) {
    const HeadlineRow& row = rows[i];
    const std::string& link = cells[i].host;
    const std::size_t open = link.find("](");
    const std::string path = link.substr(open + 2, link.find(')', open) - open - 2);
    const std::string bar = row.kind == kOracleRunKind
                                ? "every comparison within its bound, set before the run"
                                : cell(row.target_text) + ", " + cell(row.bar_source);
    out += "| ";
    out += cell(row.reader_text);
    out += " | ";
    out += bar;
    out += " | [";
    out += cell(figure_of(row, cells[i]));
    out += "](";
    out += path;
    out += ')';
    out += cell(cells[i].unsteady);
    out += " | ";
    out += cell(outcome_of(cells[i]));
    out += " |\n";
  }
  return out;
}

std::string headline_table(const std::vector<Evaluated>& cells, bool sources) {
  std::string out = sources ? "| target | measured | host | verdict | computed as |\n"
                              "|---|---|---|---|---|\n"
                            : "| target | measured | host | verdict |\n|---|---|---|---|\n";
  for (const Evaluated& e : cells) {
    out += "| " + cell(e.target) + " | " + cell(e.measured) + " | " + e.host + " | " +
           cell(e.verdict) + (sources ? " | " + cell(e.how) : std::string()) + " |\n";
  }
  return out;
}

std::string run_value(const MeasuredRun& run, const std::string& id) {
  const auto row = std::ranges::find(run.rows, id, &MeasuredRow::id);
  if (row == run.rows.end()) {
    return "| - | - | - | - | not run ";
  }
  return "| " + row->estimate + " | " + row->reference + " | " + row->se + " | " + row->bound +
         " | " + row->verdict + " ";
}

std::string measured_runs_section(const HeadlineSpec& spec, const Runs& runs, const Hosts& hosts) {
  std::string out =
      "## Oracle plan: measured runs\n\n"
      "Each run judges the registered comparisons of `references/comparison_plan.csv` by the "
      "tolerance rule of `BENCHMARKS.md` section 10: bound = b + critical x SE. The runs stand "
      "side by side; none replaces another.\n\n"
      "| run | file | host | rows | passed | failed |\n|---|---|---|---|---|---|\n";
  for (const HeadlineRow& row : spec.measured_runs) {
    const MeasuredRun& run = runs.at(row.source);
    const auto host = hosts.find(row.host);
    const std::string os = host == hosts.end() ? std::string() : os_name(host->second);
    out += "| " + cell(row.id) + " | " + link(row.source) + " | " + row.host +
           (os.empty() ? "" : ", " + os) + " | " + std::to_string(run.rows.size()) + " | " +
           std::to_string(run.passed) + " | " + std::to_string(run.rows.size() - run.passed) +
           " |\n";
  }
  // An indented code block, so the header's lines and symbols reach the reader as written.
  for (const HeadlineRow& row : spec.measured_runs) {
    out += "\nThe header of " + cell(row.id) + ", `" + row.source + "`:\n\n";
    for (const std::string& comment : runs.at(row.source).comments) {
      out += "    " + comment + "\n";
    }
  }
  // Every id once, in the order of the last run that has it first.
  std::vector<std::string> ids;
  std::set<std::string, std::less<>> seen;
  for (const HeadlineRow& row : spec.measured_runs | std::views::reverse) {
    for (const MeasuredRow& r : runs.at(row.source).rows) {
      if (seen.insert(r.id).second) {
        ids.push_back(r.id);
      }
    }
  }
  out += "\n| id";
  std::string rule = "|---";
  for (const HeadlineRow& row : spec.measured_runs) {
    for (const std::string_view column : {"estimate", "reference", "SE", "bound", "verdict"}) {
      out += " | " + cell(row.id) + " " + std::string(column);
      rule += "|---";
    }
  }
  out += " |\n" + rule + "|\n";
  for (const std::string& id : ids) {
    out += "| " + cell(id) + " ";
    for (const HeadlineRow& row : spec.measured_runs) {
      out += run_value(runs.at(row.source), id);
    }
    out += "|\n";
  }
  return out;
}

// The first and last start of the host's files in the run's span, those in replaced/ among them.
std::pair<std::string, std::string> span_starts(const HostFiles& host, const RunConditions& run) {
  std::string first;
  std::string last;
  for (const auto* group : {&host.results, &host.replaced}) {
    for (const ResultsEntry& e : *group) {
      if (in_span(e, run)) {
        const std::string started(e.file.required("run_started_at"));
        first = first.empty() || started < first ? started : first;
        last = std::max(last, started);
      }
    }
  }
  return {first, last};
}

// The host's runs from results/run_conditions.csv, each with the times its files started and its
// conditions, and a line for files that no row covers.
std::string runs_table(std::string_view label, const HostFiles& host,
                       const Conditions& conditions) {
  std::string rows;
  for (const RunConditions& run : conditions) {
    if (run.host != label) {
      continue;
    }
    const auto [first, last] = span_starts(host, run);
    const std::size_t replaced = count_in_span(host.replaced, run);
    std::string files = std::to_string(run.files);
    if (replaced > 0) {
      files += " (" + std::to_string(replaced) + " replaced)";
    }
    for (const std::string& part : {cell(run.run), files, first, last, cell(run.conditions)}) {
      rows += "| ";
      rows += part;
      rows += ' ';
    }
    rows += "|\n";
  }
  const bool uncovered = std::ranges::any_of(
      host.results, [&](const ResultsEntry& e) { return run_of(e, label, conditions) == nullptr; });
  std::string out = "### Runs\n\n";
  if (!rows.empty()) {
    out +=
        "| run | files | first started (UTC) | last started (UTC) | conditions |\n"
        "|---|---|---|---|---|\n" +
        rows + (uncovered ? "\n" : "");
  }
  if (uncovered) {
    out +=
        "No row of `results/run_conditions.csv` covers a file of this host whose run is `-` in "
        "the files table: what ran beside it is only what its header records.\n";
  }
  return out + "\n";
}

std::string files_table(std::string_view label, const HostFiles& host,
                        const Conditions& conditions) {
  std::string out =
      "### Files\n\n| file | claim | commit | started (UTC) | run | OS | CPU | pinning |\n"
      "|---|---|---|---|---|---|---|---|\n";
  for (const ResultsEntry& e : host.results) {
    const ResultsFile& f = e.file;
    const RunConditions* run = run_of(e, label, conditions);
    out += "| " + file_link(label, e.name) + " | " + cell(f.required("claim")) + " | `" +
           short_commit(f.required("commit")) + "` | " + cell(f.required("run_started_at")) +
           " | " + (run == nullptr ? std::string("-") : cell(run->run)) + " | " +
           cell(f.required("os")) + " | " + cell(f.required("cpu_model")) + " | " +
           cell(f.required("pinning_state")) + ", CPUs " + cell(f.required("pinned_cpus")) + " |\n";
  }
  if (host.faults.empty()) {
    return out;
  }
  out +=
      "\n### Fault-injection reports\n\nEach plants one bug at a time and records whether its "
      "check caught it. A fault marked for another system is not run on this one, and is "
      "counted apart from the faults run. The manifest has grown since; `docs/NOTES.md` has the "
      "later runs.\n\n"
      "| file | commit | time (UTC) | faults run | for another system, not run | scope | summary "
      "|\n|---|---|---|---|---|---|---|\n";
  for (const FaultEntry& e : host.faults) {
    const auto& h = e.report.header;
    const auto scope = h.find("scope");
    out += "| " + file_link(label, e.name) + " | `" + short_commit(h.at("commit")) + "` | " +
           cell(h.at("utc_time")) + " | " + std::to_string(e.report.run()) + " | " +
           std::to_string(e.report.other_system()) + " | " +
           (scope == h.end() ? std::string("absent") : cell(scope->second)) + " | " +
           cell(e.report.summary) + " |\n";
  }
  return out;
}

bool cites_workload(const VerdictRow& row, const HostFiles& host, std::string_view workload) {
  return row.basis == "files" && std::ranges::any_of(row.files, [&](const std::string& path) {
           const auto entry = std::ranges::find(host.results, path.substr(path.rfind('/') + 1),
                                                &ResultsEntry::name);
           return entry != host.results.end() &&
                  std::ranges::any_of(entry->workloads, [workload](const AadWorkload& w) {
                    return w.fields.at("workload") == workload;
                  });
         });
}

// The targets, first seen first, of the host's rows that are not waiting and cite a file of the
// workload.
std::vector<std::string> citing_targets(std::string_view label, const HostFiles& host,
                                        const std::vector<VerdictRow>& rows,
                                        std::string_view workload) {
  std::vector<std::string> citing;
  for (const VerdictRow& row : rows) {
    if (row.host == label && !is_waiting(row) && cites_workload(row, host, workload) &&
        std::ranges::find(citing, row.target) == citing.end()) {
      citing.push_back(row.target);
    }
  }
  return citing;
}

std::string waiting_note(std::string_view label, const VerdictRow& waiting,
                         const std::vector<std::string>& citing) {
  std::string out = "No figure of " + waiting.target + " is published from this table: ";
  out += waiting.target + " waits for a run on `" + std::string(label) + "` (";
  out += waiting.condition.empty() ? "" : cell(waiting.condition) + "; ";
  out += "see [Verdicts](#verdicts)).";
  if (!citing.empty()) {
    out += " The table stands for " + joined(citing) + ", whose verdict rows cite its file.";
  }
  return out;
}

// A note for each AAD workload of the host whose targets name a target that waits there for a
// run: no figure of that target is published from the workload's tables, which stand for the
// targets whose verdict rows cite a file of the workload.
std::map<std::string, std::string, std::less<>> waiting_notes(std::string_view label,
                                                              const HostFiles& host,
                                                              const std::vector<VerdictRow>& rows) {
  std::map<std::string, std::string, std::less<>> notes;
  for (const VerdictRow& waiting : rows) {
    if (waiting.host != label || !is_waiting(waiting)) {
      continue;
    }
    for (const ResultsEntry& entry : host.results) {
      for (const AadWorkload& w : entry.workloads) {
        const std::string& name = w.fields.at("workload");
        if (names_target(w.fields.at("targets"), waiting.target) && !notes.contains(name)) {
          notes[name] = waiting_note(label, waiting, citing_targets(label, host, rows, name));
        }
      }
    }
  }
  return notes;
}

// The note of a row that states no verdict, word for word from results/verdicts.csv, as it stands
// under the heading of an AAD workload, and after it `unsteady`, the part of the row's note in the
// verdicts table that names each unsteady row of a file it cites with its mark (unsteady_notes),
// if there is one. `note` is the note as the verdicts table publishes it, its marks after their
// figures (UnsteadyNotes::notes), if it has any.
std::string none_row_note(std::string_view label, const VerdictRow& row,
                          std::string_view unsteady = {}, std::string_view note = {}) {
  std::string out =
      "The note of " + row.target + "'s verdict row on `" + std::string(label) +
      "` ([Verdicts](#verdicts)): " + (note.empty() ? cell(row.note) : std::string(note));
  if (!unsteady.empty()) {
    if (out.ends_with('.')) {
      out.pop_back();
    }
    out += "; " + std::string(unsteady);
  }
  if (!out.ends_with('.')) {
    out += '.';
  }
  return out;
}

// What unsteady_notes gives the verdict rows that cite a file with an unsteady row: the part of
// each one's note that names each such row with its mark (`parts`); the note of each whose note
// is copied under a workload's heading (note_is_copied), as the verdicts table and the copies
// publish it, each such row's mark directly after its time (`notes`, marked_note); and those
// marks, each once for each note it is put in (`marks`).
struct UnsteadyNotes {
  std::map<const VerdictRow*, std::string> parts;
  std::map<const VerdictRow*, std::string> notes;
  std::vector<std::string> marks;
};

// Whether the note of `row` is copied under the heading of an AAD workload of `host`
// (host_workload_notes): it states no verdict, has a note, and cites a file of a workload whose
// targets name its target.
bool note_is_copied(const VerdictRow& row, const HostFiles& host) {
  if (row.verdict != "none" || row.note.empty()) {
    return false;
  }
  return std::ranges::any_of(host.results, [&](const ResultsEntry& entry) {
    return std::ranges::any_of(entry.workloads, [&](const AadWorkload& w) {
      return names_target(w.fields.at("targets"), row.target) &&
             cites_workload(row, host, w.fields.at("workload"));
    });
  });
}

// The text of `row` in `by`, or empty.
std::string_view text_of(const std::map<const VerdictRow*, std::string>& by,
                         const VerdictRow& row) {
  const auto found = by.find(&row);
  return found == by.end() ? std::string_view{} : std::string_view(found->second);
}

// The notes of the host's AAD workloads: the waiting notes, then, under each workload whose
// targets name the target of a row of the host that states no verdict and cites a file of the
// workload, that row's note as the verdicts table publishes it, with the marks of the unsteady
// rows of the files it cites (`unsteady`, by row) after it as the verdicts table gives them.
std::map<std::string, std::string, std::less<>> host_workload_notes(
    std::string_view label, const HostFiles& host, const std::vector<VerdictRow>& rows,
    const UnsteadyNotes& unsteady) {
  std::map<std::string, std::string, std::less<>> notes = waiting_notes(label, host, rows);
  for (const VerdictRow& row : rows) {
    if (row.host != label || row.verdict != "none" || row.note.empty()) {
      continue;
    }
    const std::string line =
        none_row_note(label, row, text_of(unsteady.parts, row), text_of(unsteady.notes, row));
    for (const ResultsEntry& entry : host.results) {
      for (const AadWorkload& w : entry.workloads) {
        const std::string& name = w.fields.at("workload");
        if (!names_target(w.fields.at("targets"), row.target) || !cites_workload(row, host, name)) {
          continue;
        }
        std::string& note = notes[name];
        if (note.contains(line)) {
          continue;
        }
        if (!note.empty()) {
          note += "\n\n";
        }
        note += line;
      }
    }
  }
  return notes;
}

// That no table the generator writes and no figure or verdict row it checks reads `what`, though
// a line written by hand may cite it or quote a figure from it, and that no time in it is a
// published timing.
std::string unread_words(const std::string& what, bool one) {
  const std::string it = one ? "it" : "them";
  return " No table the generator writes and no figure or verdict row it checks reads " + what +
         ", though a line written by hand may cite " + it + " or quote a figure from " + it +
         ", and no time in " + it + " is a published timing; ";
}

// What a folder's line says of the files the pages read: each with its link and what reads it
// (`read`), and of the `others`, that nothing the generator writes or checks reads them.
std::string read_clause(const std::vector<std::string>& read, std::size_t others) {
  if (read.empty()) {
    return unread_words("them", false);
  }
  std::string out = " The pages read " +
                    (others == 0 ? std::string(read.size() == 1 ? "it" : "every one of them")
                                 : std::to_string(read.size()) + " of them") +
                    ": ";
  for (std::size_t i = 0; i < read.size(); ++i) {
    out += (i == 0 ? "" : "; ") + read[i];
  }
  out += '.';
  if (others == 0) {
    return out + " ";
  }
  return out + unread_words("the other " + std::to_string(others), others == 1);
}

// One line per folder of a host: what it holds; each of its files the pages read, with what reads
// it (`reads`: every file the pages take words or figures from, by path); that nothing the
// generator writes or checks reads the others; and where it is explained. A folder counted with
// fewer files than the pages read of it is refused.
std::expected<std::string, std::string> folders_note(std::string_view label, const HostFiles& host,
                                                     const FileReads& reads) {
  std::string out;
  for (const FolderNote& folder : host.folders) {
    const std::string at = "results/" + std::string(label) + "/" + folder.name + "/";
    std::vector<std::string> read;
    for (auto r = reads.lower_bound(at); r != reads.end() && r->first.starts_with(at); ++r) {
      read.push_back("[" + r->first.substr(at.size()) + "](" + r->first + "), for " + r->second);
    }
    if (read.size() > folder.files) {
      return std::unexpected(at + ": the pages read " + count_of(read.size(), "file") +
                             " of it, and it holds " + std::to_string(folder.files));
    }
    const std::size_t others = folder.files - read.size();
    out += "\n`" + at + "` holds " + std::to_string(folder.files) +
           (folder.files == 1 ? " file: " : " files: ") + folder.what + "." +
           read_clause(read, others) + link(folder.explained) + " explains them.\n";
  }
  return out;
}

// --- results/registrations.csv: the registration each registered run's file answers ---

constexpr std::string_view kRegistrationsHeader = "host,files,registration";

// One row: a host, a file's name or a pattern of names ('*' any run of characters), and the text
// of a heading of docs/REGISTERED-RUNS.md, the rest of the line.
struct Registration {
  std::size_t line = 0;
  std::string host;
  std::string files;
  std::string heading;
};

// Whether `name` matches `pattern`, in which '*' stands for any run of characters.
bool matches(std::string_view pattern, std::string_view name) {
  std::size_t p = 0;
  std::size_t n = 0;
  std::size_t star = std::string_view::npos;
  std::size_t resume = 0;
  while (n < name.size()) {
    if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      resume = n;
    } else if (p < pattern.size() && pattern[p] == name[n]) {
      ++p;
      ++n;
    } else if (star != std::string_view::npos) {
      p = star + 1;
      n = ++resume;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') {
    ++p;
  }
  return p == pattern.size();
}

std::expected<Registration, std::string> parse_registration_row(std::string_view line) {
  const std::size_t first = line.find(',');
  const std::size_t second =
      first == std::string_view::npos ? std::string_view::npos : line.find(',', first + 1);
  if (second == std::string_view::npos) {
    return std::unexpected("a row is host,files,registration");
  }
  Registration row{.line = 0,
                   .host = std::string(line.substr(0, first)),
                   .files = std::string(line.substr(first + 1, second - first - 1)),
                   .heading = std::string(line.substr(second + 1))};
  if (std::ranges::find(kHostLabels, row.host) == kHostLabels.end()) {
    return std::unexpected(row.host + " is not a host");
  }
  const bool pattern = !row.files.empty() && std::ranges::all_of(row.files, [](char c) {
    return is_alnum(c) || c == '.' || c == '-' || c == '_' || c == '*';
  });
  if (!pattern) {
    return std::unexpected(row.files + " is not a file's name or a pattern of names");
  }
  if (row.heading.empty()) {
    return std::unexpected("a row names the heading of its registration");
  }
  return row;
}

// Empty text, or text of comments alone, is no row.
std::expected<std::vector<Registration>, std::string> parse_registrations(std::string_view text) {
  std::vector<Registration> rows;
  bool header = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header) {
      if (line != kRegistrationsHeader) {
        return std::unexpected("results/registrations.csv: the header is not " +
                               std::string(kRegistrationsHeader));
      }
      header = true;
      continue;
    }
    auto row = parse_registration_row(line);
    if (!row) {
      return std::unexpected("results/registrations.csv: line " + std::to_string(number) + ": " +
                             row.error());
    }
    row->line = number;
    rows.push_back(std::move(*row));
  }
  return rows;
}

// Each host's registered files, each with the link to its registration's heading.
using RegisteredFiles = std::map<std::string, FileLinks, std::less<>>;

// Whether a page has a heading of exactly this text, at any level.
bool has_heading(std::string_view page, std::string_view heading) {
  return std::ranges::any_of(lines(page), [heading](std::string_view line) {
    return line.starts_with('#') && heading_text(line) == heading;
  });
}

// Gives each file a row matches its link: refused when the page has no such heading, when the row
// matches no results file of its host, when a file is a second row's, and when a file has no AAD
// or report section to carry the line.
std::expected<void, std::string> place_registration(const Registration& row, std::string_view page,
                                                    const Hosts& hosts,
                                                    std::map<std::string, std::size_t>& placed,
                                                    RegisteredFiles& out) {
  const std::string at = "results/registrations.csv: line " + std::to_string(row.line) + ": ";
  if (!has_heading(page, row.heading)) {
    return std::unexpected(at + "docs/REGISTERED-RUNS.md has no heading \"" + row.heading + "\"");
  }
  const std::string anchor = anchor_of(row.heading);
  if (anchor.empty()) {
    return std::unexpected(at + "the heading \"" + row.heading +
                           "\" has a byte outside ASCII, whose anchor is not settled");
  }
  const std::string link = "[" + row.heading + "](docs/REGISTERED-RUNS.md#" + anchor + ")";
  const auto host = hosts.find(row.host);
  const std::string none = at + row.files + " matches no results file of " + row.host;
  if (host == hosts.end()) {
    return std::unexpected(none);
  }
  std::size_t matched = 0;
  for (const ResultsEntry& e : host->second.results) {
    if (!matches(row.files, e.name)) {
      continue;
    }
    ++matched;
    const auto [earlier, fresh] = placed.emplace(row.host + "/" + e.name, row.line);
    if (!fresh) {
      return std::unexpected(at + e.name + " is registered by line " +
                             std::to_string(earlier->second) + " already");
    }
    if (e.workloads.empty() && e.reports.empty()) {
      return std::unexpected(at + e.name + " has no AAD or report section to carry the link");
    }
    out[row.host].emplace_back(e.file, link);
  }
  if (matched == 0) {
    return std::unexpected(none);
  }
  return {};
}

std::expected<RegisteredFiles, std::string> registered_files(const DocsInputs& inputs,
                                                             const Hosts& hosts) {
  const auto rows = parse_registrations(inputs.registrations);
  if (!rows) {
    return std::unexpected(rows.error());
  }
  RegisteredFiles out;
  std::map<std::string, std::size_t> placed;
  for (const Registration& row : *rows) {
    if (auto done = place_registration(row, inputs.registered_runs, hosts, placed, out); !done) {
      return std::unexpected(done.error());
    }
  }
  return out;
}

// A generated section links a registration and says nothing of prediction: the result is the
// run's word, and whether it was predicted is the registration's to say.
std::expected<void, std::string> says_no_prediction(std::string_view label,
                                                    std::string_view section) {
  std::string lower(section);
  std::ranges::transform(lower, lower.begin(), ascii_lower);
  for (const std::string_view words : {"as predicted", "as registered", "the prediction held"}) {
    if (lower.contains(words)) {
      return std::unexpected("the section of " + std::string(label) + " says \"" +
                             std::string(words) +
                             "\": a generated section links a registration and says nothing of "
                             "prediction");
    }
  }
  return {};
}

// --- results/remeasure-notes.csv: the note on every published row of a binary measured again ---

// A results file is aadp_bench_simd's when its header has all three of these keys, which
// bench/simd_bench.cpp writes; a file with some and not all of them is refused.
constexpr std::array<std::string_view, 3> kSimdBenchKeys = {"simd_lane_widths_timed",
                                                            "simd_lane_ceiling", "simd_check"};
constexpr std::string_view kSimdBenchSource = "bench/simd_bench.cpp";
constexpr std::string_view kNotesHeader = "host,form,source,names,reads,registration";
constexpr std::string_view kSourcesHeader = "path,class,measured,pinned,rule,lines,sha256,why";
constexpr std::string_view kPending = "remeasure-pending";

std::size_t simd_bench_keys(const ResultsFile& file) {
  return static_cast<std::size_t>(std::ranges::count_if(
      kSimdBenchKeys, [&file](std::string_view key) { return file.value(key).has_value(); }));
}

bool is_simd_bench(const ResultsFile& file) {
  return simd_bench_keys(file) == kSimdBenchKeys.size();
}

std::expected<void, std::string> check_simd_bench_keys(const Hosts& hosts) {
  for (const auto& [label, host] : hosts) {
    for (const ResultsEntry& e : host.results) {
      const std::size_t keys = simd_bench_keys(e.file);
      if (keys != 0 && keys != kSimdBenchKeys.size()) {
        return std::unexpected("results/" + label + "/" + e.name + " has " + std::to_string(keys) +
                               " of the three header keys of an aadp_bench_simd file "
                               "(simd_lane_widths_timed, simd_lane_ceiling, simd_check), not all "
                               "three");
      }
    }
  }
  return {};
}

// A row of scripts/measured_sources.csv, as far as the note reads it.
struct SourceRow {
  std::string path;
  std::string kind;
  std::string measured;
  std::string pinned;
  std::string run;                 // a pending row's registered run
  std::vector<std::string> waits;  // the hosts a pending row waits for
};

// A pending row's why is exactly "registered run <n>; waits for: <host> ...".
std::expected<void, std::string> read_pending_why(std::string_view why, SourceRow& row) {
  constexpr std::string_view kRun = "registered run ";
  constexpr std::string_view kWaits = "; waits for: ";
  const std::size_t at = why.find(kWaits);
  if (!why.starts_with(kRun) || at == std::string_view::npos) {
    return std::unexpected(row.path + "'s why is not \"registered run <n>; waits for: <hosts>\"");
  }
  row.run = std::string(why.substr(kRun.size(), at - kRun.size()));
  for (const std::string_view host : split(why.substr(at + kWaits.size()), ' ')) {
    if (!host.empty()) {
      row.waits.emplace_back(host);
    }
  }
  if (row.run.empty() || !std::ranges::all_of(row.run, is_digit) || row.waits.empty()) {
    return std::unexpected(row.path + "'s why names no run or no host");
  }
  return {};
}

std::expected<std::vector<SourceRow>, std::string> parse_sources(std::string_view text) {
  std::vector<SourceRow> rows;
  bool header = false;
  for (const std::string_view line : lines(text)) {
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header) {
      if (line != kSourcesHeader) {
        return std::unexpected("scripts/measured_sources.csv: the header is not " +
                               std::string(kSourcesHeader));
      }
      header = true;
      continue;
    }
    const std::vector<std::string_view> f = split(line, ',');
    if (f.size() < 8) {
      return std::unexpected("scripts/measured_sources.csv: a row has fewer than 8 fields: " +
                             std::string(line));
    }
    SourceRow row{.path = std::string(f[0]),
                  .kind = std::string(f[1]),
                  .measured = std::string(f[2]),
                  .pinned = std::string(f[3]),
                  .run = std::string(),
                  .waits = {}};
    if (row.kind == kPending) {
      if (auto read = read_pending_why(
              line.substr(static_cast<std::size_t>(f[7].data() - line.data())), row);
          !read) {
        return std::unexpected("scripts/measured_sources.csv: " + read.error());
      }
    }
    rows.push_back(std::move(row));
  }
  return rows;
}

// One row of results/remeasure-notes.csv: on a host, the rows of the source's binary whose
// benchmark names it lists (or every name no other row of the host lists, for "*") carry the
// note of its form. reads is the committed file the words read figures from, "-" for none.
struct NoteRule {
  std::size_t line = 0;
  std::string host;
  std::string form;
  std::string source;
  std::vector<std::string> names;
  std::string reads;
  std::string registration;
};

constexpr std::array<std::string_view, 4> kNoteForms = {"call", "other", "vectorised", "replaced"};

// The paths the rows of the list read, for the docs tool to read beside it.
std::vector<std::string> paths_read(std::string_view text) {
  std::vector<std::string> out;
  for (const std::string_view line : lines(text)) {
    const std::vector<std::string_view> f = split(line, ',');
    if (!line.starts_with('#') && f.size() >= 6 && f[4] != "-" && f[4] != "reads") {
      out.emplace_back(f[4]);
    }
  }
  return out;
}

std::expected<NoteRule, std::string> parse_note_row(std::string_view line) {
  const std::vector<std::string_view> f = split(line, ',');
  if (f.size() < 6) {
    return std::unexpected("a row is " + std::string(kNotesHeader));
  }
  const auto heading = static_cast<std::size_t>(f[5].data() - line.data());
  NoteRule rule{.line = 0,
                .host = std::string(f[0]),
                .form = std::string(f[1]),
                .source = std::string(f[2]),
                .names = {},
                .reads = std::string(f[4]),
                .registration = std::string(line.substr(heading))};
  if (std::ranges::find(kHostLabels, rule.host) == kHostLabels.end()) {
    return std::unexpected(rule.host + " is not a host");
  }
  if (std::ranges::find(kNoteForms, rule.form) == kNoteForms.end()) {
    return std::unexpected(rule.form + " is not a form: call, other, vectorised or replaced");
  }
  if (rule.source != kSimdBenchSource) {
    return std::unexpected(rule.source + " is not the source of a binary the generator knows");
  }
  const auto is_name = [](std::string_view name) {
    return std::ranges::all_of(
        name, [](char c) { return is_alnum(c) || c == '.' || c == '-' || c == '_'; });
  };
  for (const std::string_view name : split(f[3], ' ')) {
    if (!name.empty() && (name == "*" || is_name(name))) {
      rule.names.emplace_back(name);
    } else if (!name.empty()) {
      return std::unexpected(std::string(name) + " is not a benchmark name");
    }
  }
  const bool every = rule.names.size() == 1 && rule.names.front() == "*";
  if (rule.form == kReplacedFolder) {
    if (!every || rule.reads != "-") {
      return std::unexpected("a replaced row names \"*\" and reads nothing");
    }
    return rule;
  }
  if (("/" + rule.reads).contains("/replaced/")) {
    return std::unexpected(rule.reads +
                           " lies under a replaced/ folder, and no note reads a file there");
  }
  if (rule.names.empty() || (rule.form == "other") != every) {
    return std::unexpected("the form other, and it alone, names \"*\"");
  }
  if (rule.form == "vectorised" && rule.reads == "-") {
    return std::unexpected("a vectorised row reads its record");
  }
  if (rule.form == "other" && rule.reads != "-") {
    return std::unexpected("an other row reads nothing");
  }
  return rule;
}

std::expected<std::vector<NoteRule>, std::string> parse_note_rules(std::string_view text) {
  std::vector<NoteRule> rules;
  bool header = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header) {
      if (line != kNotesHeader) {
        return std::unexpected("results/remeasure-notes.csv: the header is not " +
                               std::string(kNotesHeader));
      }
      header = true;
      continue;
    }
    const std::string at = "results/remeasure-notes.csv: line " + std::to_string(number) + ": ";
    auto rule = parse_note_row(line);
    if (!rule) {
      return std::unexpected(at + rule.error());
    }
    rule->line = number;
    if (std::ranges::any_of(rules, [&rule](const NoteRule& r) {
          return r.host == rule->host && r.form == rule->form;
        })) {
      return std::unexpected(at + "a second row of " + rule->form + " on " + rule->host);
    }
    rules.push_back(std::move(*rule));
  }
  return rules;
}

// The marks a host's rows carry: file name -> benchmark name -> mark, and the text of each mark.
struct HostNote {
  std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> marks;
  std::map<std::string, std::string, std::less<>> texts;    // mark -> its words, once a host
  std::map<std::string, std::string, std::less<>> commits;  // mark -> the commit its words name
  std::string replaced;  // the sentence of the host's replaced row, or nothing
  // Each committed file whose words or figures the note takes, by path -> what on the pages
  // reads it; only a file a printed mark's words come from.
  std::map<std::string, std::string, std::less<>> reads;
};

struct Remeasure {
  std::map<std::string, HostNote, std::less<>> hosts;
  std::map<const VerdictRow*, std::string> rows;  // verdict row -> its marks, "(R5a, R5b)"
};

std::string mark_of(const NoteRule& rule) {
  const std::size_t dot = rule.registration.find('.');
  char letter = 'c';
  if (rule.form == "call") {
    letter = 'a';
  } else if (rule.form == "other") {
    letter = 'b';
  }
  return "R" + rule.registration.substr(0, dot) + letter;
}

// A committed summary or record the words read, refused when missing or not the one named.
std::expected<std::vector<ReportTable>, std::string> read_noted(const DocsInputs& inputs,
                                                                const NoteRule& rule,
                                                                std::string_view summary,
                                                                std::string_view commit) {
  const std::string at = "results/remeasure-notes.csv: line " + std::to_string(rule.line) + ": ";
  const auto text = inputs.note_files.find(rule.reads);
  if (text == inputs.note_files.end()) {
    return std::unexpected(at + rule.reads + " is not in the tree");
  }
  const auto file = parse_results_file(text->second);
  const bool named = file.has_value() && file->value("summary") == summary &&
                     (commit.empty() ||
                      (file->value("commit") == commit && file->value("host_label") == rule.host));
  if (!named) {
    return std::unexpected(
        at + rule.reads + " is not the " + std::string(summary) + " file the note reads" +
        (commit.empty() ? "" : " for " + rule.host + " at " + short_commit(commit)));
  }
  auto tables = read_report(*file);
  if (!tables) {
    return std::unexpected(at + rule.reads + ": " + tables.error().detail);
  }
  return *tables;
}

std::expected<std::string, std::string> cell_of(const std::vector<ReportTable>& tables,
                                                std::string_view table, std::string_view row,
                                                std::string_view column) {
  const auto t = std::ranges::find(tables, table, &ReportTable::name);
  const ReportRow* r = t == tables.end() ? nullptr : t->row(row);
  const auto c = t == tables.end() ? std::nullopt : t->column(column);
  if (r == nullptr || !c || *c >= r->cells.size()) {
    return std::unexpected("no cell " + std::string(column) + " of row " + std::string(row) +
                           " in " + std::string(table));
  }
  return r->cells[*c];
}

std::string kernel_words(std::string_view kernel) {
  if (kernel == "inverse-normal") {
    return "the inverse normal";
  }
  return kernel == "normal-cdf" ? "the normal CDF" : std::string(kernel);
}

constexpr std::string_view kJudgedAgain =
    ", and every verdict resting on them is judged again "
    "on the new rows.";

// "the normal CDF moved by 2.60%, within twice its spread of 2.33% by the rule's letter, a spread
// set by the range of its runs with the call": a kernel the summary finds within the rule's bound,
// from its delta, spread and bound_by.
std::expected<std::string, std::string> within_words(const std::vector<ReportTable>& tables,
                                                     std::string_view kernel) {
  const auto delta = cell_of(tables, "simd_call_kernels", kernel, "delta");
  const auto spread = cell_of(tables, "simd_call_kernels", kernel, "spread");
  const auto bound = cell_of(tables, "simd_call_kernels", kernel, "bound_by");
  for (const auto* read : {&delta, &spread, &bound}) {
    if (!*read) {
      return std::unexpected(read->error());
    }
  }
  std::string set_by;
  if (*bound == "indirect-range") {
    set_by = "the range of its runs with the call";
  } else if (*bound == "published-cv") {
    set_by = "the published row's cv";
  } else {
    return std::unexpected("bound_by " + *bound + " of " + std::string(kernel) +
                           " is neither indirect-range nor published-cv");
  }
  return kernel_words(kernel) + " moved by " +
         format("%.2f", 100.0 * std::fabs(parse_number(*delta).value_or(0))) +
         "%, within twice its spread of " +
         format("%.2f", 100.0 * parse_number(*spread).value_or(0)) +
         "% by the rule's letter, a spread set by " + set_by;
}

// "Registered run [1. ...](docs/REGISTERED-RUNS.md#...)": the registration the summary's own
// header names ("registration: docs/REGISTERED-RUNS.md, 1, ..."), linked to its heading.
std::expected<std::string, std::string> summary_registration(const DocsInputs& inputs,
                                                             const NoteRule& rule) {
  constexpr std::string_view kPage = "docs/REGISTERED-RUNS.md, ";
  const auto file = parse_results_file(inputs.note_files.at(rule.reads));
  const std::string_view named = file ? file->required("registration") : std::string_view{};
  const std::string_view number =
      named.starts_with(kPage)
          ? named.substr(kPage.size(), named.find(',', kPage.size()) - kPage.size())
          : std::string_view{};
  const std::string prefix = std::string(number) + ". ";
  for (const std::string_view line : lines(inputs.registered_runs)) {
    const std::string heading =
        line.starts_with('#') ? std::string(heading_text(line)) : std::string();
    if (!number.empty() && heading.starts_with(prefix)) {
      return "Registered run [" + heading + "](docs/REGISTERED-RUNS.md#" + anchor_of(heading) + ")";
    }
  }
  return std::unexpected(rule.reads + " names no registration whose heading " +
                         "docs/REGISTERED-RUNS.md has");
}

// "exp 44.61 against 42.28, ...; by the registered rule exp, log and the inverse normal moved by
// more than twice the spread; the normal CDF moved by ...": each kernel's cycles a value with the
// call and without it, and the rule's outcome, from the summary's table of kernels.
std::expected<std::string, std::string> kernel_figures(const std::vector<ReportTable>& tables) {
  std::vector<std::string> pairs;
  std::vector<std::string> outside;
  std::string within;
  for (const std::string_view kernel : {"exp", "log", "inverse-normal", "normal-cdf"}) {
    const auto with = cell_of(tables, "simd_call_kernels", kernel, "c_indirect");
    const auto without = cell_of(tables, "simd_call_kernels", kernel, "c_scalar_inline");
    const auto inside = cell_of(tables, "simd_call_kernels", kernel, "within");
    for (const auto* read : {&with, &without, &inside}) {
      if (!*read) {
        return std::unexpected(read->error());
      }
    }
    pairs.push_back(kernel_words(kernel) + " " + format("%.2f", parse_number(*with).value_or(0)) +
                    " against " + format("%.2f", parse_number(*without).value_or(0)));
    if (*inside != "yes") {
      outside.push_back(kernel_words(kernel));
      continue;
    }
    const auto words = within_words(tables, kernel);
    if (!words) {
      return std::unexpected(words.error());
    }
    within += "; " + *words;
  }
  std::string out = joined(pairs) + "; by the registered rule ";
  out += outside.empty() ? std::string("none") : joined(outside);
  return out + " moved by more than twice the spread" + within;
}

// Form call: rows timed through a function pointer, one call a value; with registered run 1's
// figures where the host has its summary.
std::expected<std::string, std::string> call_words(const DocsInputs& inputs, const NoteRule& rule,
                                                   std::string_view commit,
                                                   std::string_view registration) {
  std::string out = "timed through a function pointer, one call a value (`" + rule.source +
                    "` at `" + short_commit(commit) + "`). ";
  if (rule.reads == "-") {
    return out +
           "What the call costs has not been measured on this host. These rows are measured "
           "again under " +
           std::string(registration) + std::string(kJudgedAgain);
  }
  const auto tables = read_noted(inputs, rule, "simd_call_verdict 2", "");
  if (!tables) {
    return std::unexpected(tables.error());
  }
  const auto run = summary_registration(inputs, rule);
  const auto figures = kernel_figures(*tables);
  if (!run || !figures) {
    return std::unexpected(!run ? run.error() : rule.reads + ": " + figures.error());
  }
  out += *run +
         ", a diagnosis in a binary of its own, not a published result, timed each kernel with "
         "the call and without it, in cycles a value: " +
         *figures + " ([the summary](" + rule.reads + ")). These rows are measured again under " +
         std::string(registration) + std::string(kJudgedAgain);
  return out;
}

// Form vectorised: what the compiler's record of the host's build says of the row's loop. The words
// on the record's registration are fixed text: its header cannot tell under which registration it
// was made, and docs/NOTES.md explains the header line it carries. A record with no such line, of
// which those words would not be true, is refused.
std::expected<std::string, std::string> vectorised_words(const DocsInputs& inputs,
                                                         const NoteRule& rule,
                                                         std::string_view commit,
                                                         std::string_view registration) {
  const auto tables = read_noted(inputs, rule, "simd_vectorisation 1", commit);
  if (!tables) {
    return std::unexpected(tables.error());
  }
  const auto record = parse_results_file(inputs.note_files.at(rule.reads));
  if (!record || record->value("registration").value_or("").empty()) {
    return std::unexpected(rule.reads +
                           " has no registration line in its header, which the note on " +
                           rule.host + "'s rows says it has and docs/NOTES.md explains");
  }
  std::string out;
  for (const std::string& name : rule.names) {
    const std::string loop = name.substr(name.find('.') + 1);
    const auto vectorised = cell_of(*tables, "simd_vectorisation", loop, "vectorised");
    const auto width = cell_of(*tables, "simd_vectorisation", loop, "width");
    if (!vectorised || !width) {
      return std::unexpected(rule.reads + ": " +
                             (!vectorised ? vectorised.error() : width.error()));
    }
    out += out.empty() ? "" : " ";
    out += "The row named `" + name + "` timed a loop that the compiler ";
    out += *vectorised == "yes" ? "vectorised " + *width + " values wide" : "did not vectorise";
    out += " in this host's build at `" + short_commit(commit) + "` ([its record](" + rule.reads +
           "), made under no registration: [docs/NOTES.md](docs/NOTES.md), \"Stage 5c\", "
           "explains the registration line of its header)";
    out += *vectorised == "yes" ? ", so it is not a scalar row." : ".";
  }
  return out + " It is measured again under " + std::string(registration) +
         " beside a form with vectorising switched off, and every verdict resting on it is judged "
         "again on the new rows.";
}

std::expected<std::string, std::string> note_words(const DocsInputs& inputs, const NoteRule& rule,
                                                   std::string_view commit) {
  const std::string registration = "registered run [" + rule.registration +
                                   "](docs/REGISTERED-RUNS.md#" + anchor_of(rule.registration) +
                                   ")";
  if (rule.form == "call") {
    return call_words(inputs, rule, commit, registration);
  }
  if (rule.form == "vectorised") {
    return vectorised_words(inputs, rule, commit, registration);
  }
  return "not timed through a per-value call; measured again under " + registration +
         " with every other row of this binary" + std::string(kJudgedAgain);
}

const NoteRule* rule_for(const std::vector<NoteRule>& rules, std::string_view host,
                         std::string_view name) {
  const NoteRule* every = nullptr;
  for (const NoteRule& rule : rules) {
    if (rule.host != host) {
      continue;
    }
    if (std::ranges::find(rule.names, name) != rule.names.end()) {
      return &rule;
    }
    every = rule.form == "other" ? &rule : every;
  }
  return every;
}

// The commit a source's rows were measured at, from its row of scripts/measured_sources.csv.
std::expected<std::string, std::string> measured_commit(const std::vector<SourceRow>& sources,
                                                        std::string_view path) {
  const auto row = std::ranges::find(sources, path, &SourceRow::path);
  if (row == sources.end()) {
    return std::unexpected("results/remeasure-notes.csv names " + std::string(path) +
                           ", which scripts/measured_sources.csv does not list");
  }
  return row->measured;
}

// A note row (call, other or vectorised) stands only while its host waits: its source's row is
// pending and names the host among those that wait. A placed host has its replaced row alone.
std::expected<void, std::string> check_note_waits(const std::vector<SourceRow>& sources,
                                                  const NoteRule& rule) {
  const auto row = std::ranges::find(sources, rule.source, &SourceRow::path);
  if (rule.form == kReplacedFolder || row == sources.end()) {
    return {};
  }
  // Only a pending row names hosts that wait; any other row's list is empty.
  const bool waits = std::ranges::find(row->waits, rule.host) != row->waits.end();
  if (waits) {
    return {};
  }
  return std::unexpected("results/remeasure-notes.csv: line " + std::to_string(rule.line) + ": " +
                         rule.host + "'s note row (" + rule.form + ") on " + rule.source +
                         ": scripts/measured_sources.csv does not name " + rule.host +
                         " as waiting for the run that measures it again; a note row stands "
                         "only while its host waits, and a host whose new files are placed has "
                         "its replaced row alone");
}

std::expected<void, std::string> mark_host(const DocsInputs& inputs, std::string_view label,
                                           const HostFiles& host,
                                           const std::vector<NoteRule>& rules,
                                           std::string_view commit, HostNote& note) {
  for (const ResultsEntry& e : host.results) {
    if (!is_simd_bench(e.file) || e.file.required("commit") != commit) {
      continue;
    }
    for (const std::string& name : e.benchmarks) {
      const NoteRule* rule = rule_for(rules, label, name);
      if (rule == nullptr) {
        continue;
      }
      const std::string mark = mark_of(*rule);
      note.marks[e.name][name] = mark;
      if (note.texts.contains(mark)) {
        continue;
      }
      auto words = note_words(inputs, *rule, commit);
      if (!words) {
        return std::unexpected(words.error());
      }
      note.texts[mark] = *words;
      note.commits[mark] = std::string(commit);
      if (rule->reads != "-") {
        note.reads[rule->reads] = "the note (" + mark + ")";
      }
    }
  }
  return {};
}

// The marks of a verdict row: those of every row of the files it cites.
std::string row_marks(const VerdictRow& row, const HostNote& note) {
  std::set<std::string> marks;
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    const auto file = note.marks.find(path.substr(path.rfind('/') + 1));
    if (file == note.marks.end()) {
      continue;
    }
    for (const auto& [name, mark] : file->second) {
      marks.insert(mark);
    }
  }
  std::string out;
  for (const std::string& mark : marks) {
    out += (out.empty() ? "(" : ", ") + mark;
  }
  return out.empty() ? out : out + ")";
}

// The host's replaced row of a source, or nullptr.
const NoteRule* replaced_rule(const std::vector<NoteRule>& rules, std::string_view host,
                              std::string_view source) {
  const auto rule = std::ranges::find_if(rules, [&](const NoteRule& r) {
    return r.host == host && r.source == source && r.form == kReplacedFolder;
  });
  return rule == rules.end() ? nullptr : &*rule;
}

// "; the run's files are of 215a7d3": the commit of every file of the binary on the host that is
// not of the measured commit, when they all carry one; nothing otherwise.
std::string run_commit_words(const HostFiles& host, const SourceRow& row) {
  std::set<std::string, std::less<>> commits;
  for (const ResultsEntry& e : host.results) {
    if (is_simd_bench(e.file) && e.file.required("commit") != row.measured) {
      commits.emplace(e.file.required("commit"));
    }
  }
  return commits.size() == 1 ? "; the run's files are of " + short_commit(*commits.begin()) : "";
}

// A host that waits: every printed row of the binary's files carries a mark, and those files are
// of the measured commit (none at the pin); the host has no replaced row and no replaced/ folder.
std::expected<void, std::string> check_waiting_host(std::string_view label, const HostFiles& host,
                                                    const SourceRow& row,
                                                    const std::vector<NoteRule>& rules,
                                                    const Remeasure& out, const std::string& at) {
  if (const NoteRule* rule = replaced_rule(rules, label, row.path); rule != nullptr) {
    return std::unexpected("results/remeasure-notes.csv: line " + std::to_string(rule->line) +
                           ": " + std::string(label) + " waits for registered run " + row.run +
                           ", and a replaced row is the row of a host whose new files are placed");
  }
  if (host.replaced_folder) {
    return std::unexpected("results/" + std::string(label) + "/replaced/ is a folder of " +
                           std::string(label) + ", which waits for registered run " + row.run);
  }
  const auto note = out.hosts.find(label);
  for (const ResultsEntry& e : host.results) {
    if (is_simd_bench(e.file) && e.file.required("commit") == row.pinned) {
      return std::unexpected("results/" + std::string(label) + "/" + e.name + " is a file of " +
                             row.path + " at the pin " + short_commit(row.pinned) + ", and " +
                             std::string(label) + " waits for registered run " + row.run +
                             ": a host's files of the run are placed with its summary, when it no "
                             "longer waits");
    }
    if (is_simd_bench(e.file) && e.file.required("commit") != row.measured) {
      return std::unexpected("results/" + std::string(label) + "/" + e.name + " is a file of " +
                             row.path + " at " + short_commit(e.file.required("commit")) +
                             ", and " + std::string(label) + " waits for registered run " +
                             row.run +
                             ": a waiting host's files of that binary are of the "
                             "measured commit " +
                             short_commit(row.measured));
    }
    if (!is_simd_bench(e.file)) {
      continue;
    }
    const bool all = note != out.hosts.end() && note->second.marks.contains(e.name) &&
                     note->second.marks.at(e.name).size() == e.benchmarks.size();
    if (!all) {
      return std::unexpected(at + std::string(label) + " waits, and a row of " + e.name +
                             " carries no note");
    }
  }
  return {};
}

// A host that does not wait: it has a file of the new commit, no file of the binary at the
// measured commit among its results, and its replaced row.
// A file of the binary on a host that does not wait, at a commit other than the pin.
std::string off_pin(std::string_view label, const ResultsEntry& e, const SourceRow& row) {
  return "results/" + std::string(label) + "/" + e.name + " is a file of " + row.path + " at " +
         short_commit(e.file.required("commit")) + ", and " + std::string(label) +
         " does not wait: every file of that binary among its results is of the pin " +
         short_commit(row.pinned);
}

// The same once a source measured again is timed: on each host with its replaced row, every file
// of the binary is of the pin.
std::expected<void, std::string> check_timed_binary(const std::vector<SourceRow>& sources,
                                                    const std::vector<NoteRule>& rules,
                                                    const Hosts& hosts) {
  for (const SourceRow& row : sources) {
    for (const auto& [label, host] : hosts) {
      if (row.kind == kPending || replaced_rule(rules, label, row.path) == nullptr) {
        continue;
      }
      for (const ResultsEntry& e : host.results) {
        if (is_simd_bench(e.file) && e.file.required("commit") != row.pinned) {
          return std::unexpected(off_pin(label, e, row));
        }
      }
    }
  }
  return {};
}

std::expected<void, std::string> check_placed_host(std::string_view label, const HostFiles& host,
                                                   const SourceRow& row,
                                                   const std::vector<NoteRule>& rules,
                                                   const std::string& at) {
  const bool has_new = std::ranges::any_of(host.results, [&row](const ResultsEntry& e) {
    return is_simd_bench(e.file) && e.file.required("commit") == row.pinned;
  });
  if (!has_new) {
    return std::unexpected(at + std::string(label) + " does not wait, and has no file of " +
                           short_commit(row.pinned) + run_commit_words(host, row));
  }
  for (const ResultsEntry& e : host.results) {
    if (is_simd_bench(e.file) && e.file.required("commit") == row.measured) {
      return std::unexpected("results/" + std::string(label) + "/" + e.name + " is a file of " +
                             row.path + " at " + short_commit(row.measured) +
                             ", whose rows registered run " + row.run + " measured again on " +
                             std::string(label) + ", which does not wait: it belongs in results/" +
                             std::string(label) + "/replaced/");
    }
    if (is_simd_bench(e.file) && e.file.required("commit") != row.pinned) {
      return std::unexpected(off_pin(label, e, row));
    }
  }
  if (replaced_rule(rules, label, row.path) == nullptr) {
    return std::unexpected(at + std::string(label) +
                           " does not wait, and results/remeasure-notes.csv has no replaced row "
                           "of it");
  }
  return {};
}

// The rule of the pending class: a source measured again has a note rule; on a host that waits,
// every printed row of its binary carries a mark; a host that does not wait has a file of the new
// commit, its earlier files out of its results and its replaced row.
std::expected<void, std::string> check_pending(const std::vector<SourceRow>& sources,
                                               const std::vector<NoteRule>& rules,
                                               const Hosts& hosts, const Remeasure& out) {
  for (const SourceRow& row : sources) {
    if (row.kind != kPending) {
      continue;
    }
    const std::string at =
        "scripts/measured_sources.csv: " + row.path + " waits for registered run " + row.run + ": ";
    if (std::ranges::none_of(rules, [&row](const NoteRule& r) { return r.source == row.path; })) {
      return std::unexpected(at + "results/remeasure-notes.csv has no note for it");
    }
    for (const auto& [label, host] : hosts) {
      const bool waits = std::ranges::find(row.waits, label) != row.waits.end();
      if (!waits && host.results.empty()) {
        continue;
      }
      auto checked = waits ? check_waiting_host(label, host, row, rules, out, at)
                           : check_placed_host(label, host, row, rules, at);
      if (!checked) {
        return std::unexpected(checked.error());
      }
    }
  }
  return {};
}

// The commit of a host's replaced files, whatever the class of their source's row: replaced/
// holds at least one file, each of the binary and all of one commit, which no file of the binary
// among the host's results is of; the host has a file of the pin, and while the row is pending
// its replaced files are of the measured commit.
std::expected<std::string, std::string> replaced_commit(std::string_view label,
                                                        const HostFiles& host, const NoteRule& rule,
                                                        const SourceRow& row) {
  const std::string where = "results/" + std::string(label) + "/replaced/";
  const std::string at = "results/remeasure-notes.csv: line " + std::to_string(rule.line) + ": " +
                         std::string(label) + "'s replaced row: ";
  if (host.replaced.empty()) {
    return std::unexpected(at + where + " holds no file");
  }
  std::string commit = host.replaced.empty()
                           ? std::string()
                           : std::string(host.replaced.front().file.required("commit"));
  for (const ResultsEntry& moved : host.replaced) {
    if (!is_simd_bench(moved.file) || moved.file.required("commit") != commit) {
      return std::unexpected(at + where + moved.name + " is not a file of " + rule.source + " at " +
                             short_commit(commit) +
                             ": replaced/ holds only the binary's files of one commit");
    }
  }
  if (row.kind == kPending && commit != row.measured) {
    return std::unexpected(at + where + " holds files of " + short_commit(commit) + ", and " +
                           row.path + " was measured at " + short_commit(row.measured));
  }
  for (const ResultsEntry& e : host.results) {
    if (is_simd_bench(e.file) && e.file.required("commit") == commit) {
      std::string left = at + "results/" + std::string(label) + "/" + e.name + " is a file of " +
                         short_commit(commit) + " among the results: it belongs in ";
      left += where;
      return std::unexpected(left);
    }
  }
  if (std::ranges::none_of(host.results, [&row](const ResultsEntry& e) {
        return is_simd_bench(e.file) && e.file.required("commit") == row.pinned;
      })) {
    return std::unexpected(at + std::string(label) + " has no file of " + short_commit(row.pinned) +
                           " to stand in the replaced rows' place");
  }
  return commit;
}

// Once on the host's page, under its files: that the binary's rows of the earlier commit were
// measured again, under which registration, what stands in their place, where the earlier files
// are, and what reads them: the table of runs counts them and takes its runs' first and last
// starts from them (span_starts), and their commit is the earlier one named (replaced_commit).
std::string replaced_words(std::string_view label, const HostFiles& host, const NoteRule& rule,
                           std::string_view earlier, std::string_view pinned) {
  const std::string folder = "results/" + std::string(label) + "/replaced/";
  std::string out = "\nThe rows of `";
  out += rule.source;
  out += "` at `";
  out += short_commit(earlier);
  out += "` on this host were measured again under registered run [";
  out += rule.registration;
  out += "](docs/REGISTERED-RUNS.md#";
  out += anchor_of(rule.registration);
  out +=
      "), because the bench at the earlier commit timed each math kernel's scalar side through a "
      "function pointer, one call a value, and registered run 1 of the same page, on "
      "`linux-zen1`, found that removing the call moves `exp`, `log` and the inverse normal by "
      "more than twice their spread. This host's files of `";
  out += short_commit(pinned);
  out += "` stand in their place in the tables here. The ";
  out += count_of(host.replaced.size(), "earlier file");
  out += host.replaced.size() == 1 ? " is in [`" : " are in [`";
  out += folder;
  out += "`](";
  out += folder;
  out += host.replaced.size() == 1
             ? "). The table of runs counts it in its run as replaced"
               " and takes that run's first and last start from it with this host's other files"
               ", and the earlier commit named above is its own."
               " No other table the generator writes and no figure or verdict row it checks"
               " reads it"
               ", though a line written by hand may cite it"
               " or quote a figure from it"
               ".\n"
             : "). The table of runs counts them in their runs as replaced"
               " and takes each run's first and last start from them with this host's other files"
               ", and the earlier commit named above is theirs."
               " No other table the generator writes and no figure or verdict row it checks"
               " reads them"
               ", though a line written by hand may cite them"
               " or quote a figure from them"
               ".\n";
  return out;
}

// Each replaced row's sentence on its host's page, from the files of its host's replaced/ folder;
// a replaced/ folder with no replaced row of its host is refused; then the pin of a timed source
// on each host with its replaced row.
std::expected<void, std::string> replaced_notes(const std::vector<NoteRule>& rules,
                                                const std::vector<SourceRow>& sources,
                                                const Hosts& hosts, Remeasure& out) {
  for (const auto& [label, host] : hosts) {
    const bool rowed = std::ranges::any_of(rules, [&label](const NoteRule& r) {
      return r.host == label && r.form == kReplacedFolder;
    });
    if (host.replaced_folder && !rowed) {
      return std::unexpected("results/" + label +
                             "/replaced/ is a folder of a host with no replaced row in "
                             "results/remeasure-notes.csv");
    }
  }
  for (const NoteRule& rule : rules) {
    const auto host = hosts.find(rule.host);
    const auto row = std::ranges::find(sources, rule.source, &SourceRow::path);
    if (rule.form != kReplacedFolder || host == hosts.end() || row == sources.end()) {
      continue;
    }
    const auto earlier = replaced_commit(rule.host, host->second, rule, *row);
    if (!earlier) {
      return std::unexpected(earlier.error());
    }
    out.hosts[rule.host].replaced =
        replaced_words(rule.host, host->second, rule, *earlier, row->pinned);
  }
  return check_timed_binary(sources, rules, hosts);
}

std::expected<Remeasure, std::string> remeasure_notes(const DocsInputs& inputs, const Hosts& hosts,
                                                      const std::vector<VerdictRow>& verdicts) {
  if (auto keys = check_simd_bench_keys(hosts); !keys) {
    return std::unexpected(keys.error());
  }
  const auto rules = parse_note_rules(inputs.remeasure_notes);
  const auto sources = parse_sources(inputs.measured_sources);
  if (!rules || !sources) {
    return std::unexpected(!rules ? rules.error() : sources.error());
  }
  Remeasure out;
  for (const NoteRule& rule : *rules) {
    if (!has_heading(inputs.registered_runs, rule.registration)) {
      return std::unexpected("results/remeasure-notes.csv: line " + std::to_string(rule.line) +
                             ": docs/REGISTERED-RUNS.md has no heading \"" + rule.registration +
                             "\"");
    }
    if (rule.reads != "-" && !inputs.note_files.contains(rule.reads)) {
      return std::unexpected("results/remeasure-notes.csv: line " + std::to_string(rule.line) +
                             ": " + rule.reads + " is not in the tree");
    }
    const auto commit = check_note_waits(*sources, rule).and_then([&] {
      return measured_commit(*sources, rule.source);
    });
    if (!commit) {
      return std::unexpected(commit.error());
    }
    const auto host = hosts.find(rule.host);
    if (host == hosts.end() || out.hosts.contains(rule.host)) {
      continue;
    }
    if (auto marked =
            mark_host(inputs, rule.host, host->second, *rules, *commit, out.hosts[rule.host]);
        !marked) {
      return std::unexpected(marked.error());
    }
  }
  for (const VerdictRow& row : verdicts) {
    const auto note = out.hosts.find(row.host);
    const std::string marks =
        note == out.hosts.end() ? std::string() : row_marks(row, note->second);
    if (!marks.empty()) {
      out.rows[&row] = marks;
    }
  }
  if (auto pending = check_pending(*sources, *rules, hosts, out); !pending) {
    return std::unexpected(pending.error());
  }
  if (auto replaced = replaced_notes(*rules, *sources, hosts, out); !replaced) {
    return std::unexpected(replaced.error());
  }
  return out;
}

// The note under a table: each mark's words once, in mark order.
std::string note_paragraphs(const HostNote& note) {
  std::string out;
  for (const auto& [mark, words] : note.texts) {
    out += "\n(";
    out += mark;
    out += "): ";
    out += words;
    out += '\n';
  }
  return out;
}

// The check of the marks, both ways: the lines of a table that carry a mark are exactly the rows
// that must, and each mark's words stand once.
std::expected<void, std::string> check_marks(
    std::string_view where, std::string_view text, std::size_t rows,
    const std::map<std::string, std::string, std::less<>>& texts) {
  // A mark is "(R", digits, a letter, then ")" or ", ".
  const auto carries = [](std::string_view line) {
    for (std::size_t at = line.find("(R"); at != std::string_view::npos;
         at = line.find("(R", at + 1)) {
      std::size_t end = at + 2;
      while (end < line.size() && is_digit(line[end])) {
        ++end;
      }
      if (end > at + 2 && end + 1 < line.size() && is_letter(line[end]) &&
          (line[end + 1] == ')' || line[end + 1] == ',')) {
        return true;
      }
    }
    return false;
  };
  std::size_t marked = 0;
  for (const std::string_view line : lines(text)) {
    marked += line.starts_with("| ") && carries(line) ? 1U : 0U;
  }
  if (marked != rows) {
    return std::unexpected("the note's marks in " + std::string(where) + ": " +
                           std::to_string(marked) + " rows carry one, " + std::to_string(rows) +
                           " must");
  }
  for (const auto& [mark, words] : texts) {
    const std::string head = "\n(" + mark + "): ";
    const std::size_t first = text.find(head);
    if (first == std::string_view::npos || text.find(head, first + 1) != std::string_view::npos) {
      return std::unexpected("the note's words of " + mark + " do not stand once in " +
                             std::string(where));
    }
  }
  return {};
}

// --- registered run 5's two builds of the corrected SIMD bench, told apart by cxx_flags ---

// A file of the corrected bench writes simd_scalar_forms beside the three keys of the binary. Its
// first build's files carry the build's cxx_flags F; the second build, of the same commit and
// preset with both vectorisers off, carries F followed by these two flags and every other key as
// the first build's: cxx_flags is the one key that tells the two apart.
constexpr std::string_view kScalarFormsKey = "simd_scalar_forms";
constexpr std::string_view kVectorisersOff = " -fno-vectorize -fno-slp-vectorize";
constexpr std::string_view kRecordsDir = "/records/";
constexpr std::string_view kStepRecordPrefix = "simd-rerun-steps-";
// The record of the run's 32 steps, one a host, and that of a later window for steps it withdrew.
constexpr std::string_view kFirstRecord = "simd-rerun-steps 1";
constexpr std::string_view kLaterRecord = "simd-rerun-steps-named 1";
// On linux-zen1, as the entry registers them: the control of each later window, and what the
// header of its record gives at the window's start and at its end (host_at_both).
constexpr std::string_view kLaterHost = "linux-zen1";
constexpr std::string_view kLaterControl = "simd-math-philox-novec";
constexpr std::array<std::string_view, 3> kHostLines = {"kernel", "libc6", "microcode"};
constexpr std::string_view kVectorisationPrefix = "simd-vectorisation-";
constexpr std::string_view kUnitRecordPrefix = "unit-vectorisation-pricer-";

enum class Build : std::uint8_t { kFirst, kSecond };

bool is_corrected_simd(const ResultsFile& file) {
  return is_simd_bench(file) && file.value(kScalarFormsKey).has_value();
}

bool has_vectoriser_flag(std::string_view flags) {
  return std::ranges::any_of(split(flags, ' '), [](std::string_view token) {
    return token == "-fno-vectorize" || token == "-fno-slp-vectorize";
  });
}

std::string flags_of(const ResultsEntry& e) {
  return std::string(e.file.value("cxx_flags").value_or(""));
}

// A pricing workload's scalar row: "<workload>.scalar"; the math kernels' rows end "-scalar".
bool is_pricing_scalar(std::string_view name) { return name.ends_with(".scalar"); }

// What the pages know of one host's two builds.
struct HostBuilds {
  std::map<std::string, Build, std::less<>> builds;  // file name -> its build
  std::set<std::string, std::less<>> unpublished;    // second-build files whose rows are absent
  std::string paragraph;                             // under the host's benchmark table
  std::string why;       // why the second build's rows are not published, or empty
  std::string row_line;  // on each published second-build row: the unit record and its finding
  // The run's records the pages take words from, by path -> what on the pages reads it.
  std::map<std::string, std::string, std::less<>> reads;
};

using Builds = std::map<std::string, HostBuilds, std::less<>>;

std::string build_refusal(std::string_view label, const ResultsEntry& e, std::string_view first) {
  return "results/" + std::string(label) + "/" + e.name + ": cxx_flags `" + flags_of(e) +
         "` is neither build's of the corrected SIMD bench in build " +
         std::string(e.file.required("simd_cmake_target")) + ": the first build's is `" +
         std::string(first) + "`, the second's that followed by `" +
         std::string(kVectorisersOff.substr(1)) + "`";
}

// Each corrected-bench file of a host by build: one cxx_flags F without either vectoriser flag in
// a simd_cmake_target, and F followed by both flags; anything else is refused, and so is a
// second build with no first beside it.
std::expected<std::map<std::string, Build, std::less<>>, std::string> host_builds(
    std::string_view label, const HostFiles& host) {
  std::map<std::string, std::string, std::less<>> first;  // simd_cmake_target -> F
  for (const ResultsEntry& e : host.results) {
    const std::string flags = flags_of(e);
    if (!is_corrected_simd(e.file) || has_vectoriser_flag(flags)) {
      continue;
    }
    // The first such file's flags are the first build's; any other is refused below, once.
    first.try_emplace(std::string(e.file.required("simd_cmake_target")), flags);
  }
  std::map<std::string, Build, std::less<>> out;
  for (const ResultsEntry& e : host.results) {
    if (!is_corrected_simd(e.file)) {
      continue;
    }
    const std::string flags = flags_of(e);
    const auto f = first.find(e.file.required("simd_cmake_target"));
    if (f == first.end()) {
      return std::unexpected("results/" + std::string(label) + "/" + e.name +
                             ": a file of the second build of the corrected SIMD bench, and no "
                             "file of the first build beside it");
    }
    if (flags == f->second) {
      out[e.name] = Build::kFirst;
    } else if (flags == f->second + std::string(kVectorisersOff)) {
      out[e.name] = Build::kSecond;
    } else {
      return std::unexpected(build_refusal(label, e, f->second));
    }
  }
  return out;
}

// The one committed record in results/<host>/records/ whose name starts with `prefix` and whose
// header gives `keys`; none is nullopt, two are refused.
std::expected<std::optional<std::pair<std::string, ResultsFile>>, std::string> one_record(
    const DocsInputs& inputs, std::string_view label, std::string_view prefix,
    const std::vector<std::pair<std::string_view, std::string>>& keys) {
  const std::string start =
      "results/" + std::string(label) + std::string(kRecordsDir) + std::string(prefix);
  std::optional<std::pair<std::string, ResultsFile>> found;
  for (const auto& [path, text] : inputs.run_records) {
    if (!path.starts_with(start)) {
      continue;
    }
    auto file = parse_results_file(text);
    const bool fits = file.has_value() && std::ranges::all_of(keys, [&file](const auto& k) {
                        return file->value(k.first) == k.second;
                      });
    if (!fits) {
      continue;
    }
    if (found) {
      return std::unexpected(found->first + " and " + path + " are both the record of " +
                             std::string(label) + "'s second build");
    }
    found.emplace(path, std::move(*file));
  }
  return found;
}

// "`f` at l, w lanes" for each row of a record's table `name`, which the caller has found, or
// empty for its one row of none.
std::vector<std::string> record_rows(const std::vector<ReportTable>& tables, std::string_view name,
                                     std::string_view none) {
  std::vector<std::string> out;
  const auto t = std::ranges::find(tables, name, &ReportTable::name);
  for (const ReportRow& r : t->rows) {
    if (r.key == none && t->rows.size() == 1) {
      continue;
    }
    std::string row = "`" + (r.cells.empty() ? r.key : r.cells.front()) + "`";
    row += r.cells.size() > 1 ? " at " + r.cells[1] : std::string();
    row += r.cells.size() > 2 ? ", " + r.cells[2] + " lanes" : std::string();
    out.push_back(std::move(row));
  }
  return out;
}

std::expected<std::optional<ResultsFile>, std::string> host_summary(const DocsInputs& inputs,
                                                                    std::string_view label,
                                                                    const HostFiles& host);

std::string no_step_record(std::string_view label, std::string_view commit);

// Why the second build's rows are not published, or empty when its pricer unit's record, the one
// of its commit whose binary is the step record's second binary, shows no vectorised loop and no
// straight-line packing; `link` is that record's link. The records it reads go to `reads`. A
// host with no step record of that commit is refused as host_summary refuses it.
std::expected<std::string, std::string> second_build_refusal(
    const DocsInputs& inputs, std::string_view label, const HostFiles& host,
    std::string_view commit, std::string& link,
    std::map<std::string, std::string, std::less<>>& reads) {
  const auto steps = one_record(inputs, label, kStepRecordPrefix,
                                {{"record", std::string(kFirstRecord)},
                                 {"commit", std::string(commit)},
                                 {"host_label", std::string(label)}});
  if (!steps) {
    return std::unexpected(steps.error());
  }
  if (!*steps) {
    // A file of the second build is of the host's run commit (run_commit_of), so host_summary
    // requires a step record of that commit and host, the one sought here: its refusal.
    const auto summary = host_summary(inputs, label, host);
    return std::unexpected(summary ? no_step_record(label, commit) : summary.error());
  }
  const auto& [steps_path, steps_file] = **steps;
  reads[steps_path] = "which record is the second build's";
  const std::string binary(steps_file.required("second_binary_sha256_before"));
  const auto unit = one_record(inputs, label, kUnitRecordPrefix,
                               {{"summary", "unit_vectorisation 1"},
                                {"commit", std::string(commit)},
                                {"host_label", std::string(label)},
                                {"binary_sha256", binary}});
  if (!unit) {
    return std::unexpected(unit.error());
  }
  if (!*unit) {
    return "no record of its pricer unit, of its binary in the step record, is in the tree";
  }
  const std::string& path = unit.value()->first;
  reads[path] = "the paragraph on the second build";
  link = "[" + path.substr(path.rfind('/') + 1) + "](" + path + ")";
  const auto tables = read_report(unit.value()->second);
  if (!tables) {
    return std::unexpected(path + ": " + tables.error().detail);
  }
  for (const std::string_view table : {"unit_vectorised_loops", "unit_slp"}) {
    if (std::ranges::find(*tables, table, &ReportTable::name) == tables->end()) {
      return std::unexpected(path + " has no table " + std::string(table));
    }
  }
  const auto loops = record_rows(*tables, "unit_vectorised_loops", "none");
  const auto sites = record_rows(*tables, "unit_slp", "site.0");
  if (loops.empty() && sites.empty()) {
    return std::string();
  }
  std::string out = "the compiler's record of its pricer unit (" + link + ") shows ";
  out += loops.empty() ? "no vectorised loop" : "a vectorised loop: " + joined(loops);
  out += sites.empty() ? "; no straight-line packing" : "; straight-line packing: " + joined(sites);
  return out;
}

std::string named_rows(const std::vector<std::string>& workloads, std::string_view words) {
  std::vector<std::string> out;
  out.reserve(workloads.size());
  for (const std::string& w : workloads) {
    out.push_back("`" + w + ".scalar, " + std::string(words) + "`");
  }
  return joined(out);
}

// The paragraph under a host's benchmark table on the two builds, and which second-build files'
// rows are absent: published only when the record of the second build's pricer unit shows no
// vectorised loop and no straight-line packing.
std::expected<HostBuilds, std::string> second_build(
    const DocsInputs& inputs, std::string_view label, const HostFiles& host,
    std::map<std::string, Build, std::less<>> builds) {
  HostBuilds out{.builds = std::move(builds),
                 .unpublished = {},
                 .paragraph = {},
                 .why = {},
                 .row_line = {},
                 .reads = {}};
  std::set<std::string, std::less<>> commits;
  std::vector<std::string> workloads;
  for (const ResultsEntry& e : host.results) {
    const auto b = out.builds.find(e.name);
    if (b == out.builds.end()) {
      continue;
    }
    for (const std::string& name : e.benchmarks) {
      const std::string w = name.substr(0, name.size() - std::string_view(".scalar").size());
      if (is_pricing_scalar(name) && std::ranges::find(workloads, w) == workloads.end()) {
        workloads.push_back(w);
      }
    }
    if (b->second == Build::kSecond) {
      commits.emplace(e.file.required("commit"));
      out.unpublished.insert(e.name);
    }
  }
  if (workloads.empty()) {
    return out;
  }
  if (commits.size() > 1) {
    return std::unexpected("results/" + std::string(label) +
                           ": the second build's files are of two commits or more");
  }
  std::string link;
  std::string why = "no file of it is in the tree";
  if (!commits.empty()) {
    auto refused = second_build_refusal(inputs, label, host, *commits.begin(), link, out.reads);
    if (!refused) {
      return std::unexpected(refused.error());
    }
    why = std::move(*refused);
  }
  const std::string off = named_rows(workloads, "vectorisers off");
  out.paragraph = "\nRows named " + named_rows(workloads, "as built") +
                  " are of the first build of the corrected SIMD bench. ";
  if (!why.empty()) {
    out.paragraph += "The second build's rows, " + off + ", are not published: " + why +
                     ". No figure of them is on these pages, and no verdict rests on them.\n";
    out.why = std::move(why);
    return out;
  }
  out.unpublished.clear();
  for (auto& [path, words] : out.reads) {
    words += path.contains(kUnitRecordPrefix) ? ", and the line on each of its rows" : "";
  }
  out.row_line =
      "; " + link + ": no vectorised loop and no straight-line packing in the pricer's unit";
  out.paragraph += "Rows named " + off +
                   " are of a second build of the same commit and preset with the compiler's two "
                   "vectorisers switched off: their file's `cxx_flags` is the first build's "
                   "followed by `" +
                   std::string(kVectorisersOff.substr(1)) +
                   "`. They time the same scalar pricer with neither vectoriser at work. The "
                   "compiler's record of the second build's pricer unit (" +
                   link +
                   ") shows no vectorised loop and no straight-line packing. No verdict rests on "
                   "them.\n";
  return out;
}

constexpr std::string_view kOffWords = "vectorisers off";

// Whether `path`, a cited results/<host>/<name>, is a file of the host's second build.
bool is_second_build(const Builds& builds, std::string_view host, std::string_view path) {
  const auto h = builds.find(host);
  if (h == builds.end()) {
    return false;
  }
  const auto b = h->second.builds.find(path.substr(path.rfind('/') + 1));
  return b != h->second.builds.end() && b->second == Build::kSecond;
}

// A verdict row rests on none of the second build's rows: only a row that states no verdict
// cites a file of it, that file's rows are published, and the row's condition, which the counts
// and the verdicts table print, says "vectorisers off".
std::expected<void, std::string> rows_cite_no_second_build(const std::vector<VerdictRow>& rows,
                                                           const Builds& builds) {
  for (const VerdictRow& row : rows) {
    if (row.basis != "files") {
      continue;
    }
    for (const std::string& path : row.files) {
      if (!is_second_build(builds, row.host, path)) {
        continue;
      }
      std::string at = "results/verdicts.csv: ";
      at += row.target;
      at += " on ";
      at += row.host;
      at += " cites ";
      at += path;
      at += ", a file of the second build (its cxx_flags ends in `";
      at += kVectorisersOff.substr(1);
      at += "`)";
      if (row.verdict != "none") {
        return std::unexpected(at + ": no verdict rests on its rows");
      }
      if (builds.at(row.host).unpublished.contains(path.substr(path.rfind('/') + 1))) {
        return std::unexpected(at + ", whose rows are not published");
      }
      if (!row.condition.contains(kOffWords)) {
        return std::unexpected(at + ": its condition does not say \"" + std::string(kOffWords) +
                               "\"");
      }
    }
  }
  return {};
}

std::expected<Builds, std::string> two_builds(const DocsInputs& inputs, const Hosts& hosts,
                                              const std::vector<VerdictRow>& verdicts) {
  Builds out;
  for (const auto& [label, host] : hosts) {
    auto builds = host_builds(label, host);
    if (!builds) {
      return std::unexpected(builds.error());
    }
    auto words = second_build(inputs, label, host, std::move(*builds));
    if (!words) {
      return std::unexpected(words.error());
    }
    out[label] = std::move(*words);
  }
  if (auto cited = rows_cite_no_second_build(verdicts, out); !cited) {
    return std::unexpected(cited.error());
  }
  return out;
}

// --- registered run 5's step records and summary (scripts/simd_rerun_verdict.py), by host ---

constexpr std::string_view kSummaryPath = "/records/simd-rerun-summary.txt";
constexpr std::string_view kSummaryKind = "simd_rerun_verdict 1";

// host_summary's refusal of a host whose summary has no step record of its run beside it.
std::string no_step_record(std::string_view label, std::string_view commit) {
  return "results/" + std::string(label) + std::string(kSummaryPath) +
         ": the step record of its run (commit " + short_commit(commit) +
         ", its binary_sha256) is not in results/" + std::string(label) + "/records/";
}
constexpr std::string_view kNotJudged = "not-judged-";
constexpr std::string_view kUnchangedTable = "rerun_unchanged";
constexpr std::string_view kMarginsTable = "rerun_margins";

// A step as one step record gives it.
struct StepState {
  bool ran = false;
  std::string reason;      // why it was withdrawn
  std::string file;        // of a step a later window ran
  std::size_t window = 0;  // the record it is read from, an index of RunWindows::records
};

// One step record: the run's first, of its 32 steps, or a later window's, of the steps it names and
// its control.
struct StepRecord {
  std::string path;
  std::string commit;
  std::string start;  // started_at
  std::string end;    // ended_at
  std::string last;   // when its window ended, as a step time (check_step_times)
  std::vector<std::pair<std::string, StepState>> steps;
  std::optional<std::pair<std::string, StepState>> control;
};

// A host's step records, the first and then the later windows' by their start, and each step as
// the record with the latest start that names it, other than as a control, gives it.
struct RunWindows {
  std::vector<StepRecord> records;
  std::map<std::string, StepState, std::less<>> steps;
};

// What the pages take from a host's step records and summary.
struct RunRecords {
  RunWindows windows;
  std::string steps;                                      // once under the host's files
  std::map<const VerdictRow*, std::string> why;           // a row the summary does not judge -> why
  std::map<const VerdictRow*, std::string> figures;       // a row citing the run's files -> figures
  std::map<std::string, std::string, std::less<>> reads;  // path -> what on the pages reads it
  std::map<std::string, std::string, std::less<>> withdrawn;  // step -> its step record's reason
  std::map<const VerdictRow*, std::string> apart;  // a row on files of two windows -> its words
  // The lines of the summary's table of the windows, as written, by file name and benchmark: those
  // beside that row, and those of no row of the page.
  std::map<std::string, std::map<std::string, std::vector<std::string>, std::less<>>, std::less<>>
      lines;
  std::vector<std::string> other_lines;
  std::string columns;  // the names of that table's columns, in the order of a line's cells
  // Each row of the summary's rerun_rows that names a file -> the cv the tool reads in that file.
  std::map<std::string, double, std::less<>> cv;
  // Each figure of the summary's rerun_unchanged ("<row>.time" or "<row>.cycles") outside its
  // band -> its words.
  std::map<std::string, std::string, std::less<>> outside;
  // Each row of the run named by a scalar form, and each pricing scalar of the first build -> its
  // line of the compiler's record.
  std::map<std::string, std::string, std::less<>> loops;
  // What each row of the first build's files says of `loops` and `outside`, by file and row.
  std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> beside;
  std::string loops_note;  // once under the table: which record those lines are of
};

using HostRuns = std::map<std::string, RunRecords, std::less<>>;

// The kernel each target of the summary's verdicts table is judged on (the script's TARGETS).
std::optional<std::string_view> summary_kernel(std::string_view target) {
  if (target == "RNG-4") {
    return "inverse-normal";
  }
  if (target == "RNG-1") {
    return "philox";
  }
  return std::nullopt;
}

// "simd-math-exp-novec" of "simd-math-exp-novec-20261202T120000Z.txt": the step a file is of.
std::string step_of(std::string_view name) {
  constexpr std::size_t kStamp = std::string_view("-20261202T120000Z.txt").size();
  return name.size() > kStamp ? std::string(name.substr(0, name.size() - kStamp)) : std::string();
}

std::expected<std::vector<ReportTable>, std::string> record_tables(std::string_view path,
                                                                   std::string_view text) {
  const auto file = parse_results_file(text);
  if (!file) {
    return std::unexpected(std::string(path) + ": " + file.error());
  }
  auto tables = read_report(*file);
  if (!tables) {
    return std::unexpected(std::string(path) + ": " + tables.error().detail);
  }
  return *tables;
}

// The one commit of the host's files of the corrected SIMD bench (registered run 5's), if they
// have one.
std::optional<std::string> run_commit_of(const HostFiles& host) {
  std::set<std::string, std::less<>> commits;
  for (const ResultsEntry& e : host.results) {
    if (is_corrected_simd(e.file)) {
      commits.emplace(e.file.required("commit"));
    }
  }
  return commits.size() == 1 ? std::optional<std::string>(*commits.begin()) : std::nullopt;
}

// The commit scripts/measured_sources.csv pins bench/simd_bench.cpp to, if it gives it a row.
std::optional<std::string> simd_pin(const DocsInputs& inputs) {
  const auto sources = parse_sources(inputs.measured_sources);
  if (!sources) {
    return std::nullopt;
  }
  const auto row = std::ranges::find(*sources, kSimdBenchSource, &SourceRow::path);
  return row == sources->end() ? std::nullopt : std::optional<std::string>(row->pinned);
}

// A step record is of its host, of the pin and of the commit of the host's run files, and names
// its binary.
std::expected<void, std::string> check_step_record(std::string_view label, const HostFiles& host,
                                                   const std::optional<std::string>& pin,
                                                   const std::string& path,
                                                   const ResultsFile& file) {
  if (file.value("host_label") != label) {
    return std::unexpected(path + " is a step record of " +
                           std::string(file.value("host_label").value_or("no host")) + ", not of " +
                           std::string(label));
  }
  const std::string commit(file.required("commit"));
  if (pin && *pin != commit) {
    return std::unexpected(path + ": its commit " + short_commit(commit) + " is not the pin of " +
                           std::string(kSimdBenchSource) + " (" + short_commit(*pin) + ")");
  }
  if (const auto run = run_commit_of(host); run && *run != commit) {
    return std::unexpected(path + ": its commit " + short_commit(commit) +
                           " is not the commit of " + std::string(label) +
                           "'s files of the corrected SIMD bench (" + short_commit(*run) + ")");
  }
  if (!file.value("binary_sha256_before")) {
    return std::unexpected(path + " has no binary_sha256_before: a step record names its binary");
  }
  return {};
}

std::string record_link(const std::string& path) {
  return "[" + path.substr(path.rfind('/') + 1) + "](" + path + ")";
}

// The date of a window: that of its start, or no words for a first record that gives none.
std::string window_date(const StepRecord& record) { return record.start.substr(0, 10); }

// One row of a step record: ran, or withdrawn with its reason.
std::expected<StepState, std::string> step_state(const std::vector<ReportTable>& tables,
                                                 const std::string& path, const std::string& step) {
  const auto status = cell_of(tables, "simd_rerun_steps", step, "status");
  if (!status || (*status != "ran" && *status != "withdrawn")) {
    return std::unexpected(path + ": step " + step + " is neither ran nor withdrawn");
  }
  if (*status == "ran") {
    return StepState{.ran = true, .reason = {}, .file = {}, .window = 0};
  }
  const auto reason = cell_of(tables, "simd_rerun_steps", step, "reason");
  if (!reason || reason->empty() || *reason == "none") {
    return std::unexpected(path + ": step " + step + " is withdrawn with no reason");
  }
  return StepState{.ran = false, .reason = *reason, .file = {}, .window = 0};
}

// The file of a step a later window ran: named by the record, of that step, stamped within it.
std::expected<std::string, std::string> later_file(const std::vector<ReportTable>& tables,
                                                   const std::string& path,
                                                   const std::string& step) {
  constexpr std::size_t kStamp = std::string_view("20261202T120000Z.txt").size();
  std::map<std::string_view, std::string> cells;
  for (const std::string_view column : {"file", "started", "ended"}) {
    auto cell = cell_of(tables, "simd_rerun_steps", step, column);
    if (!cell) {
      return std::unexpected(path + ": " + cell.error());
    }
    cells[column] = std::move(*cell);
  }
  const std::string& file = cells["file"];
  const std::string stamp =
      step_of(file) == step ? file.substr(file.size() - kStamp, kStamp - 4) : std::string();
  if (stamp.empty() || stamp < cells["started"] || cells["ended"] < stamp) {
    return std::unexpected(path + ": step " + step + ": its file " + file +
                           " is not within its step");
  }
  return file;
}

// Whether row `step` of a later window's record is its control: each row is `named` in the column
// role, or, in the last alone, `control`.
std::expected<bool, std::string> is_control(const std::vector<ReportTable>& tables,
                                            const std::string& path, const std::string& step,
                                            bool last) {
  const auto role = cell_of(tables, "simd_rerun_steps", step, "role");
  const bool control = role && *role == "control" && last;
  if (!role || (*role != "named" && !control)) {
    return std::unexpected(path + ": step " + step +
                           ": each step of a later window is named, or the last is its control");
  }
  return control;
}

// A UTC time as a step's cells write it: 20261202T120000Z for 2026-12-02T12:00:00Z.
std::string step_time(std::string_view utc) {
  std::string out;
  std::ranges::copy_if(utc, std::back_inserter(out), [](char c) { return c != '-' && c != ':'; });
  return out;
}

// The step time `day_on` one day after `at`, a step time (20261231T120000Z -> 20270101T120000Z).
std::string day_after(const std::string& at) {
  const int whole = std::stoi(at.substr(0, 8));
  const std::chrono::year_month_day day{std::chrono::sys_days{std::chrono::year{whole / 10000} /
                                                              (whole / 100 % 100) / (whole % 100)} +
                                        std::chrono::days{1}};
  const int next = static_cast<int>(day.year()) * 10000 +
                   static_cast<int>(static_cast<unsigned>(day.month())) * 100 +
                   static_cast<int>(static_cast<unsigned>(day.day()));
  return std::to_string(next) + at.substr(8);
}

// Whether a step record gives its window's end: ended_at, the runner's own end, which on mac-m4max
// may come after the end of the night's hold.
bool gives_end(const StepRecord& record) { return !record.end.empty() && record.end != "none"; }

// Each step of the window of `record` started and ended between the window's own start and end; a
// withdrawn one that did not start or end has `none` for that time. The entry withdraws a step that
// is cut off and nothing else for it, so a record that a cut-off runner left with no end is read:
// its steps lie within a day of its start, since no window spans the hour the entry keeps clear.
// Gives the window's end as a step time: its own, or the last its steps give.
std::expected<std::string, std::string> check_step_times(const std::vector<ReportTable>& tables,
                                                         const StepRecord& record) {
  const ReportTable& table = *std::ranges::find(tables, "simd_rerun_steps", &ReportTable::name);
  if (!is_utc_time(record.start) || (gives_end(record) && !is_utc_time(record.end))) {
    return std::unexpected(record.path +
                           ": it does not give the UTC times its window started at "
                           "and ended at (started_at, ended_at)");
  }
  const std::string low = step_time(record.start);
  const std::string high = gives_end(record) ? step_time(record.end) : day_after(low);
  std::string last = low;
  for (const ReportRow& row : table.rows) {
    const bool ran = cell_of(tables, table.name, row.key, "status") == "ran";
    for (const std::string_view column : {"started", "ended"}) {
      const auto at = cell_of(tables, table.name, row.key, column);
      if (!at) {
        return std::unexpected(record.path + ": " + at.error());
      }
      if (*at == "none" && !ran) {
        continue;
      }
      if (at->size() != low.size() || *at < low || *at > high) {
        std::string why = record.path;
        why.append(": step ").append(row.key).append(" ").append(column).append(" at ");
        why.append(*at).append(", not within its window, ").append(low).append(" to ");
        return std::unexpected(why.append(high));
      }
      last = std::max(last, *at);
    }
  }
  return gives_end(record) ? high : last;
}

// A header's value of a host's software: letters, digits and the marks of a version, a digit among
// them; not empty, `none` or `unknown`.
bool is_host_value(std::string_view text) {
  static constexpr std::string_view kMarks = "._+~:-";
  return std::ranges::any_of(text, is_digit) &&
         std::ranges::all_of(text, [](char c) { return is_alnum(c) || kMarks.contains(c); });
}

// Whether a record's header gives a value of `word` at the window's start and one at its end: on
// two lines (kernel_start and kernel_end, as the runner writes them, or _before and _after), or on
// the one line `word` as "<value> <value>" or "start <value>, end <value>". The entry names none.
bool host_at_both(const ResultsFile& file, const std::string& word) {
  std::string line(file.value(word).value_or(""));
  std::ranges::replace_if(line, [](char c) { return c == ',' || c == ';' || c == '='; }, ' ');
  std::istringstream in(line);
  const std::vector<std::string> words{std::istream_iterator<std::string>(in), {}};
  const auto value_at = [&words](std::size_t i) { return is_host_value(words[i]); };
  if (words.size() == 2 && value_at(0) && value_at(1)) {
    return true;
  }
  return std::ranges::any_of(std::array{std::pair{"start", "end"}, std::pair{"before", "after"}},
                             [&](const auto& ends) {
                               const auto& [first, last] = ends;
                               return (is_host_value(file.value(word + "_" + first).value_or("")) &&
                                       is_host_value(file.value(word + "_" + last).value_or(""))) ||
                                      (words.size() == 4 && words[0] == first && words[2] == last &&
                                       value_at(1) && value_at(3));
                             });
}

// What the entry asks of a later window's record on its host: the control it registers, and the
// kernel, the libc6 version and the microcode revision at the window's start and at its end.
std::expected<void, std::string> check_registered_window(std::string_view label,
                                                         const ResultsFile& file,
                                                         const StepRecord& record) {
  if (label != kLaterHost) {
    return {};
  }
  for (const std::string_view word : kHostLines) {
    if (!host_at_both(file, std::string(word))) {
      std::string why = record.path;
      why.append(": its header does not give the ").append(word);
      return std::unexpected(why.append(" at its start and at its end"));
    }
  }
  if (record.control && record.control->first != kLaterControl) {
    return std::unexpected(record.path + ": its control is " + record.control->first + ", not " +
                           std::string(kLaterControl) + ", the one registered");
  }
  return {};
}

// Both, of a later window's record; nothing of the first's.
std::expected<void, std::string> check_later_window(bool later, std::string_view label,
                                                    const ResultsFile& file,
                                                    const std::vector<ReportTable>& tables,
                                                    StepRecord& record) {
  if (!later) {
    return {};
  }
  return check_registered_window(label, file, record).and_then([&] {
    return check_step_times(tables, record).transform([&record](const std::string& end) {
      record.last = end;
    });
  });
}

// One step record of the host, of either kind. A later window's gives its own count of steps, a
// start, an end, and in the column role of each row `named`, or `control` in the last alone.
std::expected<StepRecord, std::string> read_step_record(std::string_view label,
                                                        const HostFiles& host,
                                                        const std::optional<std::string>& pin,
                                                        const std::string& path,
                                                        const std::string& text) {
  const auto file = parse_results_file(text);
  const auto tables = record_tables(path, text);
  if (!tables) {
    return std::unexpected(tables.error());
  }
  const auto table = std::ranges::find(*tables, "simd_rerun_steps", &ReportTable::name);
  if (table == tables->end()) {
    return std::unexpected(path + " has no table simd_rerun_steps");
  }
  if (auto held = check_step_record(label, host, pin, path, *file); !held) {
    return std::unexpected(held.error());
  }
  const bool later = file->value("record") == kLaterRecord;
  if (!later && file->value("record") != kFirstRecord) {
    return std::unexpected(path + ": its record line is neither " + std::string(kFirstRecord) +
                           " nor " + std::string(kLaterRecord));
  }
  StepRecord out{.path = path,
                 .commit = std::string(file->required("commit")),
                 .start = std::string(file->value("started_at").value_or("")),
                 .end = std::string(file->value("ended_at").value_or("")),
                 .last = {},
                 .steps = {},
                 .control = std::nullopt};
  if (later && file->value("steps") != std::to_string(table->rows.size())) {
    return std::unexpected(path + ": it gives " + std::string(file->value("steps").value_or("no")) +
                           " steps and names " + std::to_string(table->rows.size()));
  }
  for (const ReportRow& row : table->rows) {
    auto state = step_state(*tables, path, row.key);
    if (!state) {
      return std::unexpected(state.error());
    }
    const auto control = later ? is_control(*tables, path, row.key, &row == &table->rows.back())
                               : std::expected<bool, std::string>(false);
    if (!control) {
      return std::unexpected(control.error());
    }
    if (later && state->ran) {
      auto named = later_file(*tables, path, row.key);
      if (!named) {
        return std::unexpected(named.error());
      }
      state->file = std::move(*named);
    }
    if (*control) {
      out.control = {row.key, std::move(*state)};
    } else {
      out.steps.emplace_back(row.key, std::move(*state));
    }
  }
  if (auto held = check_later_window(later, label, *file, *tables, out); !held) {
    return std::unexpected(held.error());
  }
  return out;
}

// The first record's own times, asked once a later window's stands beside it.
std::expected<void, std::string> check_first_times(const DocsInputs& inputs, StepRecord& first) {
  const auto tables = record_tables(first.path, inputs.run_records.at(first.path));
  if (!tables) {
    return std::unexpected(tables.error());
  }
  return check_step_times(*tables, first).transform([&first](const std::string& end) {
    first.last = end;
  });
}

// A later window's record is of the first's binaries, at its own start and at its end.
std::expected<void, std::string> check_binaries(const DocsInputs& inputs, const StepRecord& first,
                                                const StepRecord& later) {
  const auto a = parse_results_file(inputs.run_records.at(first.path));
  const auto b = parse_results_file(inputs.run_records.at(later.path));
  for (const std::string binary : {"binary_sha256", "second_binary_sha256"}) {
    const auto wanted = a->value(binary + "_before");
    if (!wanted || b->value(binary + "_before") != wanted ||
        b->value(binary + "_after") != wanted) {
      return std::unexpected(later.path + ": its " + binary + " is not that of " + first.path +
                             ", before its first step and after its last");
    }
  }
  return {};
}

// Takes the steps of the record at `window` over those of the records before it: it names only
// steps that the first gives as withdrawn and none before it as ran, and one control that the first
// gives as ran.
std::expected<void, std::string> take_window(RunWindows& out, std::size_t window) {
  const StepRecord& later = out.records[window];
  const StepRecord& first = out.records.front();
  const StepRecord& before = out.records[window - 1];
  if (step_time(later.start) <= before.last) {
    return std::unexpected(later.path + ": it started at " + later.start + ", not after " +
                           before.path + ", which ended at " + before.last);
  }
  for (const auto& [step, state] : later.steps) {
    const auto known = out.steps.find(step);
    if (known == out.steps.end()) {
      return std::unexpected(later.path + " names " + step + ", which is no step of " + first.path);
    }
    if (known->second.ran) {
      return std::unexpected(later.path + " names " + step + ", which " +
                             out.records[known->second.window].path + " gives as ran");
    }
    known->second = state;
    known->second.window = window;
  }
  if (!later.control) {
    return {};
  }
  const auto ran = std::ranges::find(first.steps, later.control->first,
                                     &std::pair<std::string, StepState>::first);
  if (ran == first.steps.end() || !ran->second.ran) {
    return std::unexpected(later.path + ": its control " + later.control->first +
                           " is no step that " + first.path + " gives as ran");
  }
  return {};
}

// A host's step records: one of the run's 32 steps, and those of later windows beside it.
std::expected<RunWindows, std::string> run_windows(const DocsInputs& inputs,
                                                   const std::string& label,
                                                   const HostFiles& host) {
  const std::string start =
      "results/" + label + std::string(kRecordsDir) + std::string(kStepRecordPrefix);
  const auto pin = simd_pin(inputs);
  RunWindows out;
  std::vector<StepRecord> later;
  for (const auto& [path, text] : inputs.run_records) {
    if (!path.starts_with(start)) {
      continue;
    }
    auto record = read_step_record(label, host, pin, path, text);
    if (!record) {
      return std::unexpected(record.error());
    }
    const bool named = parse_results_file(text)->value("record") == kLaterRecord;
    if (!named && !out.records.empty()) {
      std::string both = out.records.front().path;
      both.append(" and ").append(path).append(" are both the record of the run's 32 steps on ");
      both.append(label).append(": a host has one, and a later window's is of its own kind");
      return std::unexpected(std::move(both));
    }
    (named ? later : out.records).push_back(std::move(*record));
  }
  if (out.records.empty()) {
    return later.empty()
               ? std::expected<RunWindows, std::string>(std::move(out))
               : std::unexpected(later.front().path + " is a later window's record, and " + label +
                                 " has no record of the run's 32 steps");
  }
  for (const auto& [step, state] : out.records.front().steps) {
    out.steps[step] = state;
  }
  if (!later.empty()) {
    if (auto held = check_first_times(inputs, out.records.front()); !held) {
      return std::unexpected(held.error());
    }
  }
  std::ranges::sort(later, {}, &StepRecord::start);
  for (StepRecord& record : later) {
    if (auto same = check_binaries(inputs, out.records.front(), record); !same) {
      return std::unexpected(same.error());
    }
    out.records.push_back(std::move(record));
    if (auto taken = take_window(out, out.records.size() - 1); !taken) {
      return std::unexpected(taken.error());
    }
  }
  return out;
}

// Why file `name` of a step may not stand, as the step's latest record gives it, or nothing.
std::string file_refusal(const std::string& name, const std::string& step, const StepState& state,
                         const std::string& path) {
  if (!state.ran && !state.reason.empty()) {
    return " is a file of step " + step + ", which " + path +
           " says was withdrawn: a withdrawn step has no file";
  }
  if (state.window > 0 && name != state.file) {
    return " is a file of step " + step + ", for which " + path + " names " + state.file;
  }
  return {};
}

// The host's results files against its windows: no file of a step whose latest record withdrew it,
// the one file a later window's record names for each step it ran, and no control's file.
std::expected<void, std::string> check_window_files(std::string_view label, const HostFiles& host,
                                                    const RunWindows& windows) {
  std::string at = "results/" + std::string(label) + "/";
  std::set<std::string, std::less<>> filed;
  for (const ResultsEntry& e : host.results) {
    const auto step = windows.steps.find(step_of(e.name));
    if (step == windows.steps.end() ||
        e.file.required("commit") != windows.records.front().commit) {
      continue;
    }
    const std::string refused =
        file_refusal(e.name, step->first, step->second, windows.records[step->second.window].path);
    if (!refused.empty()) {
      return std::unexpected(at.append(e.name).append(refused));
    }
    filed.insert(e.name);
  }
  for (const auto& [step, state] : windows.steps) {
    if (state.window > 0 && state.ran && !filed.contains(state.file)) {
      std::string gives = windows.records[state.window].path;
      gives.append(" gives step ").append(step).append(" as ran, and its file ").append(at);
      return std::unexpected(gives.append(state.file).append(" is not there"));
    }
  }
  for (const StepRecord& record : windows.records) {
    if (record.control &&
        std::ranges::contains(host.results, record.control->second.file, &ResultsEntry::name)) {
      at.append(record.control->second.file).append(" is the file of the control of ");
      at.append(record.path).append(": it is kept in records/, never among the run's files");
      return std::unexpected(std::move(at));
    }
  }
  return {};
}

// "2026-12-02 and 2026-12-05": the dates, in order, of the windows of those of `steps` that ran,
// when there are two or more windows; else nothing.
std::vector<std::string> window_dates(const RunWindows& windows,
                                      const std::set<std::string, std::less<>>& steps) {
  std::set<std::size_t> read;
  for (const std::string& step : steps) {
    const auto state = windows.steps.find(step);
    if (state != windows.steps.end() && state->second.ran) {
      read.insert(state->second.window);
    }
  }
  std::vector<std::string> out;
  for (const std::size_t window : read.size() > 1 ? read : std::set<std::size_t>{}) {
    out.push_back(window_date(windows.records[window]));
  }
  return out;
}

constexpr std::string_view kWindowsTable = "rerun_windows";

}  // namespace

std::string windows_words(const std::vector<std::string>& dates) {
  return dates.empty()
             ? std::string()
             : "rows of different windows, of " + joined(dates) +
                   " (the summary's table of the windows, `" + std::string(kWindowsTable) + "`)";
}

namespace {

// The same for a line of the summary's `table` that reads `steps`, once the host has a later
// window: the line's own cell must give what the step records do.
std::expected<std::string, std::string> held_windows(
    const std::vector<ReportTable>& tables, std::string_view table, std::string_view key,
    const RunWindows& windows, const std::set<std::string, std::less<>>& steps) {
  if (windows.records.size() < 2) {
    return std::string();
  }
  const std::vector<std::string> dates = window_dates(windows, steps);
  std::string wanted = dates.empty() ? "none" : "different-windows:";
  for (std::size_t i = 0; i < dates.size(); ++i) {
    wanted += (i == 0 ? "" : "+") + dates[i];
  }
  const auto said = cell_of(tables, table, key, "windows");
  if (!said || *said != wanted) {
    return std::unexpected(std::string(table) + ", " + std::string(key) + ": " +
                           (said ? "its windows are " + *said : said.error()) +
                           ", and the host's step records give " + wanted);
  }
  return windows_words(dates);
}

// What became of a later window's control.
std::string control_words(const StepRecord& record) {
  if (!record.control) {
    return " It had no control: the difference between the two windows is not measured.";
  }
  const auto& [step, state] = *record.control;
  return " Its control, `" + step + "`, " +
         (state.ran ? "ran, and that step's row on these pages stays the first window's."
                    : "was withdrawn (" + state.reason +
                          "): the difference between the two windows is not measured.");
}

// One step record's sentence: how many steps it names, each withdrawn one with the record's reason
// and whether a later record gives it as ran, and what became of a later window's control.
std::string steps_sentence(const RunWindows& windows, std::size_t window) {
  const StepRecord& record = windows.records[window];
  std::vector<std::string> withdrawn;
  bool absent = false;
  for (const auto& [step, state] : record.steps) {
    if (state.reason.empty()) {
      continue;
    }
    const StepState& last = windows.steps.at(step);
    absent = absent || !last.ran;
    withdrawn.push_back(
        "`" + step + "` (" + state.reason + "; " +
        (last.ran ? "the later record " + record_link(windows.records[last.window].path) + ", of " +
                        window_date(windows.records[last.window]) + ", gives it as ran)"
                  : "no later record gives it as ran)"));
  }
  std::string out =
      window == 0
          ? "\nThe step record of the run at `" + short_commit(record.commit) + "` on this host ("
          : "\nThe step record of a later window of that run, of " + window_date(record) + " (";
  out += record_link(record.path) + ") names " + count_of(record.steps.size(), "step");
  if (withdrawn.empty()) {
    out += ", none withdrawn.";
  } else {
    out += ", " + std::to_string(withdrawn.size()) + " of them withdrawn: ";
    for (std::size_t i = 0; i < withdrawn.size(); ++i) {
      out += (i == 0 ? "" : "; ") + withdrawn[i];
    }
    out += '.';
  }
  if (absent) {
    out +=
        " A withdrawn step that no later record gives as ran has no file; its rows are absent from "
        "these pages, and no row of the earlier commit stands in their place.";
  }
  if (window > 0) {
    out += control_words(record);
  }
  return out + "\n";
}

// The host's summary, checked against the host's files and step records: its host, its run
// commit that of every corrected-bench file among the host's results, and its step record there.
std::expected<std::optional<ResultsFile>, std::string> host_summary(const DocsInputs& inputs,
                                                                    std::string_view label,
                                                                    const HostFiles& host) {
  const std::string path = "results/" + std::string(label) + std::string(kSummaryPath);
  const auto text = inputs.run_records.find(path);
  if (text == inputs.run_records.end()) {
    const bool corrected = std::ranges::any_of(
        host.results, [](const ResultsEntry& e) { return is_corrected_simd(e.file); });
    if (corrected) {
      return std::unexpected(path + " is missing, and " + std::string(label) +
                             " has files of the corrected SIMD bench: registered run 5's summary "
                             "is committed with them");
    }
    return std::nullopt;
  }
  auto file = parse_results_file(text->second);
  if (!file || file->value("summary") != kSummaryKind) {
    return std::unexpected(path + " is not a " + std::string(kSummaryKind) + " summary");
  }
  if (file->value("host_label") != label) {
    return std::unexpected(path + " is the summary of " +
                           std::string(file->required("host_label")) + ", not of " +
                           std::string(label));
  }
  if (!file->value("binary_sha256")) {
    return std::unexpected(path + " has no binary_sha256: a summary names its binary");
  }
  const std::string commit(file->required("run_commit"));
  if (const auto run = run_commit_of(host); !run || *run != commit) {
    return std::unexpected(path + ": its run commit " + short_commit(commit) +
                           " is not the commit of " + std::string(label) +
                           "'s files of the corrected SIMD bench");
  }
  const std::string steps =
      "results/" + std::string(label) + std::string(kRecordsDir) + std::string(kStepRecordPrefix);
  const bool stepped = std::ranges::any_of(inputs.run_records, [&](const auto& record) {
    const auto f = parse_results_file(record.second);
    return record.first.starts_with(steps) && f && f->value("record") == kFirstRecord &&
           f->value("commit") == commit && f->value("host_label") == label &&
           f->value("binary_sha256_before") == file->value("binary_sha256");
  });
  if (!stepped) {
    return std::unexpected(no_step_record(label, commit));
  }
  return std::optional<ResultsFile>(std::move(*file));
}

// The opening of a refusal of a target's rows on a host: "results/verdicts.csv: RNG-4 on <host>: ".
std::string summary_where(std::string_view label, std::string_view target) {
  return "results/verdicts.csv: " + std::string(target) + " on " + std::string(label) + ": ";
}

// The steps of the run that a row cites, by step name (its files of the run's commit).
std::set<std::string, std::less<>> run_steps_cited(const VerdictRow& row, const HostFiles& host,
                                                   std::string_view commit) {
  std::set<std::string, std::less<>> out;
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    const std::string name = path.substr(path.rfind('/') + 1);
    const auto e = std::ranges::find(host.results, name, &ResultsEntry::name);
    if (e != host.results.end() && e->file.required("commit") == commit) {
      out.insert(step_of(name));
    }
  }
  return out;
}

// The step of the widest lane count of a kernel in the host's run: "simd-math-<kernel>-lanes-<N>",
// N the lane ceiling (simd_lane_ceiling) of the host's files of the run, which agree on it.
std::expected<std::string, std::string> widest_step(const HostFiles& host, std::string_view commit,
                                                    std::string_view kernel) {
  std::set<std::string, std::less<>> ceilings;  // each file's leading lane count ("4 double ...")
  for (const ResultsEntry& e : host.results) {
    if (is_corrected_simd(e.file) && e.file.required("commit") == commit) {
      const std::string_view value = e.file.required("simd_lane_ceiling");
      const auto digits = std::ranges::find_if_not(value, is_digit) - value.begin();
      ceilings.emplace(value.substr(0, static_cast<std::size_t>(digits)));
    }
  }
  if (ceilings.size() != 1 || ceilings.begin()->empty()) {
    return std::unexpected("the files of the run at " + short_commit(commit) +
                           " do not agree on one lane ceiling (simd_lane_ceiling)");
  }
  return "simd-math-" + std::string(kernel) + "-lanes-" + *ceilings.begin();
}

bool judged_word(const VerdictRow& row) { return row.verdict == "met" || row.verdict == "missed"; }

// The condition, as results/verdicts.csv words it, of the row of a target that the summary
// judges: RNG-4's scalar bar of 47 cycles, and RNG-1's one bar, which has no condition.
std::string_view judged_condition(std::string_view target) {
  return target == "RNG-4" ? "47 scalar" : "";
}

// The rows of a target the summary judges, on its host: the row of the condition it judges.
struct SummaryRows {
  std::vector<const VerdictRow*> judged;
  std::string widest;                            // the widest lanes' step of the run
  std::string reason;                            // the step record's, when that step was withdrawn
  const VerdictRow* unjudged_stretch = nullptr;  // RNG-4's stretch, its widest step withdrawn
};

// Every row of the target on the host: a split or marked row is refused; a row of the condition
// the summary judges is its row; a row with neither met nor missed is a context row, which the
// summary does not judge; RNG-4's stretch, a met or missed row whose condition begins "stretch"
// and whose files of the run are the widest lanes' file of the kernel alone, is judged as
// before, at most one; any other met or missed row is refused.
std::string row_named(const VerdictRow& row) {
  return "the row (" + (row.condition.empty() ? "-" : row.condition) + ")";
}

// A row of a summary target other than the row it judges: RNG-4's stretch on the widest lanes'
// file alone (true); a context row with neither word, or the stretch with neither word when its
// widest step was withdrawn, kept in `out` (false); refused otherwise.
std::expected<bool, std::string> other_summary_row(const VerdictRow& row, const std::string& at,
                                                   std::string_view target, const HostFiles& host,
                                                   std::string_view commit, bool widest_ran,
                                                   SummaryRows& out) {
  const bool stretch_row = target == "RNG-4" && row.condition.starts_with("stretch");
  std::string says = at + row_named(row) + " says " + row.verdict;
  if (stretch_row && judged_word(row) == !widest_ran) {
    return std::unexpected(
        says.append(": the stretch is judged on the widest lanes' file (")
            .append(out.widest)
            .append(widest_ran ? "), which the run has: the row says met or missed"
                               : "), whose step was withdrawn: the row has neither met nor "
                                 "missed, and the page says why"));
  }
  if (!judged_word(row)) {
    // a context row, which the summary does not judge, or the stretch, its widest step withdrawn
    out.unjudged_stretch = stretch_row ? &row : out.unjudged_stretch;
    return false;
  }
  const auto cited = run_steps_cited(row, host, commit);
  const bool stretch = stretch_row && cited.size() == 1 && cited.contains(out.widest);
  if (!stretch) {
    return std::unexpected(says.append(": a met or missed row of a target the summary judges is "
                                       "the row of the condition it judges, or RNG-4's stretch on "
                                       "the widest lanes' file alone (")
                               .append(out.widest)
                               .append(")"));
  }
  return true;
}

std::expected<SummaryRows, std::string> summary_rows(std::string_view label, const HostFiles& host,
                                                     const std::vector<VerdictRow>& verdicts,
                                                     std::string_view commit,
                                                     std::string_view target,
                                                     std::string_view kernel,
                                                     const RunRecords& runs) {
  const std::string at = summary_where(label, target);
  const auto widest_of = widest_step(host, commit, kernel);
  if (!widest_of) {
    return std::unexpected(at + widest_of.error());
  }
  const std::string& widest = *widest_of;
  const bool widest_ran = std::ranges::any_of(host.results, [&](const ResultsEntry& e) {
    return step_of(e.name) == widest && e.file.required("commit") == commit;
  });
  const auto withdrawn = runs.withdrawn.find(widest);
  if (target == "RNG-4" && !widest_ran && withdrawn == runs.withdrawn.end()) {
    return std::unexpected(at + "the run has no file of its widest lanes' step " + widest +
                           ", and no step record of the host names that step withdrawn");
  }
  SummaryRows out{
      .judged = {},
      .widest = widest,
      .reason = widest_ran || withdrawn == runs.withdrawn.end() ? std::string() : withdrawn->second,
      .unjudged_stretch = nullptr};
  std::size_t stretches = 0;
  for (const VerdictRow& row : verdicts) {
    if (row.target != target || row.host != label) {
      continue;
    }
    if (row.verdict == "split" || row.verdict == "marked") {
      return std::unexpected(at + row_named(row) + " is " + row.verdict +
                             ", whose runs print met or missed: under registered run 5's summary a "
                             "row of the target is the summary's, the stretch's or a context row "
                             "with neither word");
    }
    if (row.condition == judged_condition(target)) {
      out.judged.push_back(&row);
      continue;
    }
    const auto stretch = other_summary_row(row, at, target, host, commit, widest_ran, out);
    if (!stretch) {
      return std::unexpected(stretch.error());
    }
    if (*stretch && ++stretches > 1) {
      return std::unexpected(
          std::string(at).append("two stretch rows on the widest lanes' file ").append(widest));
    }
  }
  return out;
}

// The summary's verdict of one target held against the host's verdict rows (summary_rows): the
// row of the condition it judges, exactly one. Met or missed: that row has the summary's word and
// cites the run's novec file and its plain file when that step ran. Not judged: that row has
// neither word, and the pages say why beside it alone.
std::expected<void, std::string> hold_summary_verdict(
    std::string_view label, const HostFiles& host, const std::vector<VerdictRow>& verdicts,
    std::string_view commit, std::string_view target, std::string_view verdict,
    const std::string& link, const std::string& figures, RunRecords& out) {
  const auto kernel = summary_kernel(target);
  if (!kernel) {
    return std::unexpected("the summary of " + std::string(label) + " judges " +
                           std::string(target) + ", whose kernel the tool does not know");
  }
  const auto rows = summary_rows(label, host, verdicts, commit, target, *kernel, out);
  if (!rows) {
    return std::unexpected(rows.error());
  }
  const std::string at = summary_where(label, target);
  const std::string condition = "\"" + std::string(judged_condition(target)) + "\"";
  if (rows->judged.empty()) {
    return std::unexpected(at + "no row of the condition " + condition +
                           ", which the summary judges");
  }
  if (rows->unjudged_stretch != nullptr) {
    out.why[rows->unjudged_stretch] =
        "not judged under registered run 5 (" + link + "): the step `" + rows->widest +
        "`, on whose file the stretch is judged, was withdrawn (" + rows->reason + ")";
  }
  const VerdictRow& row = *rows->judged.front();
  const std::string novec = "simd-math-" + std::string(*kernel) + "-novec";
  const std::string plain = "simd-math-" + std::string(*kernel) + "-plain";
  if (verdict.starts_with(kNotJudged)) {
    if (judged_word(row)) {
      return std::unexpected(at + "the summary does not judge it (" + std::string(verdict) +
                             "), and its row says " + row.verdict);
    }
    const std::string why = verdict == "not-judged-withdrawn"
                                ? "the step `" + novec + "` was withdrawn"
                                : "the host has no vectorisation record of its measured build";
    out.why[&row] = "not judged by registered run 5's summary (" + link + "): " + why;
    return {};
  }
  if (row.verdict != verdict) {
    return std::unexpected(at + "the row says " + row.verdict + ", and the summary (" + link +
                           ") says " + std::string(verdict));
  }
  const auto cited = run_steps_cited(row, host, commit);
  if (!cited.contains(novec)) {
    return std::unexpected(at + "the row does not cite the run's file of " + novec +
                           ", on which the summary judges it");
  }
  const bool plain_ran = std::ranges::any_of(host.results, [&](const ResultsEntry& e) {
    return step_of(e.name) == plain && e.file.required("commit") == commit;
  });
  if (plain_ran && !cited.contains(plain)) {
    return std::unexpected(at + "the row does not cite the run's file of " + plain +
                           ", which the verdict is given with");
  }
  out.figures[&row] = figures;
  return {};
}

// --- the figures of registered run 5 beside the rows that cite its files ---

// The first file of registered run 5 (a corrected-bench file among the host's results) a row
// cites, or none.
std::optional<std::string> run_file_cited(const VerdictRow& row, const HostFiles& host) {
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    std::string name = path.substr(path.rfind('/') + 1);
    const auto e = std::ranges::find(host.results, name, &ResultsEntry::name);
    if (e != host.results.end() && is_corrected_simd(e->file)) {
      return name;
    }
  }
  return std::nullopt;
}

// One row's hand cells under registered run 5: a row citing a file of the run has empty withdrawn
// and rerun cells and no number in its note; on a host with its summary, the row of the condition
// a summary target's summary judges holds no number in its note, whether or not it cites a file.
std::expected<void, std::string> check_run_cells(const VerdictRow& row, const HostFiles& host,
                                                 bool summarised) {
  const std::string where = "results/verdicts.csv: " + row.target + " on " + row.host + " (" +
                            (row.condition.empty() ? std::string("-") : row.condition) + "): ";
  const auto name = run_file_cited(row, host);
  if (name && (!row.withdrawn.empty() || !row.rerun.empty())) {
    return std::unexpected(where + "it cites " + *name +
                           ", a file of registered run 5, and its withdrawn or rerun cell is not "
                           "empty: the run's figures reach the pages from its files and summary "
                           "alone");
  }
  if (count_numbers(row.note) == 0) {
    return {};
  }
  if (name) {
    return std::unexpected(where + "its note holds a figure, and it cites " + *name +
                           ", a file of registered run 5, whose figures the pages generate from "
                           "its files and summary; a note on such a row holds words only");
  }
  if (summarised && summary_kernel(row.target) && row.condition == judged_condition(row.target)) {
    return std::unexpected(where +
                           "its note holds a figure, and it is the row registered run 5's summary "
                           "judges on a host with its summary, whose figures the pages generate; "
                           "a note on such a row holds words only");
  }
  return {};
}

std::expected<void, std::string> check_run_notes(const DocsInputs& inputs,
                                                 const std::vector<VerdictRow>& verdicts,
                                                 const Hosts& hosts) {
  for (const VerdictRow& row : verdicts) {
    const auto host = hosts.find(row.host);
    if (host == hosts.end()) {
      continue;
    }
    const bool summarised =
        inputs.run_records.contains("results/" + row.host + std::string(kSummaryPath));
    if (auto held = check_run_cells(row, host->second, summarised); !held) {
      return held;
    }
  }
  return {};
}

// Why the summary does not judge a figure, from its mark: the summary's reason, or the record's
// absence.
std::string not_judged(std::string_view mark, std::string_view reason) {
  std::string out = "not judged (";
  out += mark;
  if (mark == "not-judged-no-record") {
    out += ": the host has no vectorisation record of its measured build";
  } else if (!reason.empty() && reason != "none") {
    out += ": ";
    out += reason;
  }
  out += ')';
  return out;
}

// One ratio of SIMD-1 as the summary gives it: "<what> <ratio>", or why it is not given.
std::string ratio_words(std::string_view what, std::string_view value, std::string_view reason) {
  if (value.starts_with("not-judged")) {  // the pricing table's mark has no suffix
    return std::string(what) + " " + not_judged(value, reason);
  }
  if (value == "not-vectorised") {
    return std::string(what) + " not given (the plain loop is not vectorised)";
  }
  return std::string(what) + " " + std::string(value);
}

// The cells of one row of a summary's table, by column; refused when one is missing.
std::expected<std::map<std::string, std::string, std::less<>>, std::string> summary_cells(
    const std::vector<ReportTable>& tables, std::string_view table, std::string_view key,
    std::initializer_list<std::string_view> columns) {
  std::map<std::string, std::string, std::less<>> out;
  for (const std::string_view column : columns) {
    auto value = cell_of(tables, table, key, column);
    if (!value) {
      return std::unexpected(value.error());
    }
    out.emplace(column, std::move(*value));
  }
  return out;
}

// The straight-line sites the summary's rerun_record_slp gives for one loop ("<loop>.<n>", or the
// one row "<loop>.0" for none), in words.
std::expected<std::string, std::string> loop_sites(const std::vector<ReportTable>& tables,
                                                   const std::string& loop) {
  const auto slp = std::ranges::find(tables, "rerun_record_slp", &ReportTable::name);
  std::vector<std::string> sites;
  bool listed = false;
  for (const ReportRow& row : slp == tables.end() ? std::vector<ReportRow>{} : slp->rows) {
    if (!row.key.starts_with(loop + ".")) {
      continue;
    }
    listed = true;
    if (row.key == loop + ".0") {
      continue;
    }
    const auto site =
        summary_cells(tables, "rerun_record_slp", row.key, {"function", "source_line"});
    if (!site) {
      return std::unexpected(site.error());
    }
    sites.push_back("`" + site->at("function") + "` at `" + site->at("source_line") + "`");
  }
  if (!listed) {
    return std::unexpected("no row " + loop + ".<n> in rerun_record_slp");
  }
  if (sites.empty()) {
    return std::string("no straight-line site");
  }
  std::string out = "its straight-line sites: ";
  for (std::size_t i = 0; i < sites.size(); ++i) {
    out += (i == 0 ? "" : ", ") + sites[i];
  }
  return out;
}

// One loop's line of the compiler's record as the summary copies it (rerun_record), in words:
// whether and how wide it was vectorised, whether the kernel (RNG-1: the generator) was inlined
// into it, and its straight-line sites.
std::expected<std::string, std::string> loop_words(const std::vector<ReportTable>& tables,
                                                   std::string_view kernel, std::string_view form) {
  const std::string loop = std::string(kernel) + "-" + std::string(form);
  const auto c = summary_cells(tables, "rerun_record", loop,
                               {"vectorised", "width", "inlined", "out_of_line"});
  if (!c) {
    return std::unexpected(c.error());
  }
  const std::string& vectorised = c->at("vectorised");
  const std::string& inlined = c->at("inlined");
  const bool generator = kernel == "philox" || kernel == "xoshiro256pp";
  const std::string what = generator ? "the generator" : "the kernel";
  std::string out = "its loop ";
  if (vectorised == "yes") {
    out += "vectorised " + c->at("width") + " wide";
  } else if (vectorised == "in_part") {
    out += "vectorised in part, up to " + c->at("width") + " wide";
  } else if (vectorised == "no") {
    out += "not vectorised";
  } else {
    return std::unexpected("rerun_record, " + loop + ": vectorised is " + vectorised);
  }
  if (inlined == "yes") {
    out += ", " + what + " inlined into it";
  } else if (inlined == "no") {
    std::string calls;
    for (const char ch : c->at("out_of_line")) {
      calls += ch == '+' ? std::string("`, `") : std::string(1, ch);
    }
    out += ", " + what + " not wholly inlined: `" + calls + "` called out of line";
  } else if (inlined == "none") {
    out += ", " + what + " called through a pointer";
  } else {
    return std::unexpected("rerun_record, " + loop + ": inlined is " + inlined);
  }
  const auto sites = loop_sites(tables, loop);
  if (!sites) {
    return std::unexpected(sites.error());
  }
  return out + ", " + *sites;
}

// The cv the tool reads for each row of the summary's rerun_rows that names a file, by the row's
// key, from that file of the host: its one benchmark row, or the row the key names. The summary's
// unsteady cell must be the tool's reading, and every unsteady row of a file of the run (a
// corrected-bench file of the run's commit) must be a row the summary says is unsteady: the two
// lists of unsteady rows are one list. Refused otherwise, naming the row.
// One row of rerun_rows (key `key`) that names file `file`: the name of its row in that file and
// the cv the tool reads there, the summary's unsteady cell `said` being the tool's reading.
// Refused otherwise.
std::expected<std::pair<std::string, double>, std::string> run_row_cv(const HostFiles& host,
                                                                      const std::string& key,
                                                                      const std::string& file,
                                                                      const std::string& said) {
  const std::string at = "rerun_rows, " + key + ": ";
  const auto entry = std::ranges::find(host.results, file, &ResultsEntry::name);
  if (entry == host.results.end()) {
    return std::unexpected(at + "its file " + file + " is not among the host's results");
  }
  const std::string name = entry->benchmarks.size() == 1 ? entry->benchmarks.front() : key;
  const auto cv = entry->cv.find(name);
  if (cv == entry->cv.end()) {
    return std::unexpected(at + file + " has no cv of a row " + name);
  }
  const std::string unsteady = unsteady_words(cv->second).empty() ? "no" : "yes";
  if (said != unsteady) {
    return std::unexpected(at + "unsteady " + said + ", but the cv of " + name + " in " + file +
                           " is " + format("%.1f", cv->second * 100.0) + "% against the line of " +
                           format("%g", kUnsteadyCv * 100.0) + "%");
  }
  return std::pair{name, cv->second};
}

// The words refusing a summary that does not say that row `name` of `file`, a file of the run, is
// unsteady at cv `cv`.
std::string unsaid_unsteady(const std::string& name, const std::string& file, double cv) {
  return "rerun_rows does not say that " + name + " of " + file +
         ", a file of the run, is unsteady (cv " + format("%.1f", cv * 100.0) + "%)";
}

std::expected<std::map<std::string, double, std::less<>>, std::string> run_row_cvs(
    const HostFiles& host, const std::vector<ReportTable>& tables, std::string_view commit) {
  const auto table = std::ranges::find(tables, "rerun_rows", &ReportTable::name);
  if (table == tables.end()) {
    return std::unexpected("no table rerun_rows, so its unsteady rows cannot be held");
  }
  std::map<std::string, double, std::less<>> out;
  std::set<std::pair<std::string, std::string>, std::less<>> said;  // (file, row) said unsteady
  for (const ReportRow& row : table->rows) {
    const auto c = summary_cells(tables, "rerun_rows", row.key, {"file", "unsteady"});
    if (!c) {
      return std::unexpected(c.error());
    }
    if (c->at("file") == "none") {
      continue;  // a withdrawn step: no file
    }
    const auto read = run_row_cv(host, row.key, c->at("file"), c->at("unsteady"));
    if (!read) {
      return std::unexpected(read.error());
    }
    if (!unsteady_words(read->second).empty()) {
      said.emplace(c->at("file"), read->first);
    }
    out[row.key] = read->second;
  }
  for (const ResultsEntry& e : host.results) {
    if (!is_corrected_simd(e.file) || e.file.required("commit") != commit) {
      continue;
    }
    const auto unsaid = std::ranges::find_if(e.cv, [&](const auto& kv) {
      return !unsteady_words(kv.second).empty() && !said.contains({e.name, kv.first});
    });
    if (unsaid != e.cv.end()) {
      return std::unexpected(unsaid_unsteady(unsaid->first, e.name, unsaid->second));
    }
  }
  return out;
}

// The marks of the rows, by rerun_rows key, whose `kind` ("time" or "cycles") a figure of the run
// reads: each " (<key> unsteady, cv X.X%)", and each " (<key> outside its band: ...)" of a row
// whose code did not change.
std::string run_marks(const RunRecords& runs, std::string_view kind,
                      std::initializer_list<std::string> keys) {
  std::string out;
  const auto mark = [&out](const std::string& key, const std::string& words) {
    if (!words.empty()) {
      out += " (";
      out += key;
      out += ' ';
      out += words;
      out += ')';
    }
  };
  for (const std::string& key : keys) {
    const auto cv = runs.cv.find(key);
    mark(key, cv == runs.cv.end() ? std::string() : unsteady_words(cv->second));
    const auto outside = runs.outside.find(key + "." + std::string(kind));
    mark(key, outside == runs.outside.end() ? std::string() : outside->second);
  }
  return out;
}

// `value` in decimal digits, at most `digits` significant ones or, when `fixed`, after the point.
std::string digits_of(double value, int digits, bool fixed) {
  std::array<char, 32> buffer{};
  const auto end =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                    fixed ? std::chars_format::fixed : std::chars_format::general, digits);
  return {buffer.data(), end.ptr};
}

// How a per-kernel row's new time follows from its cycles and its clock, both runs' of the
// summary's rerun_clocks: the new time over the old is the cycles' ratio times the old clock over
// the new. The time's own `difference` must be that to 0.001. A row without a clock says nothing.
std::expected<std::string, std::string> clock_words(const std::vector<ReportTable>& tables,
                                                    const std::string& row,
                                                    const std::string& difference) {
  const auto table = std::ranges::find(tables, "rerun_clocks", &ReportTable::name);
  if (table == tables.end() || table->row(row) == nullptr) {
    return std::string();
  }
  const auto clocks = summary_cells(tables, "rerun_clocks", row, {"published", "new"});
  const auto cycles = summary_cells(tables, kUnchangedTable, row + ".cycles", {"difference"});
  if (!clocks || !cycles) {
    return std::unexpected(clocks ? cycles.error() : clocks.error());
  }
  const std::string& before = clocks->at("published");
  const std::string& now = clocks->at("new");
  const double more = 1 + parse_number(cycles->at("difference")).value_or(NAN);
  const double time = more * parse_number(before).value_or(NAN) / parse_number(now).value_or(NAN);
  if (!(std::abs(time - 1 - parse_number(difference).value_or(NAN)) <= 0.001)) {
    return std::unexpected("rerun_clocks, " + row +
                           ": its clocks and its cycles do not give its time's difference, " +
                           difference);
  }
  return ", which its clock (" + now + " against " + before +
         " GHz) and its cycles together give: " + digits_of(more, 6, false) + " x " + before +
         " / " + now + " = " + digits_of(time, 3, true) + " of the time before";
}

// The figures of the summary's rerun_unchanged, by name, that fell outside the band registered for
// a row whose code did not change, each with its words. A summary without the table has none.
std::expected<std::map<std::string, std::string, std::less<>>, std::string> outside_figures(
    const std::vector<ReportTable>& tables) {
  std::map<std::string, std::string, std::less<>> out;
  const auto table = std::ranges::find(tables, kUnchangedTable, &ReportTable::name);
  for (const ReportRow& row : table == tables.end() ? std::vector<ReportRow>{} : table->rows) {
    const auto c =
        summary_cells(tables, kUnchangedTable, row.key, {"figure", "difference", "band", "result"});
    if (!c) {
      return std::unexpected(c.error());
    }
    if (c->at("result") == "outside") {
      const std::string& difference = c->at("difference");
      const bool below = difference.starts_with('-');
      const std::string& figure = c->at("figure");
      const auto clock =
          figure == "time" ? clock_words(tables, row.key.substr(0, row.key.rfind('.')), difference)
                           : std::expected<std::string, std::string>();
      if (!clock) {
        return std::unexpected(clock.error());
      }
      out[row.key] = "outside its band: its " + figure + " a fraction " +
                     difference.substr(below ? 1 : 0) + (below ? " below" : " above") +
                     (figure == "cycles" ? " those" : " the one") + " published before, the band " +
                     c->at("band") + *clock;
    }
  }
  return out;
}

// What a row of the run whose name ends in a scalar form is registered to stand with: its loop.
std::optional<std::string> scalar_form_loop(std::string_view name) {
  constexpr std::string_view kMath = "simd-math.";
  const bool form = name.ends_with("-novec") || name.ends_with("-plain") ||
                    name.ends_with("-indirect") || name.ends_with("-scalar");
  if (!name.starts_with(kMath) || !form) {
    return std::nullopt;
  }
  return std::string(name.substr(kMath.size()));
}

// The first build's lines of the summary's rerun_record_pricer, in words: every loop of the scalar
// pricer's unit that its record reports vectorised, or that there is none.
std::expected<std::string, std::string> pricer_words(const std::vector<ReportTable>& tables) {
  constexpr std::string_view kTable = "rerun_record_pricer";
  constexpr std::string_view kBuild = "as-built.";
  const auto table = std::ranges::find(tables, kTable, &ReportTable::name);
  std::string out;
  bool none = false;
  for (const ReportRow& row : table == tables.end() ? std::vector<ReportRow>{} : table->rows) {
    if (!row.key.starts_with(kBuild)) {
      continue;
    }
    if (row.key == "as-built.none") {
      none = true;
      continue;
    }
    const auto c = summary_cells(tables, kTable, row.key, {"function", "source_line", "width"});
    if (!c) {
      return std::unexpected(c.error());
    }
    out += out.empty() ? "the pricer's unit has loops vectorised: `" : ", `";
    out += c->at("function") + "` at `" + c->at("source_line") + "` " + c->at("width") + " wide";
  }
  if (out.empty() && !none) {
    return std::unexpected("no row as-built.<loop> in " + std::string(kTable));
  }
  return out.empty() ? std::string("the pricer's unit has no vectorised loop") : out;
}

// The compiler's record a host's summary read its loops from (rerun_record_status, row record,
// column file): it is in the host's records/ and of the summary's host and binary.
std::expected<std::string, std::string> summary_record(const DocsInputs& inputs,
                                                       const std::string& label,
                                                       const std::vector<ReportTable>& tables,
                                                       const ResultsFile& summary) {
  const std::string at = "results/" + label + std::string(kSummaryPath) + ": ";
  const auto name = cell_of(tables, "rerun_record_status", "record", "file");
  if (!name) {
    return std::unexpected(at + name.error());
  }
  std::string path = "results/" + label + std::string(kRecordsDir) + *name;
  const auto text = inputs.run_records.find(path);
  if (!name->starts_with(kVectorisationPrefix) || text == inputs.run_records.end()) {
    return std::unexpected(at + "it names the compiler's record " + *name +
                           ", which is not in results/" + label + "/records/");
  }
  const auto file = parse_results_file(text->second);
  if (!file || file->value("binary_sha256") != summary.value("binary_sha256") ||
      file->value("host_label") != label) {
    return std::unexpected(path + " is not the compiler's record of " + label +
                           "'s measured binary, whose sha256 the summary gives");
  }
  return path;
}

// Every row of the run on the page named by a scalar form with its loop's line of the compiler's
// record, and every scalar pricing row of the first build with the pricer's lines, as the entry
// registers; a row whose line the summary does not hold is refused. Nothing where the summary
// names no record.
std::expected<void, std::string> loop_lines(const DocsInputs& inputs, const std::string& label,
                                            const HostFiles& host,
                                            const std::vector<ReportTable>& tables,
                                            const ResultsFile& summary, const HostBuilds& builds,
                                            RunRecords& runs) {
  const auto status = cell_of(tables, "rerun_record_status", "record", "status");
  if (!status || *status != "used") {
    return {};
  }
  const auto record = summary_record(inputs, label, tables, summary);
  if (!record) {
    return std::unexpected(record.error());
  }
  const auto refused = [&label](const ResultsEntry& e, const std::string& row,
                                const std::string& why) {
    return std::unexpected("results/" + label + std::string(kSummaryPath) + ": " + e.name +
                           ", row " + row + ": " + why);
  };
  for (const ResultsEntry& e : host.results) {
    const auto build = builds.builds.find(e.name);
    if (build == builds.builds.end() || build->second != Build::kFirst) {
      continue;
    }
    for (const std::string& name : e.benchmarks) {
      const auto loop = scalar_form_loop(name);
      if (!loop && !is_pricing_scalar(name)) {
        continue;
      }
      const std::size_t dash = loop ? loop->rfind('-') : 0;
      const auto words = loop ? loop_words(tables, loop->substr(0, dash), loop->substr(dash + 1))
                              : pricer_words(tables);
      if (!words) {
        return refused(e, name, words.error());
      }
      runs.loops[name] = *words;
    }
  }
  if (!runs.loops.empty()) {
    runs.reads[*record] =
        "the lines of the timed loops and of the scalar pricer beside the run's rows, as the "
        "summary copies them";
    runs.loops_note =
        "\nEach row of registered run 5 named `novec`, `plain`, `indirect` or `scalar` "
        "stands with its loop's line of the compiler's record of the first build ([" +
        record->substr(record->rfind('/') + 1) + "](" + *record +
        ")), and each scalar pricing row as built with the pricer's lines of it, as "
        "the summary copies them.\n";
  }
  return {};
}

// More words of a row, after those it has.
void add_words(std::string& row, std::string_view more) {
  if (!more.empty()) {
    row += row.empty() ? "" : "; ";
    row += more;
  }
}

// What each row of the first build's files on the page says of its loop and of its band.
void words_beside(const HostFiles& host, const HostBuilds& builds, RunRecords& runs) {
  for (const ResultsEntry& e : host.results) {
    const auto build = builds.builds.find(e.name);
    if (build == builds.builds.end() || build->second != Build::kFirst) {
      continue;
    }
    for (const std::string& name : e.benchmarks) {
      const auto loop = runs.loops.find(name);
      std::string words = loop == runs.loops.end() ? std::string() : loop->second;
      const std::string figure = e.benchmarks.size() == 1 ? step_of(e.name) : name;
      for (const std::string_view kind : {".time", ".cycles"}) {
        if (const auto outside = runs.outside.find(figure + std::string(kind));
            outside != runs.outside.end()) {
          add_words(words, outside->second);
        }
      }
      if (!words.empty()) {
        runs.beside[e.name][name] = std::move(words);
      }
    }
  }
}

// A margin's side, size and bar in words: "39.15 million paths/s against the bar's 18.2, met by
// 20.95, 2.151 times".
std::string margin_words(const std::map<std::string, std::string, std::less<>>& c) {
  std::string unit = c.at("unit");
  std::ranges::replace(unit, '_', ' ');
  return c.at("measured") + " " + unit + " against the bar's " + c.at("bar") + ", " + c.at("side") +
         " by " + c.at("gap") + ", " + c.at("times") + " times";
}

// The key of a verdict row in the summary's rerun_margins: its target, and its condition with its
// spaces as underscores.
std::string margin_key(std::string_view target, std::string_view condition) {
  std::string out = std::string(target) + (condition.empty() ? "" : ".") + std::string(condition);
  std::ranges::replace(out, ' ', '_');
  return out;
}

// Each met or missed row of a host that cites the file of a line of the summary's rerun_margins of
// its target and condition: the line's side is the row's word, its quotes in results/stated.csv
// give the figure, the bar and how many times, each in the line's unit, and the page gives the line
// beside it with the marks of the row it reads. A summary without the table holds none.
std::expected<void, std::string> margin_rows(const std::string& label,
                                             const std::vector<VerdictRow>& verdicts,
                                             const std::vector<StatedRow>& stated,
                                             const std::vector<ReportTable>& tables,
                                             const std::string& link, RunRecords& runs) {
  const auto table = std::ranges::find(tables, kMarginsTable, &ReportTable::name);
  for (const VerdictRow& row : verdicts) {
    const std::string key = margin_key(row.target, row.condition);
    if (row.host != label || !judged_word(row) || table == tables.end() ||
        table->row(key) == nullptr) {
      continue;
    }
    const auto c =
        summary_cells(tables, kMarginsTable, key,
                      {"unit", "measured", "bar", "side", "gap", "times", "row", "file"});
    if (!c) {
      return std::unexpected(c.error());
    }
    if (std::ranges::find(row.files, "results/" + label + "/" + c->at("file")) == row.files.end()) {
      continue;
    }
    const std::string at = std::string(kMarginsTable) + ", " + key + ": ";
    if (c->at("side") != row.verdict) {
      return std::unexpected(at + "its side is " + c->at("side") + ", and its row says " +
                             row.verdict);
    }
    const auto quoted = std::ranges::find_if(stated, [&row](const StatedRow& q) {
      return q.target == row.target && q.host == row.host && q.condition == row.condition;
    });
    std::vector<std::string> said;
    for (const std::string& q :
         quoted == stated.end() ? std::vector<std::string>{} : quoted->quotes) {
      std::ranges::copy(numbers_of(q), std::back_inserter(said));
    }
    for (const std::string_view cell : {"measured", "bar", "times"}) {
      if (quoted != stated.end() && std::ranges::find(said, c->find(cell)->second) == said.end()) {
        return std::unexpected(
            at + "its " + std::string(cell) + ", " + c->find(cell)->second +
            ", is in no quote of the row in results/stated.csv, which gives a "
            "figure of registered run 5 with its bar in one unit and the size of "
            "the miss or the margin");
      }
    }
    const std::string& read = c->at("row");
    const std::size_t dot = read.rfind('.');
    std::string& figures = runs.figures[&row];
    figures += figures.empty() ? "registered run 5's summary (" + link + "): " : "; ";
    figures += margin_words(*c) + run_marks(runs, read.substr(dot + 1), {read.substr(0, dot)});
  }
  return {};
}

// The widest lanes' key among those starting with `prefix` ("simd-math.exp-lanes-"), or empty.
std::string widest_key(const std::map<std::string, double, std::less<>>& cv,
                       const std::string& prefix) {
  std::string out;
  std::size_t widest = 1;
  for (const auto& [key, value] : cv) {
    if (!key.starts_with(prefix)) {
      continue;
    }
    const auto lanes = parse_count(std::string_view(key).substr(prefix.size()));
    if (lanes && *lanes > widest) {
      widest = *lanes;
      out = key;
    }
  }
  return out;
}

// What the line of a withdrawn plain step's loop is: of the build, not of a timed run.
constexpr std::string_view kUntimedPlain =
    "no time of that build was measured on this host; the compiler's record of the build, "
    "made whether or not the step ran, gives its line: ";

// The figures of a target the summary judges, beside its row: novec's and plain's, in its unit,
// each with its loop's line of the compiler's record (`record`, linked). Where the plain step was
// withdrawn (`runs` has its step record's reason), plain is not judged and has no figure, and
// its loop's line is given as the record's of the build; the step record must name it withdrawn.
// Rows of different windows are said to be.
std::expected<std::string, std::string> verdict_figures(
    const std::vector<ReportTable>& tables, std::string_view target, std::string_view kernel,
    const std::string& link, const std::string& record, const RunRecords& runs) {
  const auto plain_step = runs.withdrawn.find("simd-math-" + std::string(kernel) + "-plain");
  const std::string withdrawn =
      plain_step == runs.withdrawn.end() ? std::string() : plain_step->second;
  const auto c = summary_cells(tables, "rerun_verdicts", target, {"unit", "novec", "plain"});
  if (!c) {
    return std::unexpected(c.error());
  }
  const std::string& unit = c->at("unit");
  const auto novec = loop_words(tables, kernel, "novec");
  if (!novec) {
    return std::unexpected(novec.error());
  }
  const auto line = loop_words(tables, kernel, "plain");
  if (!line) {
    return std::unexpected(line.error());
  }
  const std::string step = "simd-math-" + std::string(kernel);
  std::string plain = "plain " + c->at("plain") + " " + unit +
                      run_marks(runs, "cycles", {step + "-plain"}) + " (" + *line + ")";
  if (c->at("plain") == "none") {
    if (withdrawn.empty()) {
      return std::unexpected("rerun_verdicts, " + std::string(target) +
                             ": plain gives no figure, and no step record of the host names the "
                             "step simd-math-" +
                             std::string(kernel) + "-plain withdrawn");
    }
    plain =
        "plain withdrawn (" + withdrawn + "), not judged: " + std::string(kUntimedPlain) + *line;
  }
  const auto apart = held_windows(tables, "rerun_verdicts", target, runs.windows,
                                  {step + "-novec", step + "-plain"});
  if (!apart) {
    return std::unexpected(apart.error());
  }
  return "registered run 5's summary (" + link + ") and the compiler's record (" + record +
         "): novec " + c->at("novec") + " " + unit + run_marks(runs, "cycles", {step + "-novec"}) +
         " (" + *novec + "), " + plain + (apart->empty() ? "" : ", " + *apart);
}

constexpr std::string_view kOffRatio =
    "the scalar with the vectorisers off (two binaries of one commit)";

// For each pricing workload, by name, the words of the windows of its ratio over the scalar with
// the vectorisers off, or nothing where that ratio is not given as a number.
std::expected<std::map<std::string, std::string, std::less<>>, std::string> pricing_windows(
    const std::vector<ReportTable>& tables, const ReportTable& pricing,
    std::string_view unpublished, const RunWindows& windows) {
  std::map<std::string, std::string, std::less<>> out;
  for (const ReportRow& row : pricing.rows) {
    const auto off = cell_of(tables, "rerun_simd1_pricing", row.key, "over_scalar_vectorisers_off");
    if (!off || off->starts_with("not-judged") || !unpublished.empty()) {
      out[row.key] = "";
      continue;
    }
    const auto apart = held_windows(tables, "rerun_simd1_pricing", row.key, windows,
                                    {row.key, row.key + "-scalar-vectorisers-off"});
    if (!apart) {
      return std::unexpected(apart.error());
    }
    out[row.key] = apart->empty() ? "" : ", " + *apart;
  }
  return out;
}

// SIMD-1's ratios from the summary, each over the widest lanes: each kernel's novec, plain and
// one lane, and each pricing workload's scalar as built, scalar with the vectorisers off and one
// lane. A ratio the summary does not judge is given with its mark and reason; but where the
// page does not publish the second build's rows (`unpublished` is the page's why), the ratio
// as built stands alone with that why, and a summary that gives the ratio over them, or does
// not judge it for its unit record's reason while the page publishes them, is refused.
std::expected<std::string, std::string> simd1_figures(const std::vector<ReportTable>& tables,
                                                      const std::string& link,
                                                      std::string_view unpublished,
                                                      const RunRecords& runs) {
  const auto& cv = runs.cv;
  std::string out = "registered run 5's summary (" + link + "), each over the widest lanes: ";
  // A ratio given as a number carries the mark of each unsteady row it reads, the widest lanes'
  // among them.
  const auto marked = [&runs](const std::string& words, std::string_view value,
                              const std::string& key, const std::string& widest) {
    const bool number = !value.starts_with("not-") && value != "none";
    return number ? words + run_marks(runs, "time", {key, widest}) : words;
  };
  const auto kernels = std::ranges::find(tables, "rerun_simd1", &ReportTable::name);
  const auto pricing = std::ranges::find(tables, "rerun_simd1_pricing", &ReportTable::name);
  if (kernels == tables.end() || pricing == tables.end()) {
    return std::unexpected("no table rerun_simd1 and rerun_simd1_pricing");
  }
  const auto apart = pricing_windows(tables, *pricing, unpublished, runs.windows);
  if (!apart) {
    return std::unexpected(apart.error());
  }
  std::vector<std::string> parts;
  for (const ReportRow& row : kernels->rows) {
    const auto c = summary_cells(tables, "rerun_simd1", row.key,
                                 {"over_novec", "over_plain", "over_lanes_1", "file"});
    if (!c) {
      return std::unexpected(c.error());
    }
    const std::string base = "simd-math." + row.key + "-";
    const std::string widest = widest_key(cv, base + "lanes-");
    parts.push_back(row.key + ": " +
                    marked(ratio_words("novec", c->at("over_novec"), c->at("file")),
                           c->at("over_novec"), base + "novec", widest) +
                    ", " +
                    marked(ratio_words("plain", c->at("over_plain"), c->at("file")),
                           c->at("over_plain"), base + "plain", widest) +
                    ", " +
                    marked(ratio_words("one lane", c->at("over_lanes_1"), c->at("file")),
                           c->at("over_lanes_1"), base + "lanes-1", widest));
  }
  for (const ReportRow& row : pricing->rows) {
    const auto c = summary_cells(
        tables, "rerun_simd1_pricing", row.key,
        {"over_scalar_as_built", "over_scalar_vectorisers_off", "over_lanes_1", "reason"});
    if (!c) {
      return std::unexpected(c.error());
    }
    const std::string& built = c->at("over_scalar_as_built");
    const std::string& off = c->at("over_scalar_vectorisers_off");
    const std::string& reason = c->at("reason");
    std::string part = row.key + ": ";
    std::string refused = "rerun_simd1_pricing, " + row.key + ": ";
    const std::string scalar = row.key + ".scalar";
    const std::string widest = widest_key(cv, row.key + ".lanes-");
    if (!unpublished.empty() && !off.starts_with("not-judged")) {  // whatever `built` says
      refused += "the ratio over the scalar with the vectorisers off is ";
      refused += off;
      refused += ", a figure of the second build's rows, which are not published: ";
      refused += unpublished;
      return std::unexpected(refused);
    }
    if (built.starts_with("not-judged")) {  // the workload's step withdrawn in the first build
      part += ratio_words("the scalar as built", built, reason);
      part += ", ";
      part += ratio_words(kOffRatio, off, reason);
    } else if (!unpublished.empty()) {
      part += "the scalar as built ";
      part += built + run_marks(runs, "time", {scalar, widest});
      part += " alone (the second build's rows are not published: ";
      part += unpublished;
      part += ')';
    } else if (off == "not-judged" && reason == "withdrawn") {
      part += "the scalar as built ";
      part += built + run_marks(runs, "time", {scalar, widest});
      part += ", the scalar with the vectorisers off not given (its step was withdrawn)";
    } else if (off.starts_with("not-judged")) {
      refused += "the ratio over the scalar with the vectorisers off is not judged (";
      refused += reason;
      refused += "), and the second build's rows are published";
      return std::unexpected(refused);
    } else {
      part += "the scalar as built ";
      part += built + run_marks(runs, "time", {scalar, widest});
      part += ", ";
      part += kOffRatio;
      part += ' ';
      part += off + run_marks(runs, "time", {row.key + "-scalar-vectorisers-off", widest});
      part += apart->at(row.key);
    }
    part += ", ";
    part += marked(ratio_words("one lane", c->at("over_lanes_1"), reason), c->at("over_lanes_1"),
                   row.key + ".lanes-1", widest);
    parts.push_back(std::move(part));
  }
  for (std::size_t i = 0; i < parts.size(); ++i) {
    out += (i == 0 ? "" : "; ") + parts[i];
  }
  return out;
}

// SIMD-1's row of a host, when it cites the run's files, gets the summary's ratios.
std::expected<void, std::string> simd1_rows(const std::string& label, const HostFiles& host,
                                            const std::vector<VerdictRow>& verdicts,
                                            const std::vector<ReportTable>& tables,
                                            const std::string& link, const HostBuilds& builds,
                                            RunRecords& runs) {
  const auto cites = [&](const VerdictRow& row) {
    return row.target == "SIMD-1" && row.host == label && run_file_cited(row, host);
  };
  if (std::ranges::none_of(verdicts, cites)) {
    return {};
  }
  const auto figures = simd1_figures(tables, link, builds.why, runs);
  if (!figures) {
    return std::unexpected("results/" + label + std::string(kSummaryPath) + ": " + figures.error());
  }
  for (const VerdictRow& row : verdicts) {
    if (cites(row)) {
      runs.figures[&row] = *figures;
    }
  }
  return {};
}

// --- results/benchmarks-figures.csv: BENCHMARKS.md's figures of registered run 5 ---

constexpr std::string_view kBenchmarksFigures = "results/benchmarks-figures.csv";
constexpr std::string_view kWriteupFigures = "results/writeup-figures.csv";

// A line of BENCHMARKS.md, not blank, in a `### <id>:` target's section or under a top-level
// `- B<n>.` bar item (BenchmarksSections, as measured_lines reads them). A list item ("- ", "* ",
// "+ " or "N. ", at any depth, outside a code fence), whatever its first word: its line, its
// target, the host labels it names in backticks of their own, its text from after its marker, and
// the line that continues it, or 0: a line that is neither a heading nor a list item of its own,
// next after it, or indented after it and blank lines. Any other line: its line, its target and
// its text, and whether it is exempt: a paragraph line (in the first column, a letter, a backtick
// or '[' first, next under a blank line, a heading or a paragraph line) or a table row ('|' in the
// first column, next under a blank line, a heading, a paragraph line or a table row), neither in
// a code fence.
struct TargetBullet {
  MeasuredLine line;
  std::size_t continued = 0;
  bool item = true;
  bool exempt = false;
};

bool is_list_item(std::string_view body) {
  if (body.starts_with("- ") || body.starts_with("* ") || body.starts_with("+ ")) {
    return true;
  }
  const std::size_t digits = body.find_first_not_of("0123456789");
  return digits > 0 && digits != std::string_view::npos && body.substr(digits).starts_with(". ");
}

// A list item's text after its marker, or nullopt for a line that is not a list item.
std::optional<std::string_view> item_text(std::string_view body) {
  if (!is_list_item(body)) {
    return std::nullopt;
  }
  return body.substr(body.find(' ') + 1);
}

// Whether `label` is at `at` in `text` as a word of its own: no letter or digit on either side,
// so beside '/', '-' or any other mark.
bool label_at(std::string_view text, std::string_view label, std::size_t at) {
  const std::size_t end = at + label.size();
  return text.substr(at).starts_with(label) && (at == 0 || !is_alnum(text[at - 1])) &&
         (end == text.size() || !is_alnum(text[end]));
}

// Whether `text` names `label`: holds it as a word of its own, in backticks or not.
bool names_label(std::string_view text, std::string_view label) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (label_at(text, label, i)) {
      return true;
    }
  }
  return false;
}

// Whether `text` holds `label` as a word of its own outside backticks: not in a code span.
bool bare_label(std::string_view text, std::string_view label) {
  bool code = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '`') {
      code = !code;
      continue;
    }
    if (!code && label_at(text, label, i)) {
      return true;
    }
  }
  return false;
}

// The first code span of `text` that holds `label` as a word of its own but is neither the label
// alone nor a path of the repository under its folder, results/<label>/ with no space; or nullopt.
std::optional<std::string_view> mixed_span(std::string_view text, std::string_view label) {
  const std::string folder = "results/" + std::string(label) + "/";
  for (std::size_t open = text.find('`'); open != std::string_view::npos;) {
    const std::size_t close = text.find('`', open + 1);
    if (close == std::string_view::npos) {
      break;
    }
    const std::string_view span = text.substr(open + 1, close - open - 1);
    const bool path = span.starts_with(folder) && !span.contains(' ');
    if (span != label && !path && names_label(span, label)) {
      return span;
    }
    open = text.find('`', close + 1);
  }
  return std::nullopt;
}

// `text` with the destination of each link as a reader sees one (shown_link) that holds no space
// left out, its text and brackets kept: such a destination is not read for a host's label, as it
// is not for numbers (readable). In a code span, or after an escaped "\[", the text is read as it
// stands.
std::string without_destinations(std::string_view text) {
  std::string out;
  bool code = false;
  std::size_t at = 0;
  while (at < text.size()) {
    const InlineLink link = shown_link(text, at, code, false);
    if (link.end != std::string_view::npos) {
      out += text.substr(at, link.close + 2 - at);
      at = link.end;
      continue;
    }
    code = code != (text[at] == '`');
    out += text[at];
    ++at;
  }
  return out;
}

// Whether a line may open a paragraph by its first character: a letter, a backtick or '[' in the
// first column.
bool paragraph_first(std::string_view line) {
  return !line.empty() && (is_letter(line.front()) || line.front() == '`' || line.front() == '[');
}

std::vector<TargetBullet> target_bullets(std::string_view benchmarks) {
  std::vector<TargetBullet> out;
  BenchmarksSections sections;
  std::size_t number = 0;
  bool after_bullet = false;
  bool blank_after_bullet = false;
  bool may_start = true;   // the line above is blank, a heading or a paragraph line
  bool after_row = false;  // the line above is a table row
  for (const std::string_view line : lines(benchmarks)) {
    ++number;
    const std::string_view body = line.substr(std::min(line.find_first_not_of(' '), line.size()));
    sections.take(line);
    const bool fenced = sections.fenced;
    const bool after_break = may_start;
    const bool row_may_follow = after_row;
    may_start = body.empty();
    after_row = false;
    if (after_bullet && body.empty()) {
      blank_after_bullet = true;  // an indented line after blank lines stays in the item
      continue;
    }
    const bool in_item = !blank_after_bullet || line.starts_with(' ');
    if (after_bullet && in_item && sections.level == 0 && !is_list_item(body)) {
      out.back().continued = number;
    }
    after_bullet = false;
    blank_after_bullet = false;
    const std::string& target = sections.target;
    const auto text = fenced ? std::nullopt : item_text(body);
    if (!target.empty() && text) {
      out.push_back({.line = read_measured_line(*text, number, target, ""),
                     .continued = 0,
                     .item = true,
                     .exempt = false});
      after_bullet = true;
      continue;
    }
    const bool paragraph = !fenced && after_break && paragraph_first(line);
    const bool table_row = !fenced && line.starts_with('|') && (after_break || row_may_follow);
    may_start = may_start || sections.level > 0 || paragraph;
    after_row = table_row;
    if (!target.empty() && !body.empty()) {
      out.push_back({.line = read_measured_line(line, number, target, ""),
                     .continued = 0,
                     .item = false,
                     .exempt = paragraph || table_row});
    }
  }
  return out;
}

// The lines of BENCHMARKS.md that results/benchmarks-figures.csv covers, by line number: each
// list item of a target's section that names in backticks a host on which the target's figures
// are registered run 5's (a row of the target there cites a file of the run, or the target is one
// the host's summary judges), and why the first such target and host are covered. Any other line
// of the section naming that host is refused but a paragraph line or a table row.
struct RunLines {
  std::map<std::size_t, std::string> lines;
  std::string first;
};

// The refusal of line `b`, which names `host` (`how`), in a section whose figures on the host
// results/benchmarks-figures.csv covers, by the rule it breaks.
std::string covered_line_refusal(const TargetBullet& b, std::string_view host, std::string_view how,
                                 std::string_view rule) {
  return "BENCHMARKS.md: line " + std::to_string(b.line.line) + " names " + std::string(host) +
         std::string(how) + ", in the section of " + b.line.target + ", whose figures on " +
         std::string(host) + " results/benchmarks-figures.csv covers: " + std::string(rule);
}

std::string bare_host_refusal(const TargetBullet& b, std::string_view host) {
  return covered_line_refusal(b, host, " outside backticks", "a host is written in backticks");
}

// Why a line of a covered section that names a covered host is refused, or nullopt for a list
// item read whole (one line, naming the host in backticks of its own, every other occurrence of
// the label in a path under its folder) and for an exempt line. `shown` is the line's text
// without its links' destinations.
std::optional<std::string> named_line_refusal(const TargetBullet& b, std::string_view shown,
                                              const std::string& host) {
  if (b.exempt) {
    return std::nullopt;
  }
  if (!b.item) {
    return covered_line_refusal(
        b, host, "",
        "a line there that names a covered host is a list item (\"- \", \"* \", \"+ \" or "
        "\"N. \"), a paragraph line (a letter, a backtick or '[' in the first column, under a "
        "blank line, a heading or a paragraph line) or a table row ('|' in the first column, "
        "under a blank line, a heading, a paragraph line or a table row)");
  }
  if (std::ranges::count(b.line.text, '`') % 2 != 0) {
    return covered_line_refusal(b, host, " on a line with an odd number of backticks",
                                "a code span is closed on its line");
  }
  if (bare_label(shown, host)) {
    return bare_host_refusal(b, host);
  }
  if (const auto span = mixed_span(shown, host)) {
    return covered_line_refusal(b, host, " in `" + std::string(*span) + "`",
                                "a host is written in backticks of its own, or in a path under "
                                "results/" +
                                    host + "/");
  }
  if (!std::ranges::contains(b.line.hosts, host)) {
    return covered_line_refusal(b, host, " only in a path",
                                "a list item there names the host in backticks of its own");
  }
  return std::nullopt;
}

// Why line `b` is refused for a covered (target, host) whose host it names, or nullopt.
std::optional<std::string> covered_hosts_refusal(
    const TargetBullet& b, const std::set<std::pair<std::string, std::string>>& covered) {
  const std::string shown = without_destinations(b.line.text);
  for (const auto& [target, host] : covered) {
    if (target != b.line.target || !names_label(shown, host)) {
      continue;
    }
    if (auto refusal = named_line_refusal(b, shown, host)) {
      return refusal;
    }
  }
  return std::nullopt;
}

std::expected<RunLines, std::string> run_measured_lines(const DocsInputs& inputs,
                                                        const std::vector<VerdictRow>& verdicts,
                                                        const Hosts& hosts) {
  RunLines out;
  std::set<std::pair<std::string, std::string>> covered;  // (target, host)
  const auto cover = [&](const std::string& target, const std::string& host, std::string_view why) {
    if (covered.emplace(target, host).second && out.first.empty()) {
      out.first = target + " on " + host + std::string(why);
    }
  };
  for (const VerdictRow& row : verdicts) {
    const auto host = hosts.find(row.host);
    if (host != hosts.end() && run_file_cited(row, host->second)) {
      cover(row.target, row.host, " cites a file of registered run 5");
    }
  }
  for (const auto& [label, host] : hosts) {
    if (inputs.run_records.contains("results/" + label + std::string(kSummaryPath))) {
      for (const std::string target : {"RNG-4", "RNG-1"}) {
        cover(target, label, " is judged by registered run 5's summary");
      }
    }
  }
  for (const TargetBullet& b : target_bullets(inputs.benchmarks)) {
    if (auto refusal = covered_hosts_refusal(b, covered)) {
      return std::unexpected(std::move(*refusal));
    }
    if (!b.item) {
      continue;
    }
    const bool on = std::ranges::any_of(b.line.hosts, [&](const std::string& host) {
      return covered.contains({b.line.target, host});
    });
    if (!on) {
      continue;
    }
    if (b.continued != 0) {
      return std::unexpected("BENCHMARKS.md: line " + std::to_string(b.continued) +
                             " continues the bullet of line " + std::to_string(b.line.line) +
                             ", whose figures results/benchmarks-figures.csv covers: a covered "
                             "bullet is one line");
    }
    out.lines.emplace(b.line.line, b.line.text);
  }
  return out;
}

// Every number of those lines is in a row of results/benchmarks-figures.csv, read as written from
// the file or summary it names, or a literal with its reason. The table may be absent only while
// no target's figures on a host are registered run 5's.
std::expected<FigureCounts, std::string> check_benchmarks_figures(
    const DocsInputs& inputs, const std::vector<VerdictRow>& verdicts, const Hosts& hosts) {
  auto covered = run_measured_lines(inputs, verdicts, hosts);
  if (!covered) {
    return std::unexpected(covered.error());
  }
  RunLines& run = *covered;
  if (!inputs.benchmarks_figures) {
    if (run.first.empty()) {
      return FigureCounts{};
    }
    return std::unexpected(std::string(kBenchmarksFigures) + " is missing, and " + run.first +
                           ", whose figures on BENCHMARKS.md are read through it");
  }
  return check_page_figures({.csv = *inputs.benchmarks_figures,
                             .csv_path = std::string(kBenchmarksFigures),
                             .page = "BENCHMARKS.md",
                             .lines = std::move(run.lines)},
                            inputs.figure_files, inputs.benchmarks);
}

// A host's step records: one sentence each under its files, and what reads them.
std::expected<void, std::string> host_steps(const DocsInputs& inputs, const std::string& label,
                                            const HostFiles& host, RunRecords& runs) {
  auto windows = run_windows(inputs, label, host);
  if (!windows) {
    return std::unexpected(windows.error());
  }
  runs.windows = std::move(*windows);
  if (runs.windows.records.empty()) {
    return {};
  }
  if (auto held = check_window_files(label, host, runs.windows); !held) {
    return held;
  }
  for (const auto& [step, state] : runs.windows.steps) {
    if (!state.reason.empty()) {
      runs.withdrawn[step] = state.reason;
    }
  }
  for (std::size_t i = 0; i < runs.windows.records.size(); ++i) {
    runs.steps += steps_sentence(runs.windows, i);
    const StepRecord& record = runs.windows.records[i];
    runs.reads[record.path] = "the list of its steps";
    if (record.control && record.control->second.ran) {
      std::string file = "results/" + label + std::string(kRecordsDir);
      runs.reads[file.append(record.control->second.file)] =
          "its figures in the summary's table of the windows (`" + std::string(kWindowsTable) +
          "`), copied from there";
    }
  }
  return {};
}

// Whether a line of the summary's table of the windows is one the host's step records ask for: a
// step taken from a later record, or a later record's control; `seen` gets what it is a line of.
bool is_windows_line(const RunWindows& windows, const ReportRow& row, std::string_view role,
                     std::string_view record, std::set<std::string, std::less<>>& seen) {
  if (role == "step") {
    const auto step = windows.steps.find(row.key);
    seen.insert(row.key);
    return step != windows.steps.end() && step->second.window > 0 &&
           windows.records[step->second.window].path.ends_with("/" + std::string(record));
  }
  for (std::size_t i = 1; i < windows.records.size(); ++i) {
    const StepRecord& later = windows.records[i];
    if (role == "control" && later.path.ends_with("/" + std::string(record))) {
      seen.insert(later.path);
      return row.key.starts_with(later.control ? later.control->first : "no-control");
    }
  }
  return false;
}

// The file and the row of it that a line of the table of the windows names: the file of the step,
// or of the control's step in the first window, and its one row, or the row the line's key begins
// with; or nothing, for a line of no such row.
std::optional<std::pair<std::string, std::string>> named_row(const HostFiles& host,
                                                             const RunWindows& windows,
                                                             std::string_view key) {
  const std::string_view row = key.substr(0, key.rfind('.'));
  for (const ResultsEntry& e : host.results) {
    if (e.file.required("commit") != windows.records.front().commit ||
        !windows.steps.contains(step_of(e.name))) {
      continue;
    }
    if (e.benchmarks.size() == 1 && step_of(e.name) == row) {
      return std::pair{e.name, e.benchmarks.front()};
    }
    if (std::ranges::contains(e.benchmarks, row) && e.benchmarks.size() > 1) {
      return std::pair{e.name, std::string(row)};
    }
  }
  return std::nullopt;
}

// The rows of the page, by file and name, that a line of the table of the windows names: each row
// of the file of a step taken from a later window, or the control's in the first window; none where
// that file's rows are not published.
std::vector<std::pair<std::string, std::string>> rows_named(const HostFiles& host,
                                                            const RunWindows& windows,
                                                            const HostBuilds& builds,
                                                            std::string_view role,
                                                            const std::string& key) {
  std::vector<std::pair<std::string, std::string>> out;
  if (role == "step") {
    const std::string& file = windows.steps.at(key).file;
    const auto entry = std::ranges::find(host.results, file, &ResultsEntry::name);
    for (const std::string& name :
         entry == host.results.end() ? std::vector<std::string>{} : entry->benchmarks) {
      out.emplace_back(file, name);
    }
  } else if (auto at = named_row(host, windows, key)) {
    out.push_back(std::move(*at));
  }
  if (!out.empty() && builds.unpublished.contains(out.front().first)) {
    out.clear();
  }
  return out;
}

// Each step taken from a later record, and each later record's control, has its line: `seen` holds
// the steps' names and the records' paths (is_windows_line).
std::expected<void, std::string> check_lines_seen(const RunWindows& windows,
                                                  const std::set<std::string, std::less<>>& seen) {
  std::string none = std::string(kWindowsTable) + " has no line of ";
  for (const auto& [step, state] : windows.steps) {
    if (state.window > 0 && !seen.contains(step)) {
      none.append("step ").append(step).append(", which is taken from ");
      return std::unexpected(none.append(windows.records[state.window].path));
    }
  }
  for (std::size_t i = 1; i < windows.records.size(); ++i) {
    if (!seen.contains(windows.records[i].path)) {
      return std::unexpected(none.append("the control of ").append(windows.records[i].path));
    }
  }
  return {};
}

// The names of a table's columns after its row's, in backticks, each with its unit if it has one:
// "`row role later_mean(ns/call)`".
std::string column_names(const ReportTable& table) {
  std::string out = "`row";
  for (const ReportColumn& column : table.columns) {
    out += " " + column.name;
    if (column.unit != "none") {
      out += "(" + column.unit + ")";
    }
  }
  return out + "`";
}

// The lines of the summary's table of the windows, copied as written, each beside the row it names
// or, where the page has no such row (rows_named), under the host's step records. The table is
// there once the host has a later window, with a line for each step taken from one and for each
// one's control.
std::expected<void, std::string> windows_lines(const HostFiles& host,
                                               const std::vector<ReportTable>& tables,
                                               const std::string& link, const HostBuilds& builds,
                                               RunRecords& runs) {
  const auto table = std::ranges::find(tables, kWindowsTable, &ReportTable::name);
  std::set<std::string, std::less<>> seen;
  runs.columns = table == tables.end() ? std::string() : column_names(*table);
  for (const ReportRow& row : table == tables.end() ? std::vector<ReportRow>{} : table->rows) {
    const auto c = summary_cells(tables, kWindowsTable, row.key, {"role", "later_record"});
    if (!c) {
      return std::unexpected(c.error());
    }
    if (!is_windows_line(runs.windows, row, c->at("role"), c->at("later_record"), seen)) {
      return std::unexpected(std::string(kWindowsTable) + ", " + row.key +
                             ": the host's step records take no such step or control from " +
                             c->at("later_record"));
    }
    std::string line = row.key;
    for (const std::string& cell : row.cells) {
      line += ' ';
      line += cell;
    }
    const auto beside = rows_named(host, runs.windows, builds, c->at("role"), row.key);
    for (const auto& [file, name] : beside) {
      runs.lines[file][name].push_back(line);
    }
    if (beside.empty()) {
      runs.other_lines.push_back(std::move(line));
    }
  }
  if (!runs.other_lines.empty()) {
    runs.steps += "\nThe lines of the summary's table of the windows (`" +
                  std::string(kWindowsTable) + "`, " + link + "; columns " + runs.columns +
                  ") whose rows are not on this page:";
    std::string_view before = " `";
    for (const std::string& line : runs.other_lines) {
      runs.steps += before;
      runs.steps += line;
      runs.steps += '`';
      before = "; `";
    }
    runs.steps += ".\n";
  }
  return check_lines_seen(runs.windows, seen);
}

// The rows of results/verdicts.csv that cite files of the run from different windows say so, unless
// the figures the summary gives beside them do.
void rows_of_windows(const std::string& label, const HostFiles& host,
                     const std::vector<VerdictRow>& verdicts, RunRecords& runs) {
  if (runs.windows.records.size() < 2) {
    return;
  }
  for (const VerdictRow& row : verdicts) {
    if (row.host != label) {
      continue;
    }
    const std::string words = windows_words(window_dates(
        runs.windows, run_steps_cited(row, host, runs.windows.records.front().commit)));
    const auto figures = runs.figures.find(&row);
    if (!words.empty() && (figures == runs.figures.end() || !figures->second.contains(words))) {
      runs.apart[&row] = "its files hold " + words;
    }
  }
}

// The figures beside the row of a target the summary judges met or missed, with its loops' lines
// of the compiler's record.
std::expected<std::string, std::string> judged_figures(
    const DocsInputs& inputs, const std::string& label, const std::vector<ReportTable>& tables,
    const ResultsFile& summary, std::string_view target, const std::string& link,
    const RunRecords& runs) {
  const auto kernel = summary_kernel(target);
  if (!kernel) {
    return std::string();  // hold_summary_verdict refuses the target
  }
  const auto record = summary_record(inputs, label, tables, summary);
  if (!record) {
    return std::unexpected(record.error());
  }
  const std::string name = record->substr(record->rfind('/') + 1);
  const auto figures =
      verdict_figures(tables, target, *kernel, link, "[" + name + "](" + *record + ")", runs);
  if (!figures) {
    return std::unexpected("results/" + label + std::string(kSummaryPath) + ": " + figures.error());
  }
  return figures;
}

// A host's summary: each verdict of its rerun_verdicts table held against results/verdicts.csv.
std::expected<void, std::string> hold_summary(const DocsInputs& inputs, const std::string& label,
                                              const HostFiles& host,
                                              const std::vector<VerdictRow>& verdicts,
                                              const std::vector<StatedRow>& stated,
                                              const ResultsFile& summary, const HostBuilds& builds,
                                              RunRecords& runs) {
  const std::string path = "results/" + label + std::string(kSummaryPath);
  const std::string link = "[" + path.substr(path.rfind('/') + 1) + "](" + path + ")";
  const auto tables = read_report(summary);
  const auto table = tables ? std::ranges::find(*tables, "rerun_verdicts", &ReportTable::name)
                            : std::vector<ReportTable>::const_iterator{};
  if (!tables || table == tables->end()) {
    return std::unexpected(path + " has no table rerun_verdicts");
  }
  auto cv = run_row_cvs(host, *tables, summary.required("run_commit"));
  if (!cv) {
    return std::unexpected(path + ": " + cv.error());
  }
  runs.cv = std::move(*cv);
  auto outside = outside_figures(*tables);
  if (!outside) {
    return std::unexpected(path + ": " + outside.error());
  }
  runs.outside = std::move(*outside);
  for (const ReportRow& row : table->rows) {
    const auto verdict = cell_of(*tables, "rerun_verdicts", row.key, "verdict");
    if (!verdict) {
      return std::unexpected(path + ": " + verdict.error());
    }
    const auto figures = verdict->starts_with(kNotJudged)
                             ? std::expected<std::string, std::string>()
                             : judged_figures(inputs, label, *tables, summary, row.key, link, runs);
    if (!figures) {
      return std::unexpected(figures.error());
    }
    if (auto held = hold_summary_verdict(label, host, verdicts, summary.required("run_commit"),
                                         row.key, *verdict, link, *figures, runs);
        !held) {
      return std::unexpected(held.error());
    }
  }
  if (auto lined = loop_lines(inputs, label, host, *tables, summary, builds, runs); !lined) {
    return std::unexpected(lined.error());
  }
  words_beside(host, builds, runs);
  if (auto held = margin_rows(label, verdicts, stated, *tables, link, runs); !held) {
    return std::unexpected(path + ": " + held.error());
  }
  runs.reads[path] =
      "the verdicts it holds the rows of RNG-4 and RNG-1 to, and the figures beside "
      "the rows that cite the run's files";
  if (auto lines = windows_lines(host, *tables, link, builds, runs); !lines) {
    return std::unexpected(path + ": " + lines.error());
  }
  return simd1_rows(label, host, verdicts, *tables, link, builds, runs);
}

// Each host's step records and summary: the withdrawn steps' sentence, and the summary's verdicts
// held against results/verdicts.csv.
std::expected<HostRuns, std::string> run_records(const DocsInputs& inputs, const Hosts& hosts,
                                                 const std::vector<VerdictRow>& verdicts,
                                                 const std::vector<StatedRow>& stated,
                                                 const Builds& builds) {
  if (auto notes = check_run_notes(inputs, verdicts, hosts); !notes) {
    return std::unexpected(notes.error());
  }
  HostRuns out;
  for (const auto& [label, host] : hosts) {
    RunRecords& runs = out[label];
    if (auto stepped = host_steps(inputs, label, host, runs); !stepped) {
      return std::unexpected(stepped.error());
    }
    const auto summary = host_summary(inputs, label, host);
    if (!summary) {
      return std::unexpected(summary.error());
    }
    const std::optional<ResultsFile>& file = *summary;
    if (!file) {
      continue;
    }
    if (auto held =
            hold_summary(inputs, label, host, verdicts, stated, *file, builds.at(label), runs);
        !held) {
      return std::unexpected(held.error());
    }
    rows_of_windows(label, host, verdicts, runs);
  }
  return out;
}

// The lines of the summary's table of the windows that name row `name` of `file`, in words, or
// nothing.
std::string lines_beside(const RunRecords& runs, const std::string& file, const std::string& name) {
  const auto rows = runs.lines.find(file);
  if (rows == runs.lines.end() || !rows->second.contains(name)) {
    return {};
  }
  std::string out = "in the summary's table of the windows (`" + std::string(kWindowsTable) +
                    "`; columns " + runs.columns + "):";
  std::string_view before = " `";
  for (const std::string& line : rows->second.find(name)->second) {
    out += before;
    out += line;
    out += '`';
    before = "; `";
  }
  return out;
}

// Each pricing workload's scalar row of the corrected bench named by its build, each row of a
// scalar form with its line of the compiler's record, each row whose code did not change with the
// figures of it that fell outside their band, and each row that the summary's table of the windows
// names with its lines, copied as written.
RowMarks build_words(const HostFiles& host, const HostBuilds& builds, const RunRecords& runs) {
  RowMarks out;
  for (const ResultsEntry& e : host.results) {
    const auto b = builds.builds.find(e.name);
    if (b == builds.builds.end()) {
      continue;
    }
    std::map<std::string, std::string, std::less<>> words;
    for (const std::string& name : e.benchmarks) {
      if (is_pricing_scalar(name)) {
        words[name] = b->second == Build::kFirst ? std::string("as built")
                                                 : std::string(kOffWords) + builds.row_line;
      }
      if (const auto file = runs.beside.find(e.name);
          file != runs.beside.end() && file->second.contains(name)) {
        add_words(words[name], file->second.find(name)->second);
      }
      if (const std::string lines = lines_beside(runs, e.name, name); !lines.empty()) {
        add_words(words[name], lines);
      }
    }
    out.emplace_back(e.file, std::move(words));
  }
  return out;
}

// Every published row of the second build in the host's table carries the unit record's line
// (P2: "each with that record's line"); a row of it without the line is refused.
std::expected<void, std::string> check_second_rows(std::string_view label, std::string_view table,
                                                   const HostFiles& host,
                                                   const HostBuilds& builds) {
  std::size_t rows = 0;
  for (const ResultsEntry& e : host.results) {
    const auto b = builds.builds.find(e.name);
    if (b == builds.builds.end() || b->second != Build::kSecond ||
        builds.unpublished.contains(e.name)) {
      continue;
    }
    rows += static_cast<std::size_t>(std::ranges::count_if(e.benchmarks, is_pricing_scalar));
  }
  std::size_t lined = 0;
  for (std::size_t at = builds.row_line.empty() ? std::string_view::npos
                                                : table.find(builds.row_line);
       at != std::string_view::npos; at = table.find(builds.row_line, at + 1)) {
    ++lined;
  }
  if (lined != rows) {
    return std::unexpected("the benchmarks of " + std::string(label) + ": " + std::to_string(rows) +
                           " rows of the second build, and " + std::to_string(lined) +
                           " carry the line of its unit record");
  }
  return {};
}

std::expected<std::string, std::string> host_section(std::string_view label, const HostFiles& host,
                                                     const Conditions& conditions,
                                                     const std::vector<VerdictRow>& verdicts,
                                                     const FileLinks& registrations,
                                                     const HostNote& note, const HostBuilds& builds,
                                                     const FileReads& reads, const RunRecords& runs,
                                                     const UnsteadyNotes& unsteady) {
  const auto folders = folders_note(label, host, reads);
  if (!folders) {
    return std::unexpected(folders.error());
  }
  std::string out = "\n## " + std::string(label) + "\n\n" +
                    (host.results.empty() ? std::string() : runs_table(label, host, conditions)) +
                    files_table(label, host, conditions) + *folders + note.replaced + runs.steps;
  if (host.results.empty()) {
    return out;
  }
  std::vector<ResultsFile> benchmarks;
  std::vector<ResultsFile> reports;
  RowMarks marks;
  std::size_t marked = 0;
  for (const ResultsEntry& e : host.results) {
    if (builds.unpublished.contains(e.name)) {
      continue;  // the second build's rows, absent with the reason under the table
    }
    (e.reports.empty() ? benchmarks : reports).push_back(e.file);
    const auto file = note.marks.find(e.name);
    if (file != note.marks.end()) {
      marks.emplace_back(e.file, file->second);
      marked += file->second.size();
    }
  }
  const TableOptions options{
      .iteration = false,
      .host_heading = false,
      .workload_notes = host_workload_notes(label, host, verdicts, unsteady),
      .registrations = registrations,
      .row_marks = marks,
      .benchmark_note = note_paragraphs(note) + builds.paragraph + runs.loops_note,
      .row_words = build_words(host, builds, runs)};
  if (!benchmarks.empty()) {
    auto table = render_host_table(benchmarks, options);
    if (!table) {
      return std::unexpected(std::string(label) + ": " + table.error());
    }
    if (auto checked =
            check_marks("the benchmarks of " + std::string(label), *table, marked, note.texts);
        !checked) {
      return std::unexpected(checked.error());
    }
    if (auto lined = check_second_rows(label, *table, host, builds); !lined) {
      return std::unexpected(lined.error());
    }
    out +=
        "\n### Benchmarks\n\nA row's build is its file's `simd_cmake_target` and instruction set "
        "(`simd_target`): the `release` preset builds `baseline` and `release-avx2` builds `avx2` "
        "(`CMakePresets.json`).\n\n" +
        *table;
  }
  if (!reports.empty()) {
    auto tables = render_report_tables(reports, options);
    if (!tables) {
      return std::unexpected(std::string(label) + ": " + tables.error());
    }
    out += "\n### Reports\n\n" + *tables;
  }
  return out;
}

constexpr std::string_view kResultsIntro =
    "<!-- Generated by `aadp_results_table --docs . --write` from results/ and references/. "
    "Do not edit: scripts/check.sh fails if this file differs from a fresh generation. -->\n"
    "\n# Results\n\n"
    "Every number here is read from a committed file: the results files in `results/<host>/`, "
    "each stamped by `aadp_results_stamp`, the measured oracle runs in `references/`, and the "
    "tables of `results/`. Which numbers a check recomputes from those files, and which none "
    "does, is under [What the check holds](#what-the-check-holds), by kind and with how many. "
    "No table holds two hosts. The conditions of each run that no file's header records, what "
    "else on the machine was suspended, stopped or left running, are in "
    "`results/run_conditions.csv`, one row a run, and are given beside every file, verdict row and "
    "headline row of that run. The targets and their sources are in "
    "[BENCHMARKS.md](BENCHMARKS.md), and the findings behind the numbers in "
    "[docs/NOTES.md](docs/NOTES.md).\n\n"
    "## Headline\n\n"
    "The README's headline rows, chosen in `results/headline.csv`, with how each value is "
    "computed. A row's target is its heading in `BENCHMARKS.md`.\n\n";

// --- results/verdicts.csv against BENCHMARKS.md, the headline and the files ---

using TargetHost = std::pair<std::string, std::string>;

struct Stated {
  bool met = false;
  bool missed = false;
  bool none = false;
  bool not_counted = false;
  bool waiting = false;
  bool silent = false;   // a "Measured" line states no verdict at all
  std::size_t line = 0;  // BENCHMARKS.md's first line for the pair
};

std::string target_on(const TargetHost& key) { return key.first + " on " + key.second; }

// Whether the "Measured" lines of a target and host state the row's verdict.
bool states(const Stated& line, const VerdictRow& row) {
  if (row.verdict == "met") {
    return line.met;
  }
  if (row.verdict == "missed") {
    return line.missed;
  }
  if (is_waiting(row)) {
    return line.waiting;
  }
  return is_counted(row) ? line.silent : line.not_counted;
}

// What the "Measured" lines state, by target and host.
std::map<TargetHost, Stated> stated_by_lines(const std::vector<MeasuredLine>& lines) {
  std::map<TargetHost, Stated> stated;
  for (const MeasuredLine& m : lines) {
    std::vector<std::string> on = m.hosts;
    if (on.empty() && (m.met || m.missed || m.not_counted || m.waiting)) {
      on.emplace_back(kAnyHost);
    }
    for (const std::string& host : on) {
      Stated& s = stated[{m.target, host}];
      s.line = s.line == 0 ? m.line : s.line;
      s.met = s.met || m.met;
      s.missed = s.missed || m.missed;
      s.not_counted = s.not_counted || m.not_counted;
      s.waiting = s.waiting || m.waiting;
      s.silent = s.silent || (!m.met && !m.missed && !m.not_counted && !m.waiting);
    }
  }
  return stated;
}

// What the rows give, by target and host.
std::map<TargetHost, Stated> given_by_rows(const std::vector<VerdictRow>& rows) {
  std::map<TargetHost, Stated> given;
  for (const VerdictRow& row : rows) {
    Stated& g = given[{row.target, row.host}];
    g.met = g.met || row.verdict == "met";
    g.missed = g.missed || row.verdict == "missed";
    g.none = g.none || row.verdict == "none";
    g.not_counted = g.not_counted || !is_counted(row);
    g.waiting = g.waiting || is_waiting(row);
  }
  return given;
}

// Why the rows `g` of a target and host leave out what its lines `s` state; empty if they do not.
std::string left_out(const TargetHost& key, const Stated& s, const Stated& g) {
  const std::string at = "BENCHMARKS.md line " + std::to_string(s.line) + " and after: ";
  if (s.met && !g.met) {
    return at + target_on(key) + " is stated met, and results/verdicts.csv has no met row for it";
  }
  if (s.missed && !g.missed) {
    return at + target_on(key) +
           " is stated missed, and results/verdicts.csv has no missed row for it";
  }
  if (s.not_counted && !g.not_counted) {
    return at + target_on(key) +
           " is stated not counted, and results/verdicts.csv has no split or marked row for it";
  }
  if (s.silent && !s.met && !s.missed && !s.not_counted && !g.none) {
    return at + target_on(key) +
           " is measured with no verdict, and results/verdicts.csv has no none row for it";
  }
  if (s.waiting && !g.waiting) {
    return at + target_on(key) +
           " is stated waiting, and results/verdicts.csv has no waiting row for it";
  }
  return {};
}

// Every target, host and verdict a "Measured" line states has a row, and every row has a line
// that states it.
std::expected<void, std::string> check_against_benchmarks(const std::vector<VerdictRow>& rows,
                                                          const std::vector<MeasuredLine>& lines) {
  for (const MeasuredLine& m : lines) {
    if (m.negated) {
      return std::unexpected("BENCHMARKS.md line " + std::to_string(m.line) +
                             ": a verdict word just after \"not\" or \"never\", or after one "
                             "earlier in its clause, which the reader would take as that "
                             "verdict; say met or missed");
    }
    if (m.other_words) {
      return std::unexpected("BENCHMARKS.md line " + std::to_string(m.line) +
                             ": words for a target's outcome that are no verdict word "
                             "(\"unmet\", \"short of\" or a fail form before the target), "
                             "which the reader would take as no verdict; say met or missed");
    }
  }
  const std::map<TargetHost, Stated> stated = stated_by_lines(lines);
  const std::map<TargetHost, Stated> given = given_by_rows(rows);
  for (const auto& [key, s] : stated) {
    const auto g = given.find(key);
    std::string why = left_out(key, s, g == given.end() ? Stated{} : g->second);
    if (!why.empty()) {
      return std::unexpected(std::move(why));
    }
  }
  for (const VerdictRow& row : rows) {
    const auto s = stated.find({row.target, row.host});
    if (s == stated.end()) {
      return std::unexpected("results/verdicts.csv: " + target_on({row.target, row.host}) +
                             " has no \"Measured\" line in BENCHMARKS.md that names that host");
    }
    if (!states(s->second, row)) {
      return std::unexpected("results/verdicts.csv: " + target_on({row.target, row.host}) + " is " +
                             row.verdict + ", which no \"Measured\" line of BENCHMARKS.md for it " +
                             "states");
    }
  }
  return {};
}

// --- results/retired-names.csv: benchmark names a bench no longer writes ---

constexpr std::string_view kRetiredHeader = "retired,successors,why";

// One row: a retired benchmark name, the names that time what it timed (space-separated in the
// file), and why, the rest of the line.
struct RetiredName {
  std::string name;
  std::vector<std::string> successors;
  std::string why;
};

using Retired = std::vector<RetiredName>;

// A benchmark name: letters, digits, '.', '-' and '_'.
bool is_benchmark_name(std::string_view name) {
  return !name.empty() && std::ranges::all_of(name, [](char c) {
    return is_alnum(c) || c == '.' || c == '-' || c == '_';
  });
}

std::expected<RetiredName, std::string> parse_retired_row(std::string_view line) {
  const std::size_t first = line.find(',');
  const std::size_t second =
      first == std::string_view::npos ? std::string_view::npos : line.find(',', first + 1);
  if (second == std::string_view::npos) {
    return std::unexpected("a row is retired,successors,why");
  }
  RetiredName row{.name = std::string(line.substr(0, first)),
                  .successors = {},
                  .why = std::string(line.substr(second + 1))};
  if (!is_benchmark_name(row.name)) {
    return std::unexpected(row.name + " is not a benchmark name");
  }
  for (const std::string_view successor : split(line.substr(first + 1, second - first - 1), ' ')) {
    if (successor.empty()) {
      continue;
    }
    if (!is_benchmark_name(successor)) {
      return std::unexpected(std::string(successor) + " is not a benchmark name");
    }
    if (successor == row.name) {
      return std::unexpected(row.name + " is its own successor");
    }
    row.successors.emplace_back(successor);
  }
  if (row.successors.empty()) {
    return std::unexpected(row.name + " has no successor");
  }
  if (row.why.empty()) {
    return std::unexpected(row.name + " gives no why");
  }
  return row;
}

// Empty text, or text of comments alone, is no row.
std::expected<Retired, std::string> parse_retired_names(std::string_view text) {
  Retired rows;
  bool header = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header) {
      if (line != kRetiredHeader) {
        return std::unexpected("results/retired-names.csv: the header is not " +
                               std::string(kRetiredHeader));
      }
      header = true;
      continue;
    }
    const std::string at = "results/retired-names.csv: line " + std::to_string(number) + ": ";
    auto row = parse_retired_row(line);
    if (!row) {
      return std::unexpected(at + row.error());
    }
    if (std::ranges::find(rows, row->name, &RetiredName::name) != rows.end()) {
      return std::unexpected(at + "a second row for " + row->name);
    }
    rows.push_back(std::move(*row));
  }
  return rows;
}

bool holds_benchmark(const ResultsEntry& entry, std::string_view name) {
  return std::ranges::find(entry.benchmarks, name) != entry.benchmarks.end();
}

// Whether `later` holds `name`, or a successor the retired list gives it.
bool holds_name(const ResultsEntry& later, std::string_view name, const Retired& retired) {
  if (holds_benchmark(later, name)) {
    return true;
  }
  const auto row = std::ranges::find(retired, name, &RetiredName::name);
  return row != retired.end() &&
         std::ranges::any_of(row->successors,
                             [&later](const std::string& s) { return holds_benchmark(later, s); });
}

// What `other` runs again of `entry`, being of its build and claim and started later: a workload,
// a report table, or all its benchmarks, when `other` holds each of its benchmark names or a
// successor of it (a file that holds only some of them replaces nothing). Empty if nothing.
std::string rerun_of(const ResultsEntry& entry, const ResultsEntry& other, const Retired& retired) {
  // A build is its simd_cmake_target and its cxx_flags: registered run 5's second build shares the
  // first's target and differs in its flags alone, and runs again nothing of the first.
  if (&other == &entry ||
      other.file.required("simd_cmake_target") != entry.file.required("simd_cmake_target") ||
      other.file.value("cxx_flags") != entry.file.value("cxx_flags") ||
      other.file.required("claim") != entry.file.required("claim") ||
      !(other.file.required("run_started_at") > entry.file.required("run_started_at"))) {
    return {};
  }
  for (const AadWorkload& w : entry.workloads) {
    const auto name = w.fields.find("workload");
    const bool shared =
        name != w.fields.end() && std::ranges::any_of(other.workloads, [&](const AadWorkload& o) {
          const auto n = o.fields.find("workload");
          return n != o.fields.end() && n->second == name->second;
        });
    if (shared) {
      return name->second;
    }
  }
  for (const ReportTable& table : entry.reports) {
    if (std::ranges::find(other.reports, table.name, &ReportTable::name) != other.reports.end()) {
      return table.name;
    }
  }
  const bool every = !entry.benchmarks.empty() &&
                     std::ranges::all_of(entry.benchmarks, [&](const std::string& name) {
                       return holds_name(other, name, retired);
                     });
  return every ? "every benchmark of " + entry.name : std::string();
}

struct LaterRun {
  const ResultsEntry* entry = nullptr;
  std::string what;
};

// Every later run that replaces `entry` for one of its workloads or report tables, or for all its
// benchmarks, in its build: none when it is the latest of each.
std::vector<LaterRun> later_runs(const ResultsEntry& entry, const HostFiles& host,
                                 const Retired& retired) {
  std::vector<LaterRun> out;
  for (const ResultsEntry& other : host.results) {
    if (std::string what = rerun_of(entry, other, retired); !what.empty()) {
      out.push_back({.entry = &other, .what = std::move(what)});
    }
  }
  return out;
}

// Whether `text` holds `word` with no letter, digit, '-' or '_' on either side.
bool holds_word(std::string_view text, std::string_view word) {
  const auto part = [](char c) { return is_alnum(c) || c == '-' || c == '_'; };
  for (std::size_t at = text.find(word); at != std::string_view::npos;
       at = text.find(word, at + 1)) {
    const std::size_t end = at + word.size();
    if ((at == 0 || !part(text[at - 1])) && (end == text.size() || !part(text[end]))) {
      return true;
    }
  }
  return false;
}

// Whether a line names a results file: by its name, or by its name without ".txt" when that
// ends in its UTC stamp ("lw-worst-20261117T083521Z").
bool names_file(std::string_view text, std::string_view name) {
  constexpr std::size_t kStamp = std::string_view("20261117T083521Z").size();
  const std::string_view stem = name.substr(0, name.size() - std::string_view(".txt").size());
  return holds_word(text, name) || (stem.size() > kStamp && stem.ends_with('Z') &&
                                    stem[stem.size() - 7] == 'T' && holds_word(text, stem));
}

// ", and <later> is a later run of <what> in build <build>: the ", for the first later run of what
// `e` holds whose file `named` does not hold, or empty if there is none. A row or line that names
// the earlier file beside every later one speaks of each run, and stands.
std::string replaced(const ResultsEntry& e, const HostFiles& host, const Retired& retired,
                     const std::function<bool(const std::string&)>& named) {
  for (const LaterRun& later : later_runs(e, host, retired)) {
    if (named(later.entry->name)) {
      continue;
    }
    std::string out = ", and ";
    out += later.entry->name;
    out += " is a later run of ";
    out += later.what;
    out += " in build ";
    out += e.file.required("simd_cmake_target");
    out += ": the ";
    return out;
  }
  return {};
}

// A verdicts row cites only the latest run of what it cites, or every later run beside an earlier
// one.
std::expected<void, std::string> rows_cite_latest(const std::vector<VerdictRow>& rows,
                                                  const Hosts& hosts, const Retired& retired) {
  for (const VerdictRow& row : rows) {
    const auto host = hosts.find(row.host);
    if (host == hosts.end()) {
      continue;  // check_cited_files refuses what this host does not hold
    }
    const auto cites = [&row](const std::string& name) {
      return std::ranges::find(row.files, "results/" + row.host + "/" + name) != row.files.end();
    };
    for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
      const std::string name = path.substr(path.rfind('/') + 1);
      const auto entry = std::ranges::find(host->second.results, name, &ResultsEntry::name);
      if (entry == host->second.results.end() || path != "results/" + row.host + "/" + name) {
        continue;
      }
      if (const std::string why = replaced(*entry, host->second, retired, cites); !why.empty()) {
        std::string error = "results/verdicts.csv: " + target_on({row.target, row.host});
        error += " cites ";
        error += name;
        error += why;
        error += "row is the writer's to bring up to date";
        return std::unexpected(error);
      }
    }
  }
  return {};
}

// A counted "Measured" line names only the latest run of what it names, or every later run beside
// an earlier one.
std::expected<void, std::string> lines_name_latest(const std::vector<MeasuredLine>& lines,
                                                   const Hosts& hosts, const Retired& retired) {
  for (const MeasuredLine& line : lines) {
    if (line.waiting || line.not_counted) {
      continue;  // a line that is not counted may tell of an earlier run
    }
    const auto names = [&line](const std::string& name) { return names_file(line.text, name); };
    for (const auto& [label, host] : hosts) {
      for (const ResultsEntry& e : host.results) {
        if (!names_file(line.text, e.name)) {
          continue;
        }
        if (const std::string why = replaced(e, host, retired, names); !why.empty()) {
          return std::unexpected("BENCHMARKS.md line " + std::to_string(line.line) +
                                 ": a \"Measured\" line of " + line.target + " names " + e.name +
                                 why + "line is the writer's to bring up to date");
        }
      }
    }
  }
  return {};
}

// "<file> holds its successor <name>" for the first file of the host holding a successor of
// `name`, or empty if `name` is not retired or no file holds one.
std::string successor_held(std::string_view name, const HostFiles& host, const Retired& retired) {
  const auto row = std::ranges::find(retired, name, &RetiredName::name);
  if (row == retired.end()) {
    return {};
  }
  for (const ResultsEntry& other : host.results) {
    for (const std::string& successor : row->successors) {
      if (holds_benchmark(other, successor)) {
        return other.name + " holds its successor " + successor;
      }
    }
  }
  return {};
}

// A counted row cites no file holding a retired benchmark name once a file of its host holds a
// successor of that name, whatever its build: the row is the writer's to bring up to date.
std::expected<void, std::string> rows_cite_no_retired(const std::vector<VerdictRow>& rows,
                                                      const Hosts& hosts, const Retired& retired) {
  for (const VerdictRow& row : rows) {
    const auto host = hosts.find(row.host);
    if (!is_counted(row) || row.basis != "files" || host == hosts.end()) {
      continue;
    }
    for (const std::string& path : row.files) {
      const auto entry = std::ranges::find(host->second.results, path.substr(path.rfind('/') + 1),
                                           &ResultsEntry::name);
      if (entry == host->second.results.end()) {
        continue;  // check_cited_files refuses a file the host does not hold
      }
      for (const std::string& name : entry->benchmarks) {
        if (const std::string held = successor_held(name, host->second, retired); !held.empty()) {
          std::string error = "results/verdicts.csv: " + target_on({row.target, row.host});
          error += " cites ";
          error += entry->name;
          error += ", which holds ";
          error += name;
          error += ", a retired name, and ";
          error += held;
          error += ": the row is the writer's to bring up to date";
          return std::unexpected(error);
        }
      }
    }
  }
  return {};
}

// A results file a line names by its stamped name, "<name>-20261117T083521Z" with ".txt" or not,
// as the line writes it, with the path before it if there is one.
struct StampedName {
  std::string written;
  std::string host;        // the host of a "results/<host>/" path; empty for a name with no path
  std::string stem;        // the name without ".txt"
  bool elsewhere = false;  // under a host's folder, or a path outside results/<host>/
};

bool is_name_char(char c) { return is_alnum(c) || c == '.' || c == '-' || c == '_'; }

constexpr std::size_t kStampLength = std::string_view("20261117T083521Z").size();

// Whether a UTC stamp, 20261117T083521Z, starts at `at`.
bool is_stamp_at(std::string_view text, std::size_t at) {
  constexpr std::size_t kDate = 8;
  if (at + kStampLength > text.size() || text[at + kDate] != 'T' ||
      text[at + kStampLength - 1] != 'Z') {
    return false;
  }
  const std::string_view stamp = text.substr(at, kStampLength);
  return all_in(stamp.substr(0, kDate), '0', '9') &&
         all_in(stamp.substr(kDate + 1, kStampLength - kDate - 2), '0', '9');
}

// The path of a stamped name that begins at `start`: whether it is a host's, and which.
void read_path(std::string_view text, std::size_t start, StampedName& named, std::size_t& from) {
  if (start == 0 || text[start - 1] != '/') {
    return;
  }
  from = start - 1;
  while (from > 0 && (is_name_char(text[from - 1]) || text[from - 1] == '/')) {
    --from;
  }
  const std::string_view dir = text.substr(from, start - from);  // ends in '/'
  constexpr std::string_view kResults = "results/";
  const std::string_view host = dir.starts_with(kResults)
                                    ? dir.substr(kResults.size(), dir.size() - kResults.size() - 1)
                                    : std::string_view{};
  named.elsewhere = host.empty() || host.contains('/');
  named.host = named.elsewhere ? std::string() : std::string(host);
}

std::vector<StampedName> stamped_names(std::string_view text) {
  std::vector<StampedName> out;
  for (std::size_t at = 1; at + kStampLength <= text.size(); ++at) {
    if (text[at - 1] != '-' || !is_stamp_at(text, at)) {
      continue;
    }
    std::size_t start = at - 1;
    while (start > 0 && is_name_char(text[start - 1])) {
      --start;
    }
    std::size_t end = at + kStampLength;
    if (text.substr(end).starts_with(".txt")) {
      end += std::string_view(".txt").size();
    }
    if (start + 1 == at || (end < text.size() && is_name_char(text[end]) && text[end] != '.')) {
      continue;  // no name before the stamp, or the stamp is inside a longer word
    }
    StampedName named{.written = {},
                      .host = {},
                      .stem = std::string(text.substr(start, at + kStampLength - start)),
                      .elsewhere = false};
    std::size_t from = start;
    read_path(text, start, named, from);
    named.written = std::string(text.substr(from, end - from));
    out.push_back(std::move(named));
  }
  return out;
}

// Whether the tree holds the results file or fault report a line names, under its host if the
// line gives one.
bool in_tree(const StampedName& named, const Hosts& hosts) {
  const std::string name = named.stem + ".txt";
  const auto holds = [&name](const HostFiles& host) {
    return std::ranges::find(host.results, name, &ResultsEntry::name) != host.results.end() ||
           std::ranges::find(host.faults, name, &FaultEntry::name) != host.faults.end();
  };
  if (!named.host.empty()) {
    const auto host = hosts.find(named.host);
    return host != hosts.end() && holds(host->second);
  }
  return std::ranges::any_of(hosts, [&holds](const auto& entry) { return holds(entry.second); });
}

// A counted "Measured" line names, by its stamped name, only a results file the tree holds, under
// the host its path gives. A host folder's files, which the pages do not read, and paths outside
// results/<host>/ are not held to it.
std::expected<void, std::string> lines_name_files(const std::vector<MeasuredLine>& lines,
                                                  const Hosts& hosts) {
  for (const MeasuredLine& line : lines) {
    if (line.waiting || line.not_counted) {
      continue;
    }
    for (const StampedName& named : stamped_names(line.text)) {
      if (!named.elsewhere && !in_tree(named, hosts)) {
        return std::unexpected("BENCHMARKS.md line " + std::to_string(line.line) +
                               ": a \"Measured\" line of " + line.target + " names " +
                               named.written + ", which is not a results file in the tree");
      }
    }
  }
  return {};
}

// A verdicts row cites, and a counted "Measured" line names, only the latest run of what it
// cites, or every later run beside an earlier one: after a rerun, each is the writer's to bring up
// to date. A counted row cites no retired name its host has a successor of, and a counted line
// names no results file the tree does not hold.
std::expected<void, std::string> check_cites_latest(const std::vector<VerdictRow>& rows,
                                                    const std::vector<MeasuredLine>& lines,
                                                    const Hosts& hosts, const Retired& retired) {
  if (auto cited = rows_cite_latest(rows, hosts, retired); !cited) {
    return cited;
  }
  if (auto named = lines_name_latest(lines, hosts, retired); !named) {
    return named;
  }
  if (auto retired_cited = rows_cite_no_retired(rows, hosts, retired); !retired_cited) {
    return retired_cited;
  }
  return lines_name_files(lines, hosts);
}

std::expected<void, std::string> check_cited_files(const std::vector<VerdictRow>& rows,
                                                   const Hosts& hosts, const DocsInputs& inputs) {
  for (const VerdictRow& row : rows) {
    for (const std::string& name : row.files) {
      if (row.basis == "test" && std::ranges::find(inputs.tests, name) == inputs.tests.end()) {
        return std::unexpected("results/verdicts.csv: " + target_on({row.target, row.host}) +
                               " names the test " + name +
                               ", which no TEST or TEST_F line under tests/ defines");
      }
      if (row.basis == "reference" &&
          std::ranges::find(inputs.references, name) == inputs.references.end()) {
        return std::unexpected("results/verdicts.csv: " + target_on({row.target, row.host}) +
                               " names " + name + ", which is not a file under references/");
      }
    }
    if (row.basis != "files") {
      continue;
    }
    for (const std::string& path : row.files) {
      const std::string name = path.substr(path.rfind('/') + 1);
      const auto host = hosts.find(row.host);
      const bool present = host != hosts.end() &&
                           std::ranges::find(host->second.results, name, &ResultsEntry::name) !=
                               host->second.results.end();
      if (!present) {
        return std::unexpected("results/verdicts.csv: " + path +
                               " is not a results file in results/" + row.host + "/");
      }
    }
  }
  return {};
}

std::string headline_key(const HeadlineRow& row) {
  return row.detail.empty() ? row.source : row.source + " " + row.detail;
}

// met, missed, or none for an INVALID run.
std::string_view headline_verdict(const Evaluated& cell) {
  if (cell.verdict.starts_with("met")) {
    return "met";
  }
  return cell.verdict.starts_with("missed") ? "missed" : "none";
}

// --- results/stated.csv: each met or missed row by the words of its line ---

struct VerdictWord {
  std::size_t begin = 0;
  std::size_t end = 0;
  std::string word;  // lower case
  bool met = false;
};

// The verdict words of a text, in order.
std::vector<VerdictWord> verdict_words(std::string_view text) {
  std::vector<VerdictWord> out;
  std::size_t at = 0;
  while (at < text.size()) {
    if (!is_letter(text[at])) {
      ++at;
      continue;
    }
    std::size_t end = at;
    std::string word;
    for (; end < text.size() && is_letter(text[end]); ++end) {
      word += ascii_lower(text[end]);
    }
    const bool met = word == "met" || word == "meets" || word == "meeting";
    if (met || word == "missed" || word == "misses" || word == "missing") {
      out.push_back({.begin = at, .end = end, .word = std::move(word), .met = met});
    }
    at = end;
  }
  return out;
}

// The words of a text: its runs of letters and digits, in lower case.
std::vector<std::string> words_of(std::string_view text) {
  std::vector<std::string> out;
  std::string word;
  for (const char c : text) {
    if (is_alnum(c)) {
      word += ascii_lower(c);
    } else if (!word.empty()) {
      out.push_back(std::move(word));
      word.clear();
    }
  }
  if (!word.empty()) {
    out.push_back(std::move(word));
  }
  return out;
}

std::string row_name(std::string_view target, std::string_view host, std::string_view condition) {
  return std::string(target) + " on " + std::string(host) + " (" + std::string(condition) + ")";
}

bool is_judged(const VerdictRow& row) { return row.verdict == "met" || row.verdict == "missed"; }

// The counted "Measured" lines of a target that name a host, or name none for `any`.
std::vector<const MeasuredLine*> lines_of(const std::vector<MeasuredLine>& lines,
                                          std::string_view target, std::string_view host) {
  std::vector<const MeasuredLine*> out;
  for (const MeasuredLine& m : lines) {
    const bool on =
        host == kAnyHost ? m.hosts.empty() : std::ranges::find(m.hosts, host) != m.hosts.end();
    if (m.target == target && on && !m.not_counted && !m.waiting) {
      out.push_back(&m);
    }
  }
  return out;
}

// The parts of a refusal joined, built in one string.
std::string joined(std::initializer_list<std::string_view> parts) {
  std::string out;
  for (const std::string_view part : parts) {
    out += part;
  }
  return out;
}

// Whether the text after a quote goes on with the size or the bar of what the quote states: with
// "by", "against", "over" or "under" and what follows them, after a space or a comma. "by" a test
// is no size.
bool goes_on(std::string_view rest) {
  if (rest.starts_with(',')) {
    rest.remove_prefix(1);
  }
  for (const std::string_view more : {" by ", " against ", " over ", " under ", " is "}) {
    if (rest.starts_with(more)) {
      const std::string_view after = rest.substr(more.size());
      return !after.starts_with("test") && !after.starts_with("a test");
    }
  }
  return false;
}

// The rest of the line after `quote` where every counted line that holds it cuts it off from the
// size or the bar it goes on to give, or nothing.
std::string cut_from(std::string_view quote, const std::vector<const MeasuredLine*>& on) {
  std::string out;
  for (const MeasuredLine* m : on) {
    for (std::size_t at = m->text.find(quote); at != std::string::npos;
         at = m->text.find(quote, at + 1)) {
      const std::string_view rest = std::string_view(m->text).substr(at + quote.size());
      if (!goes_on(rest)) {
        return {};
      }
      out = std::string(rest.substr(0, std::min<std::size_t>(rest.find(". "), 40)));
    }
  }
  return out;
}

// One stated row against its verdict row and its lines.
std::expected<void, std::string> check_quotes(const StatedRow& stated, const VerdictRow& row,
                                              const std::vector<const MeasuredLine*>& on) {
  const std::string what =
      "results/stated.csv: " + row_name(stated.target, stated.host, stated.condition) + ": ";
  std::vector<std::string> held;
  bool any_word = false;
  for (const std::string& quote : stated.quotes) {
    const bool found = std::ranges::any_of(
        on, [&quote](const MeasuredLine* m) { return m->text.contains(quote); });
    if (!found) {
      return std::unexpected(
          joined({what, R"(")", quote, R"(" is in no counted "Measured" line of )", stated.target,
                  " that names ", stated.host}));
    }
    if (const std::string rest = cut_from(quote, on); !rest.empty()) {
      return std::unexpected(
          joined({what, R"(")", quote, R"(" stops before ")", rest,
                  R"(": a quote holds the size and the bar its sentence goes on to give)"}));
    }
    for (const VerdictWord& w : verdict_words(quote)) {
      any_word = true;
      if (w.met != (row.verdict == "met")) {
        return std::unexpected(
            joined({what, R"(")", quote, R"(" holds )", w.word, ", and the row is ", row.verdict}));
      }
    }
    for (std::string& word : words_of(quote)) {
      held.push_back(std::move(word));
    }
  }
  if (!any_word) {
    return std::unexpected(what + "no quote holds a verdict word");
  }
  for (const std::string& word : words_of(stated.condition)) {
    if (std::ranges::find(held, word) == held.end()) {
      return std::unexpected(
          joined({what, "the condition's word `", word, "` is in none of its quotes"}));
    }
  }
  return {};
}

// The text from the last "; ", ": " or ". " before a verdict word to the word's end.
std::string clause_of(std::string_view text, const VerdictWord& w) {
  std::size_t begin = 0;
  for (const std::string_view mark : {"; ", ": ", ". "}) {
    const std::size_t at = text.substr(0, w.begin).rfind(mark);
    if (at != std::string_view::npos) {
      begin = std::max(begin, at + mark.size());
    }
  }
  return std::string(text.substr(begin, w.end - begin));
}

// Every verdict word of a target's counted lines on a host lies inside a quote of one of its
// rows there.
std::expected<void, std::string> check_covered(const std::vector<const MeasuredLine*>& on,
                                               const std::vector<std::string>& quotes,
                                               std::string_view target, std::string_view host) {
  for (const MeasuredLine* m : on) {
    std::vector<bool> covered(m->text.size(), false);
    for (const std::string& quote : quotes) {
      for (std::size_t at = m->text.find(quote); at != std::string::npos;
           at = m->text.find(quote, at + 1)) {
        std::fill_n(covered.begin() + static_cast<std::ptrdiff_t>(at), quote.size(), true);
      }
    }
    for (const VerdictWord& w : verdict_words(m->text)) {
      if (!covered[w.begin]) {
        return std::unexpected("BENCHMARKS.md line " + std::to_string(m->line) + ": `" + w.word +
                               "` in \"" + clause_of(m->text, w) + "\" states a verdict of " +
                               std::string(target) + " on " + std::string(host) +
                               " that no row of results/stated.csv quotes");
      }
    }
  }
  return {};
}

// Each met or missed row has one stated row whose quotes state it, and each stated row has its
// row; and every verdict word of a target's lines on a host is quoted by one of its rows.
std::expected<void, std::string> check_stated(const std::vector<VerdictRow>& rows,
                                              const std::vector<StatedRow>& stated,
                                              const std::vector<MeasuredLine>& lines) {
  const auto row_of = [&rows](const StatedRow& s) {
    return std::ranges::find_if(rows, [&s](const VerdictRow& r) {
      return is_judged(r) && r.target == s.target && r.host == s.host && r.condition == s.condition;
    });
  };
  for (const StatedRow& s : stated) {
    if (row_of(s) == rows.end()) {
      return std::unexpected("results/stated.csv: " + row_name(s.target, s.host, s.condition) +
                             " has no met or missed row in results/verdicts.csv");
    }
  }
  std::map<TargetHost, std::vector<std::string>> quotes;
  for (const VerdictRow& row : rows) {
    if (!is_judged(row)) {
      continue;
    }
    const auto s = std::ranges::find_if(stated, [&row](const StatedRow& x) {
      return x.target == row.target && x.host == row.host && x.condition == row.condition;
    });
    if (s == stated.end()) {
      return std::unexpected(
          "results/verdicts.csv: " + row_name(row.target, row.host, row.condition) + " is " +
          row.verdict + ", and results/stated.csv has no row for it");
    }
    if (auto checked = check_quotes(*s, row, lines_of(lines, row.target, row.host)); !checked) {
      return checked;
    }
    auto& pair = quotes[{row.target, row.host}];
    pair.insert(pair.end(), s->quotes.begin(), s->quotes.end());
  }
  for (const auto& [key, s] : stated_by_lines(lines)) {
    const auto q = quotes.find(key);
    const std::vector<std::string> none;
    if (auto covered = check_covered(lines_of(lines, key.first, key.second),
                                     q == quotes.end() ? none : q->second, key.first, key.second);
        !covered) {
      return covered;
    }
  }
  return {};
}

// Registered run 5's files and verdict rows on each host with a later window (RunWindowReads).
RunWindowReads window_reads(const Hosts& hosts, const std::vector<VerdictRow>& verdicts,
                            const HostRuns& runs) {
  RunWindowReads out;
  for (const auto& [label, run] : runs) {
    const RunWindows& windows = run.windows;
    if (windows.records.size() < 2) {
      continue;
    }
    const HostFiles& host = hosts.find(label)->second;
    const std::string folder = "results/" + label;
    out.summaries[folder + std::string(kSummaryPath)] = label;
    const auto add = [&](const std::string& path, std::size_t window, const std::string& step) {
      out.files[path] = {.host = label,
                         .window = window,
                         .date = window_date(windows.records[window]),
                         .step = step};
    };
    for (const ResultsEntry& e : host.results) {
      const auto step = windows.steps.find(step_of(e.name));
      if (step != windows.steps.end() &&
          e.file.required("commit") == windows.records.front().commit) {
        add(folder + "/" + e.name, step->second.window, step->first);
      }
    }
    for (std::size_t i = 1; i < windows.records.size(); ++i) {
      if (const auto& control = windows.records[i].control; control && control->second.ran) {
        add(folder + std::string(kRecordsDir) + control->second.file, i, "");
      }
    }
    for (const VerdictRow& row : verdicts) {
      std::string words =
          row.host != label
              ? std::string()
              : windows_words(window_dates(
                    windows, run_steps_cited(row, host, windows.records.front().commit)));
      if (!words.empty()) {
        out.rows.push_back({.target = row.target,
                            .host = row.host,
                            .condition = row.condition,
                            .words = std::move(words)});
      }
    }
  }
  return out;
}

// Each counted "Measured" line that states the verdict of a row on files of different windows, by
// a quote of its row of results/stated.csv, says so.
std::expected<void, std::string> check_verdicts_say_windows(
    const RunWindowReads& windows, const std::vector<StatedRow>& stated,
    const std::vector<MeasuredLine>& lines) {
  for (const RunWindowReads::Row& row : windows.rows) {
    const auto s = std::ranges::find_if(stated, [&row](const StatedRow& x) {
      return x.target == row.target && x.host == row.host && x.condition == row.condition;
    });
    if (s == stated.end()) {
      continue;  // a row that is neither met nor missed: no line states its verdict
    }
    for (const MeasuredLine* m : lines_of(lines, row.target, row.host)) {
      const bool states = std::ranges::any_of(
          s->quotes, [m](const std::string& quote) { return m->text.contains(quote); });
      if (states && !seen_text(m->text).contains(row.words)) {
        return std::unexpected(
            joined({"BENCHMARKS.md: line ", std::to_string(m->line), " states the verdict of ",
                    row_name(row.target, row.host, row.condition),
                    ", which reads rows of registered run 5 of different windows, and does not ",
                    "say so: it needs the words \"", row.words, "\""}));
      }
    }
  }
  return {};
}

// BENCHMARKS.md's figures of registered run 5 (check_benchmarks_figures), and each of its lines
// that reads the run's rows of different windows, by a verdict it states, a figure or a file it
// names, saying so.
std::expected<FigureCounts, std::string> check_benchmarks_run(
    const DocsInputs& inputs, const std::vector<VerdictRow>& verdicts, const Hosts& hosts,
    const RunWindowReads& windows, const std::vector<StatedRow>& stated,
    const std::vector<MeasuredLine>& measured) {
  auto counts = check_benchmarks_figures(inputs, verdicts, hosts);
  if (!counts) {
    return counts;
  }
  if (auto said = check_verdicts_say_windows(windows, stated, measured); !said) {
    return std::unexpected(said.error());
  }
  HandLines page;
  std::size_t number = 0;
  for (const std::string_view line : lines(inputs.benchmarks)) {
    page["BENCHMARKS.md"][++number] = std::string(line);
  }
  if (auto said =
          check_windows_said(inputs.benchmarks_figures.value_or(std::string(kFiguresHeader) + "\n"),
                             kBenchmarksFigures, page, windows, inputs.figure_files);
      !said) {
    return std::unexpected(said.error());
  }
  return counts;
}

// Every headline row but an oracle run is named by exactly one verdict row, which agrees with
// it; a verdict row names only a headline row that exists.
std::expected<void, std::string> check_against_headline(const std::vector<VerdictRow>& rows,
                                                        const std::vector<HeadlineRow>& spec,
                                                        const std::vector<Evaluated>& cells) {
  for (std::size_t i = 0; i < spec.size(); ++i) {
    if (spec[i].kind == kOracleRunKind) {
      continue;
    }
    const std::string key = headline_key(spec[i]);
    const std::string what = "headline " + spec[i].id + " on " + spec[i].host + " (" + key + ")";
    std::size_t count = 0;
    for (const VerdictRow& row : rows) {
      if (row.target != spec[i].id || row.host != spec[i].host || row.headline != key) {
        continue;
      }
      ++count;
      if (row.verdict != headline_verdict(cells[i])) {
        return std::unexpected(what + " computes " + std::string(headline_verdict(cells[i])) +
                               ", and results/verdicts.csv says " + row.verdict);
      }
    }
    if (count != 1) {
      return std::unexpected(what + " is named by " + std::to_string(count) +
                             " rows of results/verdicts.csv, not one");
    }
  }
  for (const VerdictRow& row : rows) {
    const bool named = std::ranges::any_of(spec, [&row](const HeadlineRow& h) {
      return h.kind != kOracleRunKind && h.id == row.target && h.host == row.host &&
             headline_key(h) == row.headline;
    });
    if (!row.headline.empty() && !named) {
      return std::unexpected("results/verdicts.csv: " + target_on({row.target, row.host}) +
                             " names headline row " + row.headline +
                             ", which results/headline.csv does not have");
    }
  }
  return {};
}

struct TargetLink {
  std::size_t line = 0;  // the target's first "Measured" line, for the order
  std::string anchor;
};

std::expected<std::map<std::string, TargetLink, std::less<>>, std::string> target_links(
    const std::vector<MeasuredLine>& lines) {
  std::map<std::string, TargetLink, std::less<>> links;
  for (const MeasuredLine& m : lines) {
    if (m.anchor.empty()) {
      return std::unexpected("BENCHMARKS.md: the heading above line " + std::to_string(m.line) +
                             " has a byte outside ASCII, so its anchor is not known");
    }
    links.emplace(m.target, TargetLink{.line = m.line, .anchor = m.anchor});
  }
  return links;
}

std::string target_link(std::string_view target,
                        const std::map<std::string, TargetLink, std::less<>>& links) {
  return "[" + std::string(target) + "](BENCHMARKS.md#" + links.find(target)->second.anchor + ")";
}

// "met at 1.05": a run's outcome and figure as words.
std::string run_words(std::string_view run) {
  const std::size_t space = run.find(' ');
  return std::string(run.substr(0, space)) + " at " + std::string(run.substr(space + 1));
}

// Why a row is not counted, with both runs where it has them: "one thread: the withdrawn run met
// at 1.05, the rerun missed at 1.12".
std::string uncounted_runs(const VerdictRow& row) {
  std::string out = row.condition.empty() ? std::string() : row.condition + ": ";
  if (row.verdict == "split") {
    return out + "the withdrawn run " + run_words(row.withdrawn) + ", the rerun " +
           run_words(row.rerun);
  }
  out += "marked, failed the rule on every run, its last run " + run_words(row.rerun);
  return out + (row.withdrawn.empty() ? "" : ", the withdrawn run " + run_words(row.withdrawn));
}

// One host's rows, gathered for its line of the counts.
struct HostTally {
  std::map<std::size_t, std::string> order;  // first line -> target, counted rows only
  std::map<std::string, Stated, std::less<>> by_target;
  std::vector<std::string> commits;      // of the cited files, in backticks, first seen first
  std::vector<std::string> not_counted;  // each linked, with its runs
  std::vector<std::string> waiting;      // each linked, with what waits
  std::set<std::string, std::less<>> parts_wait;  // the targets with a waiting row
  std::map<std::string, std::string, std::less<>> none_conditions;  // what a none row says
  bool tests = false;
  bool curated = false;                      // a row rests on a curated file under references/
  std::set<std::string, std::less<>> again;  // targets with a row that carries the note
};

void add_commits(const VerdictRow& row, const HostFiles& files, std::vector<std::string>& out) {
  for (const std::string& path : row.files) {
    const auto entry =
        std::ranges::find(files.results, path.substr(path.rfind('/') + 1), &ResultsEntry::name);
    const std::string commit = "`" + short_commit(entry->file.required("commit")) + "`";
    if (std::ranges::find(out, commit) == out.end()) {
      out.push_back(commit);
    }
  }
}

// The targets of a host with a counted row that carries the note.
std::set<std::string, std::less<>> again_of(std::string_view host, const Remeasure& notes) {
  std::set<std::string, std::less<>> out;
  for (const auto& [row, marks] : notes.rows) {
    if (row->host == host && is_counted(*row)) {
      out.insert(row->target);
    }
  }
  return out;
}

HostTally tally_host(std::string_view host, const std::vector<VerdictRow>& rows,
                     const std::map<std::string, TargetLink, std::less<>>& links,
                     const Hosts& hosts, const Remeasure& notes) {
  HostTally t;
  t.again = again_of(host, notes);
  for (const VerdictRow& row : rows) {
    if (row.host != host) {
      continue;
    }
    if (is_waiting(row)) {
      t.waiting.push_back(target_link(row.target, links) +
                          (row.condition.empty() ? "" : " (" + row.condition + ")"));
      t.parts_wait.insert(row.target);
      continue;
    }
    if (!is_counted(row)) {
      t.not_counted.push_back(target_link(row.target, links) + " (" + uncounted_runs(row) + ")");
    } else {
      t.order.emplace(links.find(row.target)->second.line, row.target);
    }
    Stated& s = t.by_target[row.target];
    s.met = s.met || row.verdict == "met";
    s.missed = s.missed || row.verdict == "missed";
    s.none = s.none || row.verdict == "none";
    if (row.verdict == "none" && !row.condition.empty()) {
      std::string& said = t.none_conditions[row.target];
      said += (said.empty() ? "" : "; ") + row.condition;
    }
    t.tests = t.tests || row.basis == "test";
    t.curated = t.curated || row.basis == "reference";
    if (row.basis == "files") {
      add_commits(row, hosts.find(host)->second, t.commits);
    }
  }
  return t;
}

// "`linux-zen1`, from the files of commit `8bb2116` and from tests".
std::string host_heading(std::string_view host, const HostTally& t) {
  if (host == kAnyHost) {
    return "By tests whose \"Measured\" line names no host";
  }
  std::vector<std::string> from;
  if (!t.commits.empty()) {
    from.push_back((t.commits.size() == 1 ? "the files of commit " : "the files of commits ") +
                   joined(t.commits));
  }
  if (t.curated) {
    from.emplace_back("a curated file");
  }
  if (t.tests) {
    from.emplace_back("tests");
  }
  std::string out = "`" + std::string(host) + "`, from ";
  for (std::size_t i = 0; i < from.size(); ++i) {
    if (i > 0) {
      out += i + 1 == from.size() ? " and from " : ", from ";
    }
    out += from[i];
  }
  return out;
}

// " Met, 2: a and b." or " Met, 0."
std::string group(std::string_view word, const std::vector<std::string>& items) {
  const std::string out = " " + std::string(word) + ", " + std::to_string(items.size());
  return out + (items.empty() ? "." : ": " + joined(items) + ".");
}

// The word a target's rows on a host read, for the line of those being measured again.
std::string_view read_word(const Stated& s) {
  if (s.met && s.missed) {
    return "met in part";
  }
  if (s.met || s.missed) {
    return s.met ? "met" : "missed";
  }
  return "no verdict stated";
}

// ", 6 being measured again (their earlier rows read: 2 met, 1 with no verdict stated)", the
// words by tally with no zero, or nothing.
std::string again_tally(const HostTally& t) {
  if (t.again.empty()) {
    return "";
  }
  std::map<std::string_view, std::size_t> by_word;
  for (const std::string& target : t.again) {
    ++by_word[read_word(t.by_target.at(target))];
  }
  std::string words;
  for (const std::string_view word : {"met", "missed", "met in part", "no verdict stated"}) {
    const auto n = by_word.find(word);
    if (n == by_word.end()) {
      continue;
    }
    words += (words.empty() ? "" : ", ") + std::to_string(n->second) + " " +
             (word == "no verdict stated" ? "with no verdict stated" : std::string(word));
  }
  return ", " + std::to_string(t.again.size()) +
         " being measured again (their earlier rows read: " + words + ")";
}

// The targets of a host whose rows carry the note, each linked with the word its rows read, on a
// line of their own after the host's counts, or nothing.
std::string again_line(std::string_view host, const HostTally& t,
                       const std::map<std::string, TargetLink, std::less<>>& links) {
  std::vector<std::string> again;
  for (const auto& [line, target] : t.order) {
    if (t.again.contains(target)) {
      again.push_back(target_link(target, links) + " (" +
                      std::string(read_word(t.by_target.at(target))) + ")");
    }
  }
  if (again.empty()) {
    return "";
  }
  return "- `" + std::string(host) +
         "`, being measured again, in none of the counts above until the new rows are in, each "
         "with the word its earlier rows read: " +
         joined(again) + ".\n";
}

// The targets of a host that stand under two counts, waiting on one part and judged on another:
// each with the word it is counted by.
std::vector<std::pair<std::string, std::string>> counted_twice(const HostTally& t) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& [line, target] : t.order) {
    const Stated& s = t.by_target.at(target);
    if (!t.parts_wait.contains(target) || t.again.contains(target) || (!s.met && !s.missed)) {
      continue;
    }
    const std::string word = s.met ? "met" : "missed";
    out.emplace_back(target, s.met && s.missed ? "met in part" : word);
  }
  return out;
}

// One host's line of the counts: its targets judged, met, missed and met in part, each named and
// linked, then its rows not counted with both runs, then those measured with no verdict; then,
// on a line of their own, its targets being measured again.
std::string host_counts(std::string_view host, const std::vector<VerdictRow>& rows,
                        const std::map<std::string, TargetLink, std::less<>>& links,
                        const Hosts& hosts, const Remeasure& notes) {
  const HostTally t = tally_host(host, rows, links, hosts, notes);
  std::vector<std::string> met;
  std::vector<std::string> missed;
  std::vector<std::string> part;
  std::vector<std::string> none;
  for (const auto& [line, target] : t.order) {
    const Stated& s = t.by_target.at(target);
    const std::string linked = target_link(target, links);
    if (t.again.contains(target)) {
      continue;
    }
    if (s.met && s.missed) {
      part.push_back(linked);
    } else if (s.met) {
      met.push_back(linked);
    } else if (s.missed) {
      missed.push_back(linked);
    } else {
      const auto said = t.none_conditions.find(target);
      none.push_back(linked + (said == t.none_conditions.end() ? "" : " (" + said->second + ")"));
    }
  }
  const std::size_t judged = met.size() + missed.size() + part.size();
  std::string out = "- " + host_heading(host, t) + ": " + std::to_string(judged) +
                    (judged == 1 ? " target" : " targets") + " judged.";
  out += group("Met", met);
  out += group("Missed", missed);
  out += group("Met in part", part);
  out += group("Not counted", t.not_counted);
  if (!none.empty()) {
    out += " Measured with no verdict stated: " + joined(none) + ".";
  }
  if (!t.waiting.empty()) {
    out += " Waiting for a run, neither judged nor counted: " + joined(t.waiting) + ".";
    std::vector<std::string> both;
    for (const auto& [target, word] : counted_twice(t)) {
      both.push_back(std::string(target).append(" as ").append(word));
    }
    if (!both.empty()) {
      out += " Also counted above, on another condition: " + joined(both) + ".";
    }
  }
  return out + "\n" + again_line(host, t, links);
}

// How many met or missed rows a headline row holds, how many rest on the words they quote, and
// what in the table no check reads.
std::string held_sentence(const std::vector<VerdictRow>& rows) {
  const auto judged = std::ranges::count_if(rows, is_judged);
  const auto headline = std::ranges::count_if(
      rows, [](const VerdictRow& r) { return is_judged(r) && !r.headline.empty(); });
  return "Of the " + std::to_string(judged) + " met or missed rows, " + std::to_string(headline) +
         " name a headline row, whose verdict the generator computes from its file and its bar; "
         "the other " +
         std::to_string(judged - headline) +
         " rest on the words of BENCHMARKS.md that each quotes in `results/stated.csv`, and no "
         "check recomputes them from the files they cite. The conditions and notes, and the "
         "withdrawn and rerun figures, are copied from `results/verdicts.csv`, written by hand "
         "from the files each row cites, and no check reads them against those files.";
}

std::string verdict_counts(const std::vector<VerdictRow>& rows,
                           const std::map<std::string, TargetLink, std::less<>>& links,
                           const Hosts& hosts, const Remeasure& notes, bool in_results_md) {
  std::string out =
      "Every verdict: [`results/verdicts.csv`](results/verdicts.csv) has one row for each verdict "
      "that a \"Measured\" line of [BENCHMARKS.md](BENCHMARKS.md) states, by target, host and "
      "condition, and " +
      std::string(in_results_md ? "the table below" : "[RESULTS.md](RESULTS.md#verdicts)") +
      " lists every row with its files and notes. The generator refuses a target, host and "
      "verdict that a line states and no row gives, a row that no line states, a row that "
      "disagrees with the headline row it names, and a cited file that is not in "
      "`results/<host>/`. Each met or missed row also quotes, in "
      "[`results/stated.csv`](results/stated.csv), the words of its line that state it, and the "
      "generator refuses a quote its line does not hold, a quote that stops before the size or the "
      "bar its sentence goes on to give, a quote with a verdict word of the "
      "other outcome, a word of the row's condition that no quote of the row holds, and a "
      "verdict word of a line that no row of its target and host quotes: so a verdict swapped "
      "between two conditions of one target, or a row added beside them, is refused. A target "
      "counts as met on a host if every one of its counted rows "
      "there is met, as missed if every one is missed, and as met in part if some are met and "
      "some missed, so a target with a missed row is never counted as met. A row is not "
      "counted, neither as met nor as missed, where a step withdrawn under the host's rule gave "
      "one outcome in the withdrawn run and the other in its rerun (the row gives both figures "
      "and both outcomes), or where its figure rests on a step that failed the rule on every run "
      "it was allowed (published with its mark); such a row is listed as not counted and names "
      "no headline row. A target with a row that carries the note of a binary measured again "
      "(its mark in the row's note) is in none of the met, missed or met in part counts until "
      "the new rows are in: it is listed on a line of its own, being measured again, with the "
      "word its earlier rows read, by one rule for every such target. A target whose step has no "
      "standing run on a host yet, withdrawn and to run again, has a waiting row there, neither "
      "judged nor counted, listed after the counts with what waits.\n\n";
  if (in_results_md) {
    out += held_sentence(rows) + "\n\n";
  }
  std::vector<std::string_view> order(kHostLabels.begin(), kHostLabels.end());
  order.push_back(kAnyHost);
  for (const std::string_view host : order) {
    if (std::ranges::any_of(rows, [host](const VerdictRow& row) { return row.host == host; })) {
      out += host_counts(host, rows, links, hosts, notes);
    }
  }
  return out;
}

// How many of a machine's waiting targets are counted as well, by the word they are counted under.
std::string twice_tally(const HostTally& t) {
  const auto both = counted_twice(t);
  std::string out;
  for (const std::string_view word : {"met", "missed", "met in part"}) {
    const auto n = std::ranges::count(both, word, &std::pair<std::string, std::string>::second);
    if (n > 0) {
      out += ", " + std::to_string(n) + (n == 1 ? " of which is" : " of which are") +
             " also counted as " + std::string(word) + ", on another condition";
    }
  }
  return out;
}

// One line of every target's counts by machine, judged, met, missed, met in part, waiting and
// being measured again, for the README under its first screen and for the write-up's scoreboard.
std::string count_line(const std::vector<VerdictRow>& rows,
                       const std::map<std::string, TargetLink, std::less<>>& links,
                       const Hosts& hosts, const Remeasure& notes) {
  std::vector<std::string_view> order(kHostLabels.begin(), kHostLabels.end());
  order.push_back(kAnyHost);
  std::string out = "Every target, by machine:";
  std::string_view separator = " ";
  for (const std::string_view host : order) {
    if (std::ranges::none_of(rows, [host](const VerdictRow& row) { return row.host == host; })) {
      continue;
    }
    const HostTally t = tally_host(host, rows, links, hosts, notes);
    std::size_t met = 0;
    std::size_t missed = 0;
    std::size_t part = 0;
    for (const auto& [line, target] : t.order) {
      const Stated& s = t.by_target.at(target);
      const bool counted = !t.again.contains(target);
      met += counted && s.met && !s.missed ? 1U : 0U;
      missed += counted && s.missed && !s.met ? 1U : 0U;
      part += counted && s.met && s.missed ? 1U : 0U;
    }
    out += std::string(separator) +
           (host == kAnyHost ? std::string("by tests that name no machine") : machine_name(host)) +
           ", " + std::to_string(met + missed + part) + " judged: " + std::to_string(met) +
           " met, " + std::to_string(missed) + " missed, " + std::to_string(part) +
           " met in part, " + std::to_string(t.waiting.size()) + " waiting";
    out += twice_tally(t) + again_tally(t);
    separator = "; ";
  }
  return out + ". [Every verdict, with its file](RESULTS.md#verdicts).\n";
}

std::vector<HeadlineFigure> headline_figures(const std::vector<HeadlineRow>& rows,
                                             const std::vector<Evaluated>& cells) {
  std::vector<HeadlineFigure> out;
  out.reserve(rows.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    out.push_back({.target = rows[i].id,
                   .host = rows[i].host,
                   .key = headline_key(rows[i]),
                   .kind = rows[i].kind,
                   .better = rows[i].better,
                   .measured = cells[i].measured,
                   .bar = rows[i].target_text,
                   .verdict = cells[i].verdict,
                   .value = cells[i].value,
                   .target_value = rows[i].target});
  }
  return out;
}

// A verdicts row's verdict cell.
std::string verdict_cell(const VerdictRow& row) {
  if (row.verdict == "split") {
    return "not counted: the runs differ";
  }
  if (row.verdict == "marked") {
    return "not counted: marked";
  }
  if (is_waiting(row)) {
    return "waiting for a run";
  }
  return row.verdict == "none" ? "none stated" : row.verdict;
}

// A verdicts row's runs cell: "withdrawn run met at 1.05; rerun missed at 1.12", or "-".
std::string runs_cell(const VerdictRow& row) {
  std::string runs = row.withdrawn.empty() ? "" : "withdrawn run " + run_words(row.withdrawn);
  if (!row.rerun.empty()) {
    runs += runs.empty() ? "" : "; ";
    runs += row.verdict == "marked" ? "last run " : "rerun ";
    runs += run_words(row.rerun);
  }
  return runs.empty() ? "-" : cell(runs);
}

// A verdicts row's files cell: each file linked, or "a test".
// A verdicts row's files cell: each file linked; the tests it names; the curated reference file,
// linked, which no check reruns; or "none yet".
std::string files_cell(const VerdictRow& row) {
  if (row.basis == "pending") {
    return "none yet";
  }
  std::string files;
  for (const std::string& path : row.files) {
    files += files.empty() ? "" : ", ";
    if (row.basis == "test") {
      files += "`" + path + "`";
    } else if (row.basis == "reference") {
      files += link(path);
    } else {
      files += file_link(row.host, path.substr(path.rfind('/') + 1));
    }
  }
  if (row.basis == "test") {
    return (row.files.size() == 1 ? "the test " : "the tests ") + files;
  }
  return row.basis == "reference" ? "the curated file " + files + ", rerun by no check" : files;
}

// A verdicts row's run conditions cell: the run and conditions of each run its files are from,
// "not recorded for <file>" for a file no row covers, or "-" for a row with no file.
std::string run_conditions_cell(const VerdictRow& row, const Hosts& hosts,
                                const Conditions& conditions) {
  std::vector<std::string> parts;
  const auto host = hosts.find(row.host);
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    const std::string name = path.substr(path.rfind('/') + 1);
    const auto entry = std::ranges::find(host->second.results, name, &ResultsEntry::name);
    const RunConditions* run = run_of(*entry, row.host, conditions);
    const std::string part =
        run == nullptr ? "not recorded for " + name : run->run + ": " + run->conditions;
    if (std::ranges::find(parts, part) == parts.end()) {
      parts.push_back(part);
    }
  }
  std::string out;
  for (const std::string& part : parts) {
    out += (out.empty() ? "" : "; ") + part;
  }
  return out.empty() ? "-" : cell(out);
}

// A row citing a file of the second build: each such file's link followed by "(vectorisers
// off)", and the note's first words that no verdict rests on that build's rows.
struct SecondBuildWords {
  std::string files;
  std::string note;
};

SecondBuildWords second_build_words(const VerdictRow& row, const Builds& builds) {
  if (row.basis != "files" || std::ranges::none_of(row.files, [&](const std::string& path) {
        return is_second_build(builds, row.host, path);
      })) {
    return {.files = files_cell(row), .note = {}};
  }
  std::string files;
  for (const std::string& path : row.files) {
    files += files.empty() ? "" : ", ";
    files += file_link(row.host, path.substr(path.rfind('/') + 1));
    if (is_second_build(builds, row.host, path)) {
      files += " (";
      files += kOffWords;
      files += ')';
    }
  }
  return {.files = files,
          .note = "no verdict rests on the second build's rows (" + std::string(kOffWords) + ")"};
}

// What the pages print from registered run 5's summaries, which the tool copies as written: the
// figures beside verdict rows, and the lines of the table of the windows in the hosts' sections,
// each once for every place it stands in.
struct Copied {
  std::vector<std::string> figures;
  std::vector<std::string> lines;
};

Copied run_figures(const HostRuns& runs) {
  Copied out;
  for (const auto& [label, run] : runs) {
    for (const auto& [row, figures] : run.figures) {
      out.figures.push_back(figures);
    }
    std::ranges::copy(run.other_lines, std::back_inserter(out.lines));
    for (const auto& [file, rows] : run.beside) {
      std::ranges::copy(rows | std::views::values, std::back_inserter(out.lines));
    }
    for (const auto& [file, rows] : run.lines) {
      for (const auto& [name, lines] : rows) {
        std::ranges::copy(lines, std::back_inserter(out.lines));
      }
    }
  }
  return out;
}

// A later window's control is read for the summary's table of the windows and for nothing else: a
// figure that results/writeup-figures.csv or results/benchmarks-figures.csv reads from its file is
// refused.
std::expected<void, std::string> check_controls_unread(const HostRuns& runs,
                                                       const FileReads& figures) {
  for (const auto& [label, run] : runs) {
    for (const StepRecord& record : run.windows.records) {
      const std::string path = "results/" + label + std::string(kRecordsDir) +
                               (record.control ? record.control->second.file : std::string());
      if (figures.contains(path)) {
        return std::unexpected(path + " is the file of the control of " + record.path +
                               ": it is read for the summary's table of the windows alone, and " +
                               figures.find(path)->second + " reads it");
      }
    }
  }
  return {};
}

// What the summary of a row's host says beside the row (`words`: why, or figures), or empty.
std::string_view run_words(const HostRuns& runs, const VerdictRow& row,
                           std::map<const VerdictRow*, std::string> RunRecords::* words) {
  const auto host = runs.find(row.host);
  if (host == runs.end()) {
    return {};
  }
  const auto& by_row = host->second.*words;
  const auto found = by_row.find(&row);
  return found == by_row.end() ? std::string_view() : std::string_view(found->second);
}

// `part` after the note's other parts, "; " between.
void append_part(std::string& note, std::string_view part) {
  if (part.empty()) {
    return;
  }
  if (!note.empty()) {
    note += "; ";
  }
  note += part;
}

// --- results/unsteady-sentences.csv: what BENCHMARKS.md, a page by hand, does with each unsteady
// row of a file a verdict row cites ---

constexpr std::string_view kUnsteadySheet = "results/unsteady-sentences.csv";
constexpr std::string_view kUnsteadyHeader = "target,host,file,row,kind,words";

struct UnsteadySentence {
  std::string target;
  std::string host;
  std::string file;  // results/<host>/<name>
  std::string row;   // its benchmark name
  std::string kind;  // marked: words of a Measured line, the row's mark among them; not-read: why
  std::string words;
};

// A line of the sheet split at its first five commas, the words the rest; none if it has fewer
// than six fields.
std::optional<UnsteadySentence> sheet_fields(std::string_view line) {
  std::array<std::string, 5> fields;
  for (std::string& field : fields) {
    const std::size_t comma = line.find(',');
    if (comma == std::string_view::npos) {
      return std::nullopt;
    }
    field = line.substr(0, comma);
    line.remove_prefix(comma + 1);
  }
  return UnsteadySentence{.target = std::move(fields[0]),
                          .host = std::move(fields[1]),
                          .file = std::move(fields[2]),
                          .row = std::move(fields[3]),
                          .kind = std::move(fields[4]),
                          .words = std::string(line)};
}

// Whether `row` is a second row for a row of `rows` (the same row of one file under one target and
// host): refused where either is not-read or both give the same words.
bool repeats_sheet_row(const std::vector<UnsteadySentence>& rows, const UnsteadySentence& row) {
  return std::ranges::any_of(rows, [&row](const UnsteadySentence& other) {
    const bool same = other.target == row.target && other.host == row.host &&
                      other.file == row.file && other.row == row.row;
    return same && (other.kind == "not-read" || row.kind == "not-read" || other.words == row.words);
  });
}

std::expected<std::vector<UnsteadySentence>, std::string> parse_unsteady_sentences(
    std::string_view text) {
  std::vector<UnsteadySentence> rows;
  bool header_seen = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string where = std::string(kUnsteadySheet) + ": line " + std::to_string(number);
    if (!header_seen) {
      if (line != kUnsteadyHeader) {
        return std::unexpected(where + " is not the header");
      }
      header_seen = true;
      continue;
    }
    auto row = sheet_fields(line);
    if (!row) {
      return std::unexpected(where + " has fewer than six fields");
    }
    if (!is_target_id(row->target) || !is_known_host(row->host) ||
        !is_results_path(row->file, row->host) || row->row.empty() || row->words.empty() ||
        (row->kind != "marked" && row->kind != "not-read")) {
      return std::unexpected(where +
                             ": not a target, a host, a file of its folder, a row, marked or "
                             "not-read, and words");
    }
    if (repeats_sheet_row(rows, *row)) {
      return std::unexpected(where + ": a second row for " + row->row + " of " + row->file +
                             " under " + row->target + " on " + row->host);
    }
    rows.push_back(std::move(*row));
  }
  if (!text.empty() && !header_seen) {
    return std::unexpected(std::string(kUnsteadySheet) + " has no header");
  }
  return rows;
}

const ResultsEntry* cited_entry(const Hosts& hosts, std::string_view host, std::string_view path) {
  const auto found = hosts.find(host);
  if (found == hosts.end()) {
    return nullptr;
  }
  const std::string_view name = path.substr(path.rfind('/') + 1);
  const auto entry = std::ranges::find(found->second.results, name, &ResultsEntry::name);
  return entry == found->second.results.end() ? nullptr : &*entry;
}

// The opening of the mark "(unsteady, cv X.X%)" a figure of an unsteady row carries.
constexpr std::string_view kMarkOpen = "(unsteady, cv ";

// The mark "(unsteady, cv X.X%)" of a sheet row's own row, from the cv its file gives it; empty if
// the row is not an unsteady row of a file of its host.
std::string own_mark(const Hosts& hosts, const UnsteadySentence& s) {
  const ResultsEntry* entry = cited_entry(hosts, s.host, s.file);
  if (entry == nullptr) {
    return {};
  }
  const auto cv = entry->cv.find(s.row);
  const std::string words = cv == entry->cv.end() ? std::string() : unsteady_words(cv->second);
  return words.empty() ? std::string() : "(" + words + ")";
}

// The first whole mark "(unsteady, cv ...)" in `words` that is not `own`, or nullopt. A mark the
// words end inside is not whole: it is the line's, and is held only as mark_held says.
std::optional<std::string_view> other_mark(std::string_view words, std::string_view own) {
  for (std::size_t at = words.find(kMarkOpen); at != std::string_view::npos;
       at = words.find(kMarkOpen, at + 1)) {
    const std::size_t close = words.find(')', at);
    if (close == std::string_view::npos) {
      break;
    }
    if (const std::string_view mark = words.substr(at, close + 1 - at); mark != own) {
      return mark;
    }
  }
  return std::nullopt;
}

// One row of results/unsteady-sentences.csv held: it is of an unsteady row of a file a verdict
// row of its target and host cites; if `marked`, its words carry the row's mark and stand on a
// Measured line of that target and host. Refused otherwise.
std::expected<void, std::string> hold_sheet_row(const UnsteadySentence& s,
                                                const std::vector<VerdictRow>& rows,
                                                const Hosts& hosts,
                                                const std::vector<MeasuredLine>& lines) {
  const std::string at = std::string(kUnsteadySheet) + ": " + s.row + " of " + s.file + " under " +
                         s.target + " on " + s.host;
  const bool cited = std::ranges::any_of(rows, [&s](const VerdictRow& r) {
    return r.target == s.target && r.host == s.host && r.basis == "files" &&
           std::ranges::find(r.files, s.file) != r.files.end();
  });
  const ResultsEntry* entry = cited_entry(hosts, s.host, s.file);
  if (!cited || entry == nullptr) {
    return std::unexpected(at + ": no verdict row of " + s.target + " on " + s.host +
                           " cites that file");
  }
  const auto cv = entry->cv.find(s.row);
  const std::string words = cv == entry->cv.end() ? std::string() : unsteady_words(cv->second);
  if (words.empty()) {
    return std::unexpected(at + ": not an unsteady row of that file");
  }
  if (s.kind != "marked") {
    return {};
  }
  if (!s.words.contains("(" + words + ")")) {
    return std::unexpected(at + ": the words do not carry the row's mark \"(" + words + ")\"");
  }
  if (const auto other = other_mark(s.words, "(" + words + ")")) {
    return std::unexpected(at + ": the words hold the mark \"" + std::string(*other) +
                           "\", which is not the row's own \"(" + words + ")\"");
  }
  const bool on_line = std::ranges::any_of(lines, [&s](const MeasuredLine& l) {
    return l.target == s.target && std::ranges::find(l.hosts, s.host) != l.hosts.end() &&
           l.text.contains(s.words);
  });
  if (!on_line) {
    return std::unexpected(at + ": no Measured line of " + s.target + " on " + s.host +
                           " in BENCHMARKS.md holds \"" + s.words + "\"");
  }
  return {};
}

// What the note of verdict row `row` says of unsteady row `name` (its mark's words `words`) of the
// file at `path`: the row, its cv, and what its sheet row says BENCHMARKS.md does with it. A met
// or missed row's unsteady row with no sheet row is refused.
std::expected<std::string, std::string> unsteady_part(const VerdictRow& row,
                                                      const std::string& path,
                                                      const std::string& name,
                                                      const std::string& words,
                                                      const std::vector<UnsteadySentence>& sheet) {
  const auto listed = std::ranges::find_if(sheet, [&](const UnsteadySentence& s) {
    return s.target == row.target && s.host == row.host && s.file == path && s.row == name;
  });
  if (listed == sheet.end() && is_judged(row)) {
    return std::unexpected(std::string(kUnsteadySheet) + " has no row for " + name + " of " + path +
                           " (" + words + "), a file the " + row.verdict + " row of " + row.target +
                           " on " + row.host + " cites");
  }
  std::string part = "`" + name + "` of " + path.substr(path.rfind('/') + 1) + " (" + words + ")";
  if (listed != sheet.end()) {
    part += listed->kind == "marked"
                ? ", marked where BENCHMARKS.md gives a figure of it"
                : ", no figure of it on BENCHMARKS.md's line: " + cell(listed->words);
  }
  return part;
}

// The parts (unsteady_part) for every unsteady row of the files verdict row `row` cites, joined by
// "; ", or empty.
std::expected<std::string, std::string> row_unsteady_parts(
    const VerdictRow& row, const Hosts& hosts, const std::vector<UnsteadySentence>& sheet) {
  std::string parts;
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    const ResultsEntry* entry = cited_entry(hosts, row.host, path);
    for (const auto& [name, cv] : entry == nullptr ? decltype(entry->cv){} : entry->cv) {
      const std::string words = unsteady_words(cv);
      if (words.empty()) {
        continue;
      }
      const auto one = unsteady_part(row, path, name, words, sheet);
      if (!one) {
        return std::unexpected(one.error());
      }
      parts += parts.empty() ? "" : "; ";
      parts += *one;
    }
  }
  return parts;
}

constexpr double kNsPerMs = 1e6;

// The mean time of row `name` of `file` in ms as the AAD tables write it, to four significant
// figures ("0.4675"); empty if the file gives none.
std::string time_ms_text(const ResultsFile& file, std::string_view name) {
  const ResultsSection* section = file.section(kBenchmarkSection);
  const auto mean = section == nullptr
                        ? std::expected<std::string, std::string>(std::unexpected(std::string()))
                        : parse_json(section->body).and_then([name](const JsonValue& json) {
                            return benchmark_mean_time(json, name);
                          });
  const auto ns = mean ? parse_number(*mean) : std::nullopt;
  return ns ? format("%.4g", *ns / kNsPerMs) : std::string();
}

// Where each place ends at which `text` gives `figure` as a number of its own: no letter, digit
// or '.' before it, and after it no letter or digit, nor a '.' or ',' followed by a digit.
std::vector<std::size_t> number_places(std::string_view text, std::string_view figure) {
  const auto digit = [text](std::size_t i) {
    return i < text.size() && text[i] >= '0' && text[i] <= '9';
  };
  std::vector<std::size_t> out;
  for (std::size_t at = text.find(figure); !figure.empty() && at != std::string_view::npos;
       at = text.find(figure, at + 1)) {
    const std::size_t end = at + figure.size();
    const bool before = at > 0 && (is_letter(text[at - 1]) || digit(at - 1) || text[at - 1] == '.');
    const bool after =
        end < text.size() && (is_letter(text[end]) || digit(end) ||
                              ((text[end] == '.' || text[end] == ',') && digit(end + 1)));
    if (!before && !after) {
      out.push_back(end);
    }
  }
  return out;
}

// Why the note of `row` is refused: it gives the time `time` of unsteady row `name` of the file at
// `path` `count` times as a number of its own, where its mark (`words`) stands after it once.
std::string time_not_once(const VerdictRow& row, std::string_view name, std::string_view path,
                          std::string_view time, std::size_t count, std::string_view words) {
  return "results/verdicts.csv: the note of " + row.target + " on " + row.host +
         " gives the time of " + std::string(name) + " of " + std::string(path) + " (" +
         std::string(time) + " ms) " + std::to_string(count) +
         " times as a number of its own, and its mark (" + std::string(words) +
         ") stands directly after it once";
}

// The note of verdict row `row`, which states no verdict, as the pages publish it: each unsteady
// row of a file it cites has its mark "(unsteady, cv X.X%)" directly after its time in ms as the
// AAD tables write it (time_ms_text), which the note gives exactly once as a number of its own;
// refused, naming the row, otherwise. Each mark put in goes to `marks` too.
std::expected<std::string, std::string> marked_note(const VerdictRow& row, const Hosts& hosts,
                                                    std::vector<std::string>& marks) {
  const std::string note = cell(row.note);
  std::map<std::size_t, std::string, std::greater<>> inserts;
  for (const std::string& path : row.basis == "files" ? row.files : std::vector<std::string>{}) {
    const ResultsEntry* entry = cited_entry(hosts, row.host, path);
    for (const auto& [name, cv] : entry == nullptr ? decltype(entry->cv){} : entry->cv) {
      const std::string words = unsteady_words(cv);
      if (words.empty()) {
        continue;
      }
      const std::string time = time_ms_text(entry->file, name);
      const std::vector<std::size_t> places = number_places(note, time);
      if (places.size() != 1) {
        return std::unexpected(time_not_once(row, name, path, time, places.size(), words));
      }
      inserts[places.front()] += " (" + words + ")";
      marks.push_back("(" + words + ")");
    }
  }
  std::string out = note;
  for (const auto& [at, mark] : inserts) {
    out.insert(at, mark);
  }
  return out;
}

// A quote of results/stated.csv that holds a number and is a piece of the words of a marked row of
// the sheet, of its target and host, carries that row's mark (own_mark): no quote copies a figure
// of those words without it. Refused otherwise, naming the quote.
std::expected<void, std::string> quotes_keep_marks(std::string_view stated_text,
                                                   const std::vector<UnsteadySentence>& sheet,
                                                   const Hosts& hosts) {
  const auto stated = parse_stated(stated_text);
  for (const StatedRow& r : stated ? *stated : std::vector<StatedRow>{}) {
    for (const std::string& quote : r.quotes) {
      for (const UnsteadySentence& s : sheet) {
        const bool piece = s.kind == "marked" && s.target == r.target && s.host == r.host &&
                           s.words.contains(quote) && !numbers_of(quote).empty();
        if (piece && !quote.contains(own_mark(hosts, s))) {
          return std::unexpected("results/stated.csv: the quote \"" + quote + "\" of " + r.target +
                                 " on " + r.host + " is a piece of the words \"" + s.words +
                                 "\" of " + std::string(kUnsteadySheet) + " without their mark " +
                                 own_mark(hosts, s));
        }
      }
    }
  }
  return {};
}

// Each verdict row that cites a file with an unsteady row -> the part of its note that names each
// such row with its cv, and what BENCHMARKS.md does with it. Every sheet row is held
// (hold_sheet_row), and a met or missed row's every such unsteady row has its sheet row; a quote
// of results/stated.csv keeps a marked row's mark (quotes_keep_marks). Refused otherwise.
std::expected<UnsteadyNotes, std::string> unsteady_notes(const DocsInputs& inputs,
                                                         const std::vector<VerdictRow>& rows,
                                                         const Hosts& hosts,
                                                         const std::vector<MeasuredLine>& lines) {
  const auto sheet = parse_unsteady_sentences(inputs.unsteady_sentences);
  if (!sheet) {
    return std::unexpected(sheet.error());
  }
  for (const UnsteadySentence& s : *sheet) {
    if (const auto held = hold_sheet_row(s, rows, hosts, lines); !held) {
      return std::unexpected(held.error());
    }
  }
  if (const auto kept = quotes_keep_marks(inputs.stated, *sheet, hosts); !kept) {
    return std::unexpected(kept.error());
  }
  UnsteadyNotes out;
  for (const VerdictRow& row : rows) {
    const auto part = row_unsteady_parts(row, hosts, *sheet);
    if (!part) {
      return std::unexpected(part.error());
    }
    if (part->empty()) {
      continue;
    }
    out.parts[&row] = "a file it cites has an unsteady row: " + *part;
    const auto host = hosts.find(row.host);
    if (host != hosts.end() && note_is_copied(row, host->second)) {
      auto note = marked_note(row, hosts, out.marks);
      if (!note) {
        return std::unexpected(note.error());
      }
      out.notes[&row] = std::move(*note);
    }
  }
  return out;
}

// The count of unsteady rows, said once on the page with what the mark is and is not.
std::string unsteady_paragraph(const Hosts& hosts) {
  std::size_t count = 0;
  std::size_t later = 0;  // of registered run 5's files, whose entry holds the line
  for (const auto& [label, host] : hosts) {
    for (const ResultsEntry& e : host.results) {
      const auto unsteady = static_cast<std::size_t>(std::ranges::count_if(
          e.cv, [](const auto& row) { return !unsteady_words(row.second).empty(); }));
      count += unsteady;
      later += is_corrected_simd(e.file) ? unsteady : 0;
    }
  }
  return "Unsteady rows: " + count_of(count, "timing row") +
         " of the results files on these pages " + (count == 1 ? "has" : "have") + " a cv of " +
         format("%g", kUnsteadyCv * 100.0) +
         "% or more, Google Benchmark's coefficient of variation of the row's real time over its "
         "repetitions, read from the file. Each is marked \"(unsteady, cv X.X%)\" after its name "
         "in its host's tables, beside every figure the pages derive from its times, and on every "
         "verdict row citing its file. The " +
         format("%g", kUnsteadyCv * 100.0) + "% line was set after " +
         (later == 0 ? std::string("these rows were seen")
                     : "the rows of the earlier runs were seen, " + std::to_string(count - later) +
                           " of these, and before registered run 5, whose entry holds it, measured "
                           "the other " +
                           std::to_string(later)) +
         ". The mark withdraws no row and changes no verdict.\n";
}

// The digits from `at` of `token`, `at` moved past them; how many there were.
std::size_t take_digits(std::string_view token, std::size_t& at) {
  const std::size_t from = at;
  while (at < token.size() && is_digit(token[at])) {
    ++at;
  }
  return at - from;
}

// The size of the sign `token` begins with ("-", "+" or "−"); 0 if none.
std::size_t sign_size(std::string_view token) {
  constexpr std::string_view kMinus = "−";
  if (token.starts_with(kMinus)) {
    return kMinus.size();
  }
  return token.starts_with('-') || token.starts_with('+') ? 1 : 0;
}

// Whether the rest of `token` from `at` is an exponent ("e+05") or none, then a unit of letters or
// '%' or none.
bool exponent_and_unit(std::string_view token, std::size_t at) {
  if (at + 1 < token.size() && (token[at] == 'e' || token[at] == 'E')) {
    std::size_t exponent = at + 1;
    exponent += token[exponent] == '+' || token[exponent] == '-' ? 1U : 0U;
    if (take_digits(token, exponent) > 0) {
      at = exponent;
    }
  }
  while (at < token.size() && (is_letter(token[at]) || token[at] == '%')) {
    ++at;
  }
  return at == token.size();
}

// Whether `token` is a number as a page writes it, whole: a sign or none ("-", "+" or "−"),
// digits (alone, or a first group of one to three and groups of three, ',' between), a decimal
// part or none, an exponent ("e+05") or none, then a unit of letters or '%' or none ("2.5x",
// "22.8%").
bool written_number(std::string_view token) {
  std::size_t at = sign_size(token);
  const std::size_t first = take_digits(token, at);
  if (first == 0 || (at < token.size() && token[at] == ',' && first > 3)) {
    return false;
  }
  while (at < token.size() && token[at] == ',') {
    ++at;
    if (take_digits(token, at) != 3) {
      return false;
    }
  }
  if (at < token.size() && token[at] == '.') {
    ++at;
    if (take_digits(token, at) == 0) {
      return false;
    }
  }
  return exponent_and_unit(token, at);
}

// A word that begins with a backtick, without its backticks and the stops around them: "`2.53`,"
// gives "2.53".
std::string_view code_span_text(std::string_view word) {
  constexpr std::string_view kAround = "`,;:.";
  word.remove_prefix(std::min(word.find_first_not_of(kAround), word.size()));
  while (!word.empty() && kAround.contains(word.back())) {
    word.remove_suffix(1);
  }
  return word;
}

// The figure a mark at `end` of `line` stands beside, whole as the page writes it: the nearest
// word before it, between spaces and without the brackets, quotes and stops around it, that holds
// a digit and is no name (a name begins with a letter or '_', as aad3-barrier-mt does, or with a
// backtick, as `aad3-barrier-mt` does, and holds no number written whole inside its backticks).
// Refused, with the words that end the reason, if that word is a number written whole in a code
// span ("`2.53`"), not a number written whole (written_number), or if there is none.
std::expected<std::string, std::string> figure_before(std::string_view line, std::size_t end) {
  constexpr std::string_view kBefore = "([\"'*";
  constexpr std::string_view kAfter = ",;:)]\"'*.";
  std::size_t stop = end;
  while (stop > 0) {
    const std::size_t space = line.find_last_of(' ', stop - 1);
    const std::size_t begin = space == std::string_view::npos ? 0 : space + 1;
    std::string_view word = line.substr(begin, stop - begin);
    stop = space == std::string_view::npos ? 0 : space;
    word.remove_prefix(std::min(word.find_first_not_of(kBefore), word.size()));
    while (!word.empty() && kAfter.contains(word.back())) {
      word.remove_suffix(1);
    }
    const bool code = !word.empty() && word.front() == '`';
    if (code && written_number(code_span_text(word))) {
      return std::unexpected("stands after the figure " + std::string(word) +
                             " in a code span, and the page writes its figures plain");
    }
    const bool name = !word.empty() && (is_letter(word.front()) || code || word.front() == '_');
    if (word.find_first_of("0123456789") == std::string_view::npos || name) {
      continue;
    }
    if (written_number(word)) {
      return std::string(word);
    }
    break;
  }
  return std::unexpected(std::string(
      R"(stands after no figure written whole, as "4,194,304", "1.13e+05", "-0.3" or "2.5x" are)"));
}

// Where the run of marks that holds the mark at `at` of `line` begins: stepping back over marks
// that follow one another with spaces between.
std::size_t run_start(std::string_view line, std::size_t at) {
  while (at > 0) {
    const std::size_t end = line.find_last_not_of(' ', at - 1);
    if (end == std::string_view::npos || line[end] != ')') {
      break;
    }
    const std::size_t open = line.rfind(kMarkOpen, end);
    if (open == std::string_view::npos || line.find(')', open) != end) {
      break;
    }
    at = open;
  }
  return at;
}

// Whether `word` (figure_before) is the figure `text` as a page writes it: the text alone, or with
// unit letters or '%' after it.
bool names_figure(std::string_view word, std::string_view text) {
  return !text.empty() && word.starts_with(text) &&
         std::ranges::all_of(word.substr(text.size()),
                             [](char c) { return is_letter(c) || c == '%'; });
}

// Whether a `cv` row's hold (cv_marks) holds the mark at `at` of `line`: the mark is its own, and
// the figure before the run of marks that holds it, with no other number between, is a figure of
// the cv row's own row.
bool cv_row_holds(std::string_view line, std::size_t at, const CvHold& held) {
  if (!line.substr(at).starts_with(held.mark)) {
    return false;
  }
  const auto figure = figure_before(line, run_start(line, at));
  return figure && std::ranges::any_of(held.figures, [&](const std::string& text) {
           return names_figure(*figure, text);
         });
}

// Whether the mark at `at` of line `number` of BENCHMARKS.md is held: it is a mark a `cv` row of
// results/benchmarks-figures.csv holds on that line after a figure of its own row (cv_marks:
// `cv_held`; cv_row_holds), or it stands inside the words of a marked row of
// results/unsteady-sentences.csv, on a Measured line of that row's target and host
// (hold_sheet_row holds the words' mark and cv), and it is that row's own mark, the cv its file
// gives the row (own_mark).
bool mark_held(std::string_view line, std::size_t number, std::size_t at,
               const std::vector<UnsteadySentence>& sheet,
               const std::vector<MeasuredLine>& measured,
               const std::multimap<std::size_t, CvHold>& cv_held, const Hosts& hosts) {
  const auto [first, last] = cv_held.equal_range(number);
  if (std::any_of(first, last,
                  [&](const auto& held) { return cv_row_holds(line, at, held.second); })) {
    return true;
  }
  return std::ranges::any_of(sheet, [&](const UnsteadySentence& s) {
    const bool on_its_line = std::ranges::any_of(measured, [&](const MeasuredLine& l) {
      return l.line == number && l.target == s.target &&
             std::ranges::find(l.hosts, s.host) != l.hosts.end();
    });
    if (s.kind != "marked" || !on_its_line) {
      return false;
    }
    const std::string own = own_mark(hosts, s);
    if (own.empty() || !line.substr(at).starts_with(own)) {
      return false;
    }
    for (std::size_t q = line.find(s.words); q != std::string_view::npos;
         q = line.find(s.words, q + 1)) {
      if (q <= at && at + kMarkOpen.size() <= q + s.words.size()) {
        return true;
      }
    }
    return false;
  });
}

// The holds paragraph's words on BENCHMARKS.md's marks "(unsteady, cv X.X%)": how many the page
// has, and each that no marked row of results/unsteady-sentences.csv holds (mark_held), by the
// figure it stands beside and where: under the target whose section or bar item holds its line,
// else in the section of the heading above it. A mark with no figure before it that
// figure_before can name whole is refused with its line.
std::expected<std::string, std::string> unread_marks(
    std::string_view benchmarks, std::string_view sheet_text,
    const std::vector<MeasuredLine>& measured, const std::multimap<std::size_t, CvHold>& cv_held,
    const Hosts& hosts) {
  const auto sheet = parse_unsteady_sentences(sheet_text);
  const std::vector<UnsteadySentence> rows = sheet ? *sheet : std::vector<UnsteadySentence>{};
  BenchmarksSections sections;
  std::string heading;
  std::size_t number = 0;
  std::size_t marks = 0;
  std::vector<std::string> unread;
  for (const std::string_view line : lines(benchmarks)) {
    ++number;
    sections.take(line);
    if (sections.level > 0) {
      heading = std::string(heading_text(line));
    }
    for (std::size_t at = line.find(kMarkOpen); at != std::string_view::npos;
         at = line.find(kMarkOpen, at + 1)) {
      ++marks;
      const auto figure = figure_before(line, at);
      if (!figure) {
        return std::unexpected("BENCHMARKS.md: line " + std::to_string(number) + ": the mark \"" +
                               std::string(line.substr(at, line.find(')', at) + 1 - at)) + "\" " +
                               figure.error());
      }
      if (mark_held(line, number, at, rows, measured, cv_held, hosts)) {
        continue;
      }
      unread.push_back("the " + *figure +
                       (sections.target.empty() ? " in the section \"" + heading + "\""
                                                : " under " + sections.target));
    }
  }
  const std::string form = "\"(unsteady, cv X.X%)\"";
  if (marks == 0) {
    return "BENCHMARKS.md has no mark " + form + ";";
  }
  if (unread.empty()) {
    return "each of BENCHMARKS.md's " + count_of(marks, "mark") + " " + form + " is read so;";
  }
  std::string out = "of BENCHMARKS.md's " + count_of(marks, "mark") + " " + form +
                    ", no check reads " + std::to_string(unread.size()) + ": ";
  for (std::size_t i = 0; i < unread.size(); ++i) {
    out += (i == 0 ? "" : ", ") + unread[i];
  }
  return out + ";";
}

std::string verdicts_table(const std::vector<VerdictRow>& rows,
                           const std::map<std::string, TargetLink, std::less<>>& links,
                           const Hosts& hosts, const Conditions& conditions, const Remeasure& notes,
                           const Builds& builds, const HostRuns& runs,
                           const UnsteadyNotes& unsteady) {
  std::string out =
      "| target | host | condition | verdict | runs | headline row | files | run conditions | "
      "note |\n|---|---|---|---|---|---|---|---|---|\n";
  for (const VerdictRow& row : rows) {
    const auto marks = notes.rows.find(&row);
    const SecondBuildWords second = second_build_words(row, builds);
    std::string note = marks == notes.rows.end() ? std::string() : marks->second;
    if (!second.note.empty()) {
      note += (note.empty() ? "" : "; ") + second.note;
    }
    append_part(note, run_words(runs, row, &RunRecords::why));
    if (!row.note.empty()) {
      const std::string_view published = text_of(unsteady.notes, row);
      note += (note.empty() ? "" : "; ") +
              (published.empty() ? cell(row.note) : std::string(published));
    }
    append_part(note, run_words(runs, row, &RunRecords::figures));
    append_part(note, run_words(runs, row, &RunRecords::apart));
    if (const auto marked = unsteady.parts.find(&row); marked != unsteady.parts.end()) {
      append_part(note, marked->second);
    }
    out += "| " + target_link(row.target, links) + " | " + row.host + " | " +
           (row.condition.empty() ? "-" : cell(row.condition)) + " | " + verdict_cell(row) + " | " +
           runs_cell(row) + " | " + (row.headline.empty() ? "-" : "`" + row.headline + "`") +
           " | " + second.files + " | " + run_conditions_cell(row, hosts, conditions) + " | " +
           (note.empty() ? "-" : note) + " |\n";
  }
  return out;
}

// The words of the marks the verdict rows carry, once each, by host; the commits those words
// name go to commits, in the order printed.
std::string verdict_notes(const Remeasure& notes, std::vector<std::string>& commits) {
  std::string out;
  for (const auto& [label, note] : notes.hosts) {
    std::set<std::string, std::less<>> used;
    for (const auto& [row, marks] : notes.rows) {
      for (const auto& [mark, words] : note.texts) {
        if (row->host == label && marks.contains(mark)) {
          used.insert(mark);
        }
      }
    }
    for (const std::string& mark : used) {
      out += "\n(";
      out += mark;
      out += ") on `";
      out += label;
      out += "`: ";
      out += note.texts.at(mark);
      out += '\n';
      commits.push_back(note.commits.at(mark));
    }
  }
  return out;
}

// scripts/commit_ids.csv, as far as the sentence under the notes reads it: cited id -> commit.
constexpr std::string_view kCommitIdsHeader = "cited_id,commit,tree";

std::expected<std::map<std::string, std::string, std::less<>>, std::string> parse_commit_ids(
    std::string_view text) {
  std::map<std::string, std::string, std::less<>> out;
  bool header = false;
  for (const std::string_view line : lines(text)) {
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (!header) {
      if (line != kCommitIdsHeader) {
        return std::unexpected("scripts/commit_ids.csv: the header is not " +
                               std::string(kCommitIdsHeader));
      }
      header = true;
      continue;
    }
    const std::vector<std::string_view> f = split(line, ',');
    if (f.size() != 3) {
      return std::unexpected("scripts/commit_ids.csv: a row has not 3 fields: " +
                             std::string(line));
    }
    out[std::string(f[0])] = std::string(f[1]);
  }
  return out;
}

// One kind's numbers in the pages, from the pieces of text that hold them.
InventoryRow tally(std::string kind, bool held, std::string by,
                   const std::vector<std::string>& pieces) {
  InventoryRow row{.kind = std::move(kind), .held = held, .by = std::move(by), .numbers = 0};
  for (const std::string& piece : pieces) {
    row.numbers += count_numbers(piece);
  }
  return row;
}

// How many times `needle` is in `text`.
std::size_t occurrences(std::string_view text, std::string_view needle) {
  std::size_t n = 0;
  for (std::size_t at = text.find(needle); !needle.empty() && at != std::string_view::npos;
       at = text.find(needle, at + needle.size())) {
    ++n;
  }
  return n;
}

// The numbers of each run's conditions in words, wherever the pages show them.
std::size_t condition_numbers(std::string_view text, const Conditions& conditions) {
  std::size_t n = 0;
  for (const RunConditions& run : conditions) {
    n += count_numbers(run.conditions) * occurrences(text, run.conditions);
  }
  return n;
}

// The numbers of the notes of rows that state no verdict where they stand under AAD workloads'
// headings in `text` (none_row_note).
std::size_t none_note_numbers(std::string_view text, const std::vector<VerdictRow>& rows,
                              const std::map<const VerdictRow*, std::string>& published) {
  std::set<std::string, std::less<>> seen;
  std::size_t n = 0;
  for (const VerdictRow& row : rows) {
    if (row.verdict != "none" || row.note.empty()) {
      continue;
    }
    // The note's own words, before the end that none_row_note gives it with or without marks.
    std::string line = none_row_note(row.host, row, {}, text_of(published, row));
    line.pop_back();
    if (seen.insert(line).second) {
      n += count_numbers(cell(row.note)) * occurrences(text, line);
    }
  }
  return n;
}

// Numbers the verdict counts repeat, in brackets, from results/verdicts.csv: the conditions of
// rows not judged, and the withdrawn and rerun figures of rows not counted.
struct Repeated {
  std::size_t conditions = 0;
  std::size_t runs = 0;
};

Repeated repeated_in_counts(const std::vector<VerdictRow>& rows,
                            const std::vector<std::string>& counts) {
  Repeated out;
  for (const std::string& text : counts) {
    for (const VerdictRow& row : rows) {
      if (is_judged(row)) {
        continue;
      }
      if (!is_waiting(row) && !is_counted(row)) {
        const std::string piece = uncounted_runs(row);
        const std::size_t shown = occurrences(text, piece);
        out.conditions += shown * count_numbers(row.condition);
        out.runs += shown * (count_numbers(piece) - count_numbers(row.condition));
      } else if (!row.condition.empty()) {
        out.conditions += occurrences(text, row.condition) * count_numbers(row.condition);
      }
    }
  }
  return out;
}

// Every number of the pages by kind. `computed` holds the pieces made from results and reference
// files alone, but for the runs' conditions in words, which are counted apart wherever they are.
// `copied` holds what is printed from registered run 5's summaries, counted apart: its lines stand
// in the pieces of `computed`.
std::vector<InventoryRow> inventory_of(const Docs& docs, const std::vector<std::string>& computed,
                                       const Copied& copied, const std::vector<std::string>& counts,
                                       const std::vector<VerdictRow>& rows,
                                       const Conditions& conditions,
                                       const std::map<const VerdictRow*, std::string>& published) {
  std::vector<std::string> judged;
  std::vector<std::string> other;
  std::vector<std::string> runs;
  std::vector<std::string> notes;
  for (const VerdictRow& row : rows) {
    (is_judged(row) ? judged : other).push_back(cell(row.condition));
    runs.push_back(runs_cell(row));
    notes.push_back(cell(row.note));
  }
  InventoryRow from_files = tally(
      "figures, verdicts, bars, counts, commits and times computed from results and reference "
      "files",
      true, "recomputed from the committed files by --check", computed);
  std::size_t in_computed = 0;
  std::size_t in_notes = 0;
  for (const std::string& piece : computed) {
    in_computed += condition_numbers(piece, conditions);
    in_notes += none_note_numbers(piece, rows, published);
  }
  InventoryRow from_summaries =
      tally("registered run 5's figures, copied from each host's summary", true,
            "copied as written from `records/simd-rerun-summary.txt`, which "
            "`scripts/simd_rerun_verdict.py --check` recomputes from the run's files "
            "under ctest; this tool recomputes none of them",
            copied.lines);
  from_files.numbers -=
      std::min(from_files.numbers, in_computed + in_notes + from_summaries.numbers);
  for (const std::string& figures : copied.figures) {
    from_summaries.numbers += count_numbers(figures);
  }
  std::vector<InventoryRow> out = {
      std::move(from_files),
      tally("verdict counts", true,
            "counted from results/verdicts.csv, whose rows are checked against BENCHMARKS.md",
            counts),
      tally("met or missed rows' conditions", true,
            "each word is a word of the row's quote of BENCHMARKS.md", judged),
      tally("other rows' conditions", false, "copied from results/verdicts.csv", other),
      tally("withdrawn and rerun figures", false,
            "copied from results/verdicts.csv; no committed file holds a withdrawn run", runs),
      tally("verdict rows' notes", false, "copied from results/verdicts.csv", notes),
      InventoryRow{.kind = "runs' conditions in words, wherever shown",
                   .held = false,
                   .by = "copied from results/run_conditions.csv; only its spans are checked",
                   .numbers = condition_numbers(docs.headline, conditions) +
                              condition_numbers(docs.results_md, conditions)}};
  // What the counts copy is counted with its kind: out[1] the counts, out[3] the other rows'
  // conditions, out[4] the withdrawn and rerun figures.
  const Repeated repeated = repeated_in_counts(rows, counts);
  out[1].numbers -= std::min(out[1].numbers, repeated.conditions + repeated.runs);
  out[3].numbers += repeated.conditions;
  out[4].numbers += repeated.runs;
  // And out[5] the notes, wherever they stand under a workload's heading.
  out[5].numbers += in_notes;
  out.push_back({.kind = "the README's count of faults",
                 .held = true,
                 .by = "counted from faults/manifest.json by kind and by system",
                 .numbers = count_numbers(docs.fault_count)});
  out.push_back(std::move(from_summaries));
  std::size_t counted = 0;
  for (const InventoryRow& row : out) {
    counted += row.numbers;
  }
  const std::size_t all = count_numbers(docs.headline) + count_numbers(docs.fault_count) +
                          count_numbers(docs.results_md);
  out.push_back({.kind = "the generator's own text (headings, sentences, links, this section)",
                 .held = true,
                 .by = "written by the code, compared by --check",
                 .numbers = all > counted ? all - counted : 0});
  return out;
}

// The numbers of BENCHMARKS.md's covered lines, a page by hand, by kind.
std::vector<InventoryRow> hand_inventory_of(const FigureCounts& figures) {
  return {{.kind = "BENCHMARKS.md's figures of registered run 5, read from results files",
           .held = true,
           .by = "each read as written by its row of results/benchmarks-figures.csv",
           .numbers = figures.read},
          {.kind = "BENCHMARKS.md's figures of registered run 5, given as literals",
           .held = false,
           .by = "results/benchmarks-figures.csv gives each one's reason; no file is read",
           .numbers = figures.literal}};
}

// RESULTS.md's last section: what --check holds and does not read, and the inventory of numbers.
std::string check_section(const Hosts& hosts, const std::vector<InventoryRow>& inventory,
                          const std::vector<InventoryRow>& hand, std::string_view unread) {
  std::size_t reportable = 0;
  std::size_t exported = 0;
  for (const auto& [label, host] : hosts) {
    for (const ResultsEntry& e : host.results) {
      if (e.file.required("reportable") == "yes") {
        ++reportable;
        exported += e.file.required("tree_state") == "exported" ? 1U : 0U;
      }
    }
  }
  std::string out =
      "## What the check holds\n\n"
      "`aadp_results_table --docs . --check` regenerates the README's headline block and this "
      "page from the committed files and fails on any difference. It holds: every figure of "
      "the headline and of each host's tables, computed from its results file; each headline "
      "verdict, from that figure and the bar its row states, the bar checked against the "
      "target's heading in BENCHMARKS.md; the oracle runs' counts, from their files; each "
      "verdict row against BENCHMARKS.md's \"Measured\" lines, by target, host and the words it "
      "quotes in `results/stated.csv`, none cut off before a size or a bar that \"by\", "
      "\"against\", \"over\", \"under\" or \"is\" goes on to give, "
      "and against the headline row it names; that each file, "
      "test and curated file a row names exists; that each run of `results/run_conditions.csv` "
      "spans the files it counts, those moved to a host's `replaced/` folder among them, and "
      "that each file of a `replaced/` folder lies in such a run; and "
      "each results file's stamp, re-read as the stamp wrote it. "
      "A \"Measured\" line of `BENCHMARKS.md` states a verdict by the words met, meets or "
      "meeting and missed, misses or missing. Only the line that begins the item is read; a "
      "line that continues it is not. The check refuses a line that carries \"unmet\" "
      "or \"short of\"; a line where fail, fails, failed or failing has \"the target\", \"its "
      "target\" or \"a target\" as its next words; and a line where a verdict word has "
      "\"not\" or \"never\" as the word before it or earlier in its clause (a clause ends at "
      "any of , ; : . ! ? ( ) and at an em dash, so a decimal point ends one too). These are "
      "whole words (\"unmetered\" is not \"unmet\", and \"un-met\" reads as \"un\" and then "
      "met), read in any letter case: a word is a run of the letters a to z, and anything "
      "else, such as a space, punctuation, a digit or a hyphen, may stand between two of them. "
      "The end of a clause or of a sentence between them does not part them either; it parts a "
      "verdict word only from a \"not\" or \"never\" further back, not from one that is the "
      "word before it. A line that holds the text \"not counted\", with one space between the "
      "two words, in any letter case and inside a longer word too (\"knot counted\" holds it), "
      "is read for none of these words; \"not-counted\", or two spaces between, is not that "
      "text. Any other wording of a target's outcome is not recognised, "
      "so a \"Measured\" line states its verdict with met or missed. "
      "It holds the note on the rows of a binary measured again (`results/remeasure-notes.csv`): "
      "a mark on every printed row of that binary's results files at the commit that "
      "`scripts/measured_sources.csv` gives its source and on every verdict row that cites one, "
      "and on no other row; each mark's words once under its table, their figures read from the "
      "committed summary or compiler record the note's row names; the counts' line of the "
      "targets being measured again; and, for a source measured again, a note for it, a mark on "
      "every row of that binary on each host that waits, whose files of the binary are all of "
      "the measured commit, and, on each host that does not, a file "
      "of the new commit, every file of the binary among its results of that commit, and "
      "those of the earlier commit in its `replaced/` folder, which holds nothing else, with the "
      "sentence that says so, from that host's replaced row; once the source is timed again, "
      "every file of the binary among the results of a host with its replaced row is of the "
      "commit the source is pinned to. A file is that binary's when its header has the "
      "three keys "
      "`simd_lane_widths_timed`, `simd_lane_ceiling` and `simd_check`, which "
      "`bench/simd_bench.cpp` writes; no check holds that no other program writes them. "
      "Each folder of a host is counted, and a count smaller than the number of its files that "
      "the pages read is refused; its sentence names each file of it that the pages "
      "read, with what reads it, generated from what the tool reads to make them and from the "
      "rows of `results/writeup-figures.csv` and `results/benchmarks-figures.csv` that name a "
      "file, counted by the page each row is seen on. The sentence counts what the tool reads: a "
      "figure that another page quotes from a file of such a folder by hand, as "
      "`docs/REGISTERED-RUNS.md` quotes outcomes of the registered runs, is not counted, nor is "
      "a typed figure of `WRITEUP.md` that `scripts/check_writeup_figures.py` works out again "
      "from such a file. "
      "It holds a host's summary of registered run 5 (`records/simd-rerun-summary.txt`), "
      "required once the host has files of the corrected SIMD bench: "
      "that it is of that host, names its binary's hash and is of the commit of the host's files "
      "of the corrected SIMD bench, with its step record of that binary beside it; that each "
      "step record is of its host, of that commit and of the commit "
      "`scripts/measured_sources.csv` pins `bench/simd_bench.cpp` to, and names its binary's "
      "hash; that a host has one record of the whole run, and that the record of a later "
      "window, which says it is one, started after the window before it ended, is of the same two "
      "binaries, and names only "
      "steps the first gives as withdrawn and no earlier record as ran, and at most one control, "
      "which the first gives as ran, on `linux-zen1` the one the registration names; that each "
      "step of such a host's windows lies between its window's start and end, and that on "
      "`linux-zen1` a later window's record gives the kernel, the libc6 version and the microcode "
      "revision at both; each step "
      "record's withdrawn steps, printed "
      "with the record's reasons and whether a later record gives each as ran; that no step has a "
      "file whose latest record withdrew it, and that a step a later window ran has the file its "
      "record names, stamped within the step; that the file of a later window's control is not "
      "among the host's results and that no figures table reads it; each line of the summary's "
      "table of the windows (`rerun_windows`), one for each step taken from a later record and for "
      "each later record's control, printed beside the row it names, or under the step records "
      "where the page has no such row; that a judged row's figures and SIMD-1's ratios that read "
      "steps of different windows say so in the summary as the step records do, printed beside "
      "them with both dates, as on any verdict row whose files are of different windows, in its "
      "cell of WRITEUP.md's missed targets, and on each line of BENCHMARKS.md that states its "
      "verdict; that a line of BENCHMARKS.md, or a line by hand of WRITEUP.md, README.md and the "
      "missed targets' two tables, says so too when it names files of that run of different "
      "windows, or when its rows of `results/benchmarks-figures.csv` or "
      "`results/writeup-figures.csv` read such files or a line of the summary that says it reads "
      "them; and, for "
      "each target the "
      "summary judges on that host, the one row of the condition it judges (RNG-4's \"47 "
      "scalar\", RNG-1's row with no condition), with the summary's word, citing the run's "
      "`-novec` file and, when that step ran, its `-plain` file, or, where the summary does not "
      "judge, with neither met nor missed and the page's why beside it alone; no split or marked "
      "row of the target there, and no other met or missed row but RNG-4's stretch, whose "
      "condition begins \"stretch\" and whose files of the run are the widest lanes' file of "
      "the inverse normal alone, judged as before, the widest being the lane ceiling the run's "
      "files give; that file is there, or the step record names its step withdrawn, and then "
      "the stretch row has neither met nor missed and the page gives the step and the record's "
      "reason beside it. "
      "A verdict row citing a file of registered run 5 holds no number in its note and nothing "
      "in its withdrawn and rerun cells, and on a host with its summary the row of the condition "
      "the summary judges holds no number in its note whether or not it cites one; the figures "
      "beside the summary's judged rows and beside SIMD-1's row are printed from the summary, "
      "each ratio it does not judge with its mark and reason, but a pricing workload's ratio "
      "over the scalar with the vectorisers off where the page does not publish the second "
      "build's rows: there the ratio over the first build's scalar stands alone with the "
      "page's why, and the "
      "summary does not give that ratio as a number, nor, where the page publishes those "
      "rows, leave it unjudged for the record of the second build's pricer unit; and a "
      "judged row's with its "
      "loops' lines of the compiler's record as the summary copies them, beside a link to "
      "that record, which the summary names and which is in the host's `records/` and of its "
      "binary. "
      "Where a judged row's plain step was withdrawn, the row gives the step record's reason "
      "and \"not judged\", says that no time of the plain build was measured on the host, and "
      "gives plain's loop line from the compiler's record of the plain build, which is made "
      "whether or not the step ran; a summary whose copy of that record holds no line for that "
      "loop is refused. "
      "Every row of the run's first build named by a scalar form stands with its loop's line of "
      "the compiler's record, and every scalar pricing row of that build with the pricer's lines "
      "of it; a summary that names a record and holds no such line is refused. A row whose code "
      "did not "
      "change and whose time or cycles fell outside the band registered for it says by how much, "
      "after its name in its host's table and beside each figure of a verdict row that is read "
      "from it; and a line of BENCHMARKS.md, or a line by hand, whose row of a figures table reads "
      "such a figure gives the same difference, above or below, read from the summary, and the "
      "band. A met or missed row on a file of the run is on the side that the summary's table of "
      "the margins (`rerun_margins`) gives, in which the figure and its bar are in one unit, and "
      "its quotes in `results/stated.csv` hold the figure, the bar and how many times. "
      "It holds each unsteady row's mark, its cv read from its file: after the row's name in "
      "its host's tables, beside every figure the pages derive from its times, and on every "
      "verdict row citing its file, and, where a row that states no verdict has its note "
      "copied under a workload's heading, after that row's note and directly after the row's "
      "time in milliseconds inside the note, in the copy and in the verdicts table, a note that "
      "does not give that time exactly once as a number of its own being refused; and a host's "
      "summary of "
      "registered run 5 says unsteady of "
      "exactly the rows of the run's files that the tool reads as unsteady. Each unsteady row "
      "of a file a met or missed row cites has its row in `results/unsteady-sentences.csv`: "
      "the words of a \"Measured\" line of that target and host in BENCHMARKS.md that carry "
      "its mark with that cv and no other whole mark, or why no such line gives a figure of it, "
      "printed beside the verdict row; a quote of `results/stated.csv` that holds a number and "
      "is a piece of such marked words carries their mark. Each mark \"(unsteady, cv X.X%)\" of "
      "BENCHMARKS.md "
      "stands after a figure written whole (its sign, thousands commas, decimals, exponent and "
      "unit letters as the page writes them), skipping words that begin with a letter or "
      "\"_\" and words that begin with a backtick, but for a figure written whole in a code "
      "span, after which a mark is refused: the pages write their figures plain. "
      "In BENCHMARKS.md, in the section of a target whose figures on a host are registered run "
      "5's (a row of the target there cites a file of the run, or the target is RNG-4 or RNG-1 "
      "and the host has its summary), from the target's `###` heading to the next `#`, `##` "
      "or `###` heading (a heading is a line that begins with one to six `#` and then a space, "
      "a tab or its end), each line that names the host, in backticks or not, beside \"/\" or "
      "any other mark, is read, not read or refused. A list item (\"- \", \"* \", \"+ \" or "
      "\"N. \", at any depth) of one line naming the host in backticks of its own is read: it "
      "has every number in a row of "
      "`results/benchmarks-figures.csv`, read as written from the file or summary it names, or "
      "a literal with its reason, counted below as held by none. A `cv` row reads a row's cv, in "
      "percent, from its file. A row of that table, of `results/writeup-figures.csv` or of "
      "`results/remeasure-notes.csv` that names a file under a `replaced/` folder is refused: no "
      "figure or note is read from a file there. "
      "A figure that a `ratio` or `time_ms` row of that table or of "
      "`results/writeup-figures.csv` (WRITEUP.md, its missed table and README.md's lines by "
      "hand) reads from the times of an unsteady row carries the row's mark after it, in its "
      "own table cell, with no other number between, at each place its line gives it as a "
      "number of its own; on the lines `results/writeup-figures.csv` covers, a mark that no "
      "such row asks for there, as one of its row's marks, is refused. "
      "A paragraph line (in the first "
      "column, beginning with a letter, a backtick or \"[\", under a blank line, a heading or "
      "another paragraph line) or a table row (\"|\" in the first column, under a blank line, a "
      "heading, a paragraph line or another table row) is not read. Every other line naming the "
      "host there is refused: a line under a list item, indented or not, a line in a code fence "
      "(from a run of three or more backticks or tildes indented at most three spaces to a run "
      "of the same character at least as long, indented at most three spaces, with nothing "
      "after it) or a quote, a heading, an item with another marker. A list item of such a "
      "section that writes that host's label outside backticks is refused, a host being "
      "named in backticks of its own or in a path under the host's `results/` folder, and so "
      "is one with an odd number of backticks. "
      "It holds the README's count of the faults, read from `faults/manifest.json` by kind and "
      "by the system a fault is marked for, and each fault-injection report's counts, from its "
      "lines, the faults for another system counted apart from those run. "
      "It does not read: the README's sentences by hand on the faults after their count, on how "
      "a fault is run and on the full runs and what they caught; "
      "a figure of an unsteady row in BENCHMARKS.md anywhere but in the words "
      "`results/unsteady-sentences.csv` lists as marked, which it reads on a Measured line of "
      "their target and host with the row's mark and cv, a mark there read only if it is the "
      "row's own, and on a line "
      "`results/benchmarks-figures.csv` covers, where a `ratio` or `time_ms` row reading the "
      "row's times holds the figure's mark and a `cv` row of the line holds a mark whose cv it "
      "reads where the mark follows, with no other number between, a figure that another row "
      "of the table reads from that row; " +
      std::string(unread) +
      " nor the reason that table gives where no line reads the row, which it prints and does "
      "not judge; "
      "the copies by hand of the note's figures in BENCHMARKS.md, "
      "`docs/REGISTERED-RUNS.md` and `docs/NOTES.md`; what a page by hand says of rows of "
      "different windows of one run but where that is held above, one paragraph or list item at a "
      "time: a comparison whose two sides stand in two of them, a sentence with neither a file's "
      "name, a row of those tables nor a verdict quoted in `results/stated.csv`, and a figure that "
      "a `literal` row gives, which names no file and so no window; "
      "the conditions in words of "
      "`results/run_conditions.csv`; the words of `results/folders.csv` on what each folder "
      "holds; the reason a step record gives for a withdrawn step, printed as recorded; the "
      "figures and verdicts of a host's summary of registered run 5, which it takes as written "
      "(`scripts/simd_rerun_verdict.py --check` recomputes them from the run's files under "
      "ctest), and the summary's reason for not judging the ratio over the second build's "
      "rows where the page gives its own why; the "
      "words of a note on a row citing a file of registered run 5; the notes, "
      "and the withdrawn and rerun figures, of `results/verdicts.csv`; BENCHMARKS.md beyond its "
      "headings, the words the rows quote and the lines `results/benchmarks-figures.csv` covers, "
      "so neither a line of a covered section that names no host, nor a paragraph line or a "
      "table row there that names one, nor any text outside those sections; "
      "a heading written by underlining its text with `=` or `-`, whose text is read as a "
      "paragraph line, ending no section; the destination of "
      "a link in those sections, from \"](\" to the next \")\", which is not read for numbers "
      "and, holding no space, not for a host's name, where the link is outside every code span "
      "and its \"[\" is not escaped; the reason a `literal` "
      "row of that table gives, which it does not judge (a "
      "literal is a figure that no file holds); whether the file a read row of that table names "
      "is the file its sentence is about (the row is held to the file it names); a figure of "
      "registered run 5 written in words, since the check counts numbers in digits; a figure of "
      "the run in the note of a row that cites no file of the run, but for the row a summary "
      "judges on a host with its summary; "
      "what a test row's tests assert, or whether they "
      "pass, which ctest checks; a curated file's figures against the run they came from; and "
      "whether an exported tree's contents are those of the commit it names. Of the " +
      std::to_string(reportable) + " reportable results files, " + std::to_string(exported) +
      " were run from an exported tree (`tree_state: exported`), whose commit the stamp takes "
      "from the tree's `COMMIT` file.\n\n"
      "Every number on the two generated pages, by kind (`aadp_results_table --docs . "
      "--inventory` prints the same):\n\n";
  std::size_t held = 0;
  std::size_t unheld = 0;
  const auto table = [&out](const std::vector<InventoryRow>& rows, std::size_t& yes,
                            std::size_t& no) {
    out += "| numbers | kind | held by a check | how |\n|---|---|---|---|\n";
    for (const InventoryRow& row : rows) {
      (row.held ? yes : no) += row.numbers;
      out += "| " + std::to_string(row.numbers) + " | " + row.kind + " | " +
             (row.held ? "yes" : "no") + " | " + row.by + " |\n";
    }
  };
  table(inventory, held, unheld);
  out += "\nHeld by a check: " + std::to_string(held) +
         "; held by none: " + std::to_string(unheld) +
         ".\n\nThe numbers of a page by hand, BENCHMARKS.md, on the lines "
         "`results/benchmarks-figures.csv` covers, are on neither generated page and are counted "
         "apart:\n\n";
  std::size_t read = 0;
  std::size_t literal = 0;
  table(hand, read, literal);
  return out + "\nOn BENCHMARKS.md's covered lines, read from a file: " + std::to_string(read) +
         "; given as literals, held by none: " + std::to_string(literal) + ".\n";
}

std::expected<Runs, std::string> read_runs(const HeadlineSpec& spec, const DocsInputs& inputs) {
  Runs runs;
  for (const HeadlineRow& row : spec.measured_runs) {
    const auto text = inputs.measured_runs.find(row.source);
    if (text == inputs.measured_runs.end()) {
      return std::unexpected(row.source + ": not read");
    }
    auto run = parse_measured_run(text->second);
    if (!run) {
      return std::unexpected(row.source + ": " + run.error());
    }
    if (!run->host.empty() && run->host != row.host) {
      return std::unexpected(row.source + " names host " + run->host + ", not " + row.host);
    }
    runs.emplace(row.source, std::move(*run));
  }
  return runs;
}

struct FolderRow {
  std::string folder;
  std::string what;
  std::string explained;
};

// results/folders.csv: "folder,what,explained", '#' comments, one row per folder name.
// One row's fields: a folder's plain name, a what with no '|', and a page docs/<name>.md.
std::expected<void, std::string> check_folder_row(const FolderRow& row) {
  if (!is_plain_name(row.folder) || row.folder.contains('.')) {
    return std::unexpected(row.folder + " is not a folder's name");
  }
  if (row.what.empty() || row.explained.empty()) {
    return std::unexpected("a folder needs a what and a page");
  }
  if (row.what.contains('|')) {
    return std::unexpected("the what holds a '|'");
  }
  const std::string_view page =
      std::string_view(row.explained)
          .substr(std::min(row.explained.size(), std::string_view("docs/").size()));
  const bool page_name = !page.empty() && std::ranges::all_of(page, [](char c) {
    return is_alnum(c) || c == '-' || c == '_' || c == '.';
  });
  if (!row.explained.starts_with("docs/") || !row.explained.ends_with(".md") || !page_name ||
      row.explained.contains("..")) {
    return std::unexpected(row.explained + " is not docs/<name>.md");
  }
  return {};
}

std::expected<std::vector<FolderRow>, std::string> parse_folders(std::string_view text) {
  std::vector<FolderRow> rows;
  bool header = false;
  std::size_t number = 0;
  for (const std::string_view line : lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string at = "results/folders.csv: line " + std::to_string(number) + ": ";
    if (!header) {
      if (line != "folder,what,explained") {
        return std::unexpected(
            std::string("results/folders.csv: the header is not folder,what,explained"));
      }
      header = true;
      continue;
    }
    const std::size_t first = line.find(',');
    const std::size_t last = line.rfind(',');
    if (first == std::string_view::npos || first == last) {
      return std::unexpected(at + "a row is folder,what,explained");
    }
    FolderRow row{.folder = std::string(line.substr(0, first)),
                  .what = std::string(line.substr(first + 1, last - first - 1)),
                  .explained = std::string(line.substr(last + 1))};
    if (auto checked = check_folder_row(row); !checked) {
      return std::unexpected(at + checked.error());
    }
    if (std::ranges::find(rows, row.folder, &FolderRow::folder) != rows.end()) {
      return std::unexpected(at + "a second row for " + row.folder);
    }
    if (row.folder == kReplacedFolder) {
      return std::unexpected(at +
                             "replaced/ is a host's by its replaced row of "
                             "results/remeasure-notes.csv, and its sentence is generated");
    }
    rows.push_back(std::move(row));
  }
  if (!header) {
    return std::unexpected(
        std::string("results/folders.csv: the header is not folder,what,explained"));
  }
  return rows;
}

// Each folder under a host goes to its host with its row's words; a folder with no row is refused.
std::expected<void, std::string> add_folders(const DocsInputs& inputs, Hosts& hosts) {
  const auto rows = parse_folders(inputs.folders_table);
  if (!rows) {
    return std::unexpected(rows.error());
  }
  for (const DocsFolder& folder : inputs.folders) {
    if (folder.name == kReplacedFolder) {
      hosts[folder.host_dir].replaced_folder = true;  // described by its host's replaced row
      continue;
    }
    const auto row = std::ranges::find(*rows, folder.name, &FolderRow::folder);
    if (row == rows->end()) {
      return std::unexpected("results/" + folder.host_dir + "/" + folder.name +
                             "/ is a folder that results/folders.csv does not describe");
    }
    hosts[folder.host_dir].folders.push_back({.name = folder.name,
                                              .files = folder.files,
                                              .what = row->what,
                                              .explained = row->explained});
  }
  return {};
}

std::expected<Hosts, std::string> read_hosts(const DocsInputs& inputs) {
  Hosts hosts;
  for (const DocsFile& file : inputs.files) {
    if (auto added = add_file(file, hosts); !added) {
      return std::unexpected(added.error());
    }
  }
  for (const DocsFile& file : inputs.replaced) {
    if (auto added = add_file(file, hosts, true); !added) {
      return std::unexpected(added.error());
    }
  }
  if (auto folders = add_folders(inputs, hosts); !folders) {
    return std::unexpected(folders.error());
  }
  for (auto& [label, host] : hosts) {
    std::ranges::sort(host.results, {}, &ResultsEntry::name);
    std::ranges::sort(host.faults, {}, &FaultEntry::name);
  }
  return hosts;
}

}  // namespace

namespace {

// Adds `reads` to `out`, a file's readers joined by ", and ".
void add_reads(FileReads& out, const FileReads& reads) {
  for (const auto& [path, words] : reads) {
    auto [at, added] = out.try_emplace(path, words);
    if (!added) {
      at->second += ", and " + words;
    }
  }
}

// Each file that a row of results/writeup-figures.csv or results/benchmarks-figures.csv reads
// (figure_reads, the rows their checks read), with "<n> figures of <page>" for each page the rows
// are seen on.
std::expected<FileReads, std::string> figure_files_read(const DocsInputs& inputs) {
  FileReads out;
  for (const auto& [csv, path] : {std::pair{&inputs.writeup_figures, kWriteupFigures},
                                  std::pair{&inputs.benchmarks_figures, kBenchmarksFigures}}) {
    const auto reads = csv->has_value() ? figure_reads(**csv, path)
                                        : std::expected<FigureReads, std::string>(FigureReads{});
    if (!reads) {
      return std::unexpected(reads.error());
    }
    for (const auto& [file, pages] : *reads) {
      for (const auto& [page, rows] : pages) {
        add_reads(out, {{file, std::to_string(rows) + (rows == 1 ? " figure of " : " figures of ") +
                                   link(page)}});
      }
    }
  }
  return out;
}

// Every committed file under a host's folders that the pages take words or figures from: the
// note's files, the run's records and the files the figures tables' rows read, each with what
// reads it.
FileReads files_read(const Remeasure& notes, const Builds& builds, const HostRuns& runs,
                     const FileReads& figures) {
  FileReads out;
  for (const auto& [label, note] : notes.hosts) {
    add_reads(out, note.reads);
  }
  for (const auto& [label, built] : builds) {
    add_reads(out, built.reads);
  }
  for (const auto& [label, run] : runs) {
    add_reads(out, run.reads);
  }
  add_reads(out, figures);
  return out;
}

// Each host's section of RESULTS.md, with its registered files' links and its rows' marks; a
// section that speaks of prediction is refused.
std::expected<std::vector<std::string>, std::string> host_sections(
    const Hosts& hosts, const Conditions& conditions, const std::vector<VerdictRow>& verdicts,
    const RegisteredFiles& registered, const Remeasure& notes, const Builds& builds,
    const HostRuns& runs, const UnsteadyNotes& unsteady, const FileReads& figures) {
  std::vector<std::string> out;
  const FileReads reads = files_read(notes, builds, runs, figures);
  for (const auto& [label, host] : hosts) {
    const auto files = registered.find(label);
    const auto marks = notes.hosts.find(label);
    const auto built = builds.find(label);
    const auto run = runs.find(label);
    auto section = host_section(label, host, conditions, verdicts,
                                files == registered.end() ? FileLinks{} : files->second,
                                marks == notes.hosts.end() ? HostNote{} : marks->second,
                                built == builds.end() ? HostBuilds{} : built->second, reads,
                                run == runs.end() ? RunRecords{} : run->second, unsteady);
    if (!section) {
      return std::unexpected(section.error());
    }
    if (auto plain = says_no_prediction(label, *section); !plain) {
      return std::unexpected(plain.error());
    }
    out.push_back(std::move(*section));
  }
  return out;
}

}  // namespace

std::vector<std::string> remeasure_note_reads(std::string_view notes) { return paths_read(notes); }

std::expected<std::string, std::string> cited_commits_sentence(
    const std::vector<std::string>& commits, std::string_view commit_ids) {
  const auto ids = parse_commit_ids(commit_ids);
  if (!ids) {
    return std::unexpected(ids.error());
  }
  std::vector<std::string> cited;
  std::vector<std::string> pairs;
  std::string first;
  for (const std::string& commit : commits) {
    const auto row = ids->find(commit);
    const std::string named = "`" + short_commit(commit) + "`";
    if (row == ids->end() || std::ranges::find(cited, named) != cited.end()) {
      continue;
    }
    const std::string ours = "`" + short_commit(row->second) + "`";
    first = first.empty() ? ours : first;
    cited.push_back(named);
    pairs.push_back(ours);
    pairs.back().append(" for ").append(named);
  }
  if (cited.empty()) {
    return std::string();
  }
  const bool one = cited.size() == 1;
  return std::string(one ? "The commit " : "The commits ") + joined(cited) + " in these notes " +
         (one ? "is the one" : "are the ones") +
         " the results files carry, of this repository's history before I rewrote it (the "
         "rewritten history was published on 2026-12-05); "
         "[`scripts/commit_ids.csv`](scripts/commit_ids.csv) gives " +
         (one ? "the commit of this history with the same tree, " + first
              : "the commits of this history with the same trees: " + joined(pairs)) +
         ".";
}

namespace {

// The words of the marks the verdict rows carry, then, when the commits those words name have
// rows of scripts/commit_ids.csv (its text in commit_ids), the sentence that names them.
std::expected<std::string, std::string> notes_and_commits(const Remeasure& notes,
                                                          std::string_view commit_ids) {
  std::vector<std::string> noted_commits;
  std::string table_notes = verdict_notes(notes, noted_commits);
  const auto cited = cited_commits_sentence(noted_commits, commit_ids);
  if (!cited) {
    return std::unexpected(cited.error());
  }
  table_notes += cited->empty() ? "" : "\n" + *cited + "\n";
  return table_notes;
}

// The notes on rows of a binary measured again (remeasure_notes), and then each replaced file in
// a run (check_replaced_in_runs): a replaced folder's own refusals come first.
std::expected<Remeasure, std::string> remeasure_covered(const DocsInputs& inputs,
                                                        const Hosts& hosts,
                                                        const std::vector<VerdictRow>& verdicts,
                                                        const Conditions& conditions) {
  auto remeasured = remeasure_notes(inputs, hosts, verdicts);
  if (!remeasured) {
    return remeasured;
  }
  if (auto covered = check_replaced_in_runs(conditions, hosts); !covered) {
    return std::unexpected(covered.error());
  }
  return remeasured;
}

}  // namespace

std::expected<Docs, std::string> render_docs(const DocsInputs& inputs) {
  auto spec = parse_headline_spec(inputs.spec);
  if (!spec) {
    return std::unexpected(spec.error());
  }
  const auto read = read_runs(*spec, inputs);
  if (!read) {
    return std::unexpected(read.error());
  }
  const Runs& runs = *read;
  const auto loaded = read_hosts(inputs);
  if (!loaded) {
    return std::unexpected(loaded.error());
  }
  const Hosts& hosts = *loaded;
  const auto conditions = parse_run_conditions(inputs.run_conditions);
  if (!conditions) {
    return std::unexpected(conditions.error());
  }
  if (auto checked = check_run_conditions(*conditions, hosts); !checked) {
    return std::unexpected(checked.error());
  }
  std::vector<Evaluated> cells;
  for (const HeadlineRow& row : spec->rows) {
    auto evaluated = evaluate(row, hosts, runs, inputs.benchmarks);
    if (!evaluated) {
      return std::unexpected("headline " + row.id + " on " + row.host + ": " + evaluated.error());
    }
    cells.push_back(std::move(*evaluated));
  }
  const auto verdicts = parse_verdicts(inputs.verdicts);
  if (!verdicts) {
    return std::unexpected(verdicts.error());
  }
  const auto stated = parse_stated(inputs.stated);
  if (!stated) {
    return std::unexpected(stated.error());
  }
  const std::vector<MeasuredLine> lines = measured_lines(inputs.benchmarks);
  const auto links = target_links(lines);
  if (!links) {
    return std::unexpected(links.error());
  }
  const auto retired = parse_retired_names(inputs.retired_names);
  if (!retired) {
    return std::unexpected(retired.error());
  }
  const auto registered = registered_files(inputs, hosts);
  if (!registered) {
    return std::unexpected(registered.error());
  }
  for (const auto& checked :
       {check_against_benchmarks(*verdicts, lines), check_cited_files(*verdicts, hosts, inputs),
        check_cites_latest(*verdicts, lines, hosts, *retired),
        check_against_headline(*verdicts, spec->rows, cells),
        check_stated(*verdicts, *stated, lines)}) {
    if (!checked) {
      return std::unexpected(checked.error());
    }
  }
  const auto remeasured = remeasure_covered(inputs, hosts, *verdicts, *conditions);
  if (!remeasured) {
    return std::unexpected(remeasured.error());
  }
  const auto builds = two_builds(inputs, hosts, *verdicts);
  if (!builds) {
    return std::unexpected(builds.error());
  }
  const auto recorded = run_records(inputs, hosts, *verdicts, *stated, *builds);
  const RunWindowReads windows = window_reads(hosts, *verdicts, recorded.value_or(HostRuns{}));
  const auto figures = recorded.and_then([&](const HostRuns&) {
    return check_benchmarks_run(inputs, *verdicts, hosts, windows, *stated, lines);
  });
  const auto unsteady = figures.and_then(
      [&](const auto&) { return unsteady_notes(inputs, *verdicts, hosts, lines); });
  // A mark no check reads is named in the check section; a mark beside no figure written whole is
  // refused.
  const auto unread = unsteady.and_then([&](const auto&) {
    return unread_marks(
        inputs.benchmarks, inputs.unsteady_sentences, lines,
        cv_marks(inputs.benchmarks_figures.value_or(""), "BENCHMARKS.md", inputs.figure_files),
        hosts);
  });
  const auto table_notes = unread.and_then(
      [&](const auto&) { return notes_and_commits(*remeasured, inputs.commit_ids); });
  if (!table_notes) {
    return std::unexpected(table_notes.error());
  }
  const std::string note = hosts_note(spec->rows, cells, hosts, *conditions);
  const std::string readme_counts = count_line(*verdicts, *links, hosts, *remeasured);
  const std::string page_counts = verdict_counts(*verdicts, *links, hosts, *remeasured, true);
  const std::string readme_table = first_screen(spec->rows, cells);
  const std::string page_table = headline_table(cells, true);
  const std::string oracle_runs = measured_runs_section(*spec, runs, hosts);
  const std::string unsteady_count = unsteady_paragraph(hosts);
  const std::string table = verdicts_table(*verdicts, *links, hosts, *conditions, *remeasured,
                                           *builds, *recorded, *unsteady);
  if (auto marked = check_marks("the verdicts table", table, remeasured->rows.size(), {});
      !marked) {
    return std::unexpected(marked.error());
  }
  auto fault_count = fault_count_sentence(inputs.faults_manifest);
  if (!fault_count) {
    return std::unexpected(fault_count.error());
  }
  Docs docs{.headline = readme_table + "\n" + readme_counts,
            .fault_count = std::move(*fault_count),
            .results_md = std::string(kResultsIntro) + page_table + "\n" + note +
                          "\n## Verdicts\n\n" + page_counts + "\n" + unsteady_count + "\n" + table +
                          *table_notes + "\n" + oracle_runs,
            .inventory = {},
            .hand_inventory = hand_inventory_of(*figures),
            .counts = readme_counts,
            .figures = headline_figures(spec->rows, cells),
            .windows = windows};
  std::vector<std::string> computed = {readme_table, page_table,   note,
                                       oracle_runs,  *table_notes, unsteady_count};
  std::ranges::transform(unsteady->parts, std::back_inserter(computed),
                         [](const auto& row) { return row.second; });
  // The marks the verdicts table puts in the notes of rows that state no verdict.
  std::ranges::copy(unsteady->marks, std::back_inserter(computed));
  const Copied copied = run_figures(*recorded);
  const auto sections = figure_files_read(inputs).and_then([&](const FileReads& by_figures) {
    return check_controls_unread(*recorded, by_figures).and_then([&] {
      return host_sections(hosts, *conditions, *verdicts, *registered, *remeasured, *builds,
                           *recorded, *unsteady, by_figures);
    });
  });
  if (!sections) {
    return std::unexpected(sections.error());
  }
  for (const std::string& section : *sections) {
    docs.results_md += section;
    computed.push_back(section);
  }
  // The last section counts the pages it ends, itself included: its own count of numbers does
  // not change with the values it shows, so a second pass gives the counts it holds.
  const std::vector<std::string> counts = {readme_counts, page_counts};
  Docs whole = docs;
  for (int pass = 0; pass < 2; ++pass) {
    whole.results_md = docs.results_md + "\n" +
                       check_section(hosts, whole.inventory, whole.hand_inventory, *unread);
    whole.inventory =
        inventory_of(whole, computed, copied, counts, *verdicts, *conditions, unsteady->notes);
  }
  whole.results_md =
      docs.results_md + "\n" + check_section(hosts, whole.inventory, whole.hand_inventory, *unread);
  if (auto screen = check_first_screen(whole.headline); !screen) {
    return std::unexpected(screen.error());
  }
  return whole;
}

}  // namespace aadp::results
