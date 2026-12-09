#include "results/aad_table.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "results/json_lite.hpp"
#include "results/results_file.hpp"
#include "results/table.hpp"

namespace aadp::results {
namespace {

constexpr std::array<std::string_view, 13> kVariantOrder = {
    "price",        "price-lanes",  "tape",       "tape-lanes", "tape-skip", "tape-record", "hand",
    "bump-central", "bump-forward", "cond-price", "cond-tape",  "for-spot",  "for-spot-vol"};
constexpr double kNanosecondsPerSecond = 1e9;
constexpr double kNanosecondsPerMillisecond = 1e6;
constexpr double kBytesPerMebibyte = 1024.0 * 1024.0;

struct Check {
  std::string name;
  bool passed = false;
  std::string worst;
};

struct Estimate {
  std::string variant;
  std::string quantity;
  double mean = 0.0;
  double se = 0.0;
};

struct Step {
  std::string scheme;
  std::string input;
  double h = 0.0;
  double bias = 0.0;
  double bias_se = 0.0;
};

struct Section {
  std::map<std::string, std::string, std::less<>> fields;
  std::vector<Check> checks;
  std::map<std::string, double, std::less<>> rss;
  std::map<std::string, std::string, std::less<>> benchmarks;  // variant -> benchmark name
  std::vector<Estimate> estimates;
  std::vector<Step> steps;

  [[nodiscard]] std::string_view field(std::string_view key) const {
    const auto found = fields.find(key);
    return found == fields.end() ? std::string_view{} : std::string_view(found->second);
  }
};

// strtod, not std::from_chars: libc++ keeps the double overload in a dylib that older macOS
// releases lack (src/data/decimal.hpp).
std::optional<double> parse_number(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  const std::string copy(text);
  char* end = nullptr;
  const double value = std::strtod(copy.c_str(), &end);
  if (end != copy.c_str() + copy.size()) {
    return std::nullopt;
  }
  return value;
}

std::vector<std::string_view> words(std::string_view line) {
  std::vector<std::string_view> out;
  while (!line.empty()) {
    const std::size_t space = line.find(' ');
    const std::string_view word = line.substr(0, space);
    if (!word.empty()) {
      out.push_back(word);
    }
    if (space == std::string_view::npos) {
      break;
    }
    line.remove_prefix(space + 1);
  }
  return out;
}

// The repeated lines. Each returns false when its words do not parse.
bool parse_check(const std::vector<std::string_view>& w, Section& out) {
  if (w.size() < 3 || (w[1] != "pass" && w[1] != "fail")) {
    return false;
  }
  out.checks.push_back(
      {.name = std::string(w[0]), .passed = w[1] == "pass", .worst = std::string(w[2])});
  return true;
}

bool parse_rss(const std::vector<std::string_view>& w, Section& out) {
  const auto bytes = w.size() == 2 ? parse_number(w[1]) : std::nullopt;
  if (!bytes) {
    return false;
  }
  out.rss[std::string(w[0])] = *bytes;
  return true;
}

bool parse_variant(const std::vector<std::string_view>& w, Section& out) {
  if (w.size() != 2) {
    return false;
  }
  out.benchmarks[std::string(w[0])] = std::string(w[1]);
  return true;
}

bool parse_estimate(const std::vector<std::string_view>& w, Section& out) {
  const auto mean = w.size() == 4 ? parse_number(w[2]) : std::nullopt;
  const auto se = w.size() == 4 ? parse_number(w[3]) : std::nullopt;
  if (!mean || !se) {
    return false;
  }
  out.estimates.push_back(
      {.variant = std::string(w[0]), .quantity = std::string(w[1]), .mean = *mean, .se = *se});
  return true;
}

// step <scheme> <input> <h> <bias> <bias_se> [<bias bound>]
bool parse_step(const std::vector<std::string_view>& w, Section& out) {
  const bool sized = w.size() == 5 || w.size() == 6;
  const auto h = sized ? parse_number(w[2]) : std::nullopt;
  const auto bias = sized ? parse_number(w[3]) : std::nullopt;
  const auto bias_se = sized ? parse_number(w[4]) : std::nullopt;
  if (!h || !bias || !bias_se) {
    return false;
  }
  out.steps.push_back({.scheme = std::string(w[0]),
                       .input = std::string(w[1]),
                       .h = *h,
                       .bias = *bias,
                       .bias_se = *bias_se});
  return true;
}

std::expected<void, std::string> parse_line(std::string_view line, Section& out) {
  const std::size_t space = line.find(' ');
  if (space == std::string_view::npos) {
    return std::unexpected("a line with no value: " + std::string(line));
  }
  const std::string_view key = line.substr(0, space);
  const std::string_view rest = line.substr(space + 1);
  const std::vector<std::string_view> w = words(rest);
  using Parser = bool (*)(const std::vector<std::string_view>&, Section&);
  constexpr std::array<std::pair<std::string_view, Parser>, 5> kRepeated = {{
      {"check", parse_check},
      {"peak_rss", parse_rss},
      {"variant", parse_variant},
      {"estimate", parse_estimate},
      {"step", parse_step},
  }};
  for (const auto& [name, parse] : kRepeated) {
    if (key == name) {
      if (!parse(w, out)) {
        return std::unexpected("a malformed line: " + std::string(line));
      }
      return {};
    }
  }
  if (!out.fields.emplace(std::string(key), std::string(rest)).second) {
    return std::unexpected("a repeated key: " + std::string(key));
  }
  return {};
}

std::expected<Section, std::string> parse_section(std::string_view body) {
  Section out;
  while (!body.empty()) {
    const std::size_t newline = body.find('\n');
    const std::string_view line = body.substr(0, newline);
    if (!line.empty()) {
      if (auto parsed = parse_line(line, out); !parsed) {
        return std::unexpected(parsed.error());
      }
    }
    if (newline == std::string_view::npos) {
      break;
    }
    body.remove_prefix(newline + 1);
  }
  for (const std::string_view key : {"workload", "targets", "paths", "inputs", "valid",
                                     "tape_bytes_per_path", "nonzero_payoff_fraction"}) {
    if (out.field(key).empty()) {
      return std::unexpected("an AAD section has no " + std::string(key));
    }
  }
  if (!out.benchmarks.contains("price")) {
    return std::unexpected("an AAD section has no price variant");
  }
  return out;
}

std::string format(const char* spec, double x) {
  std::array<char, 64> buffer{};
  std::snprintf(buffer.data(), buffer.size(), spec, x);
  return buffer.data();
}

std::string cell(std::string_view text) {
  std::string out(text);
  std::ranges::replace(out, '|', '/');
  return out;
}

std::string header_value(const ResultsFile& file, std::string_view key) {
  return cell(file.value(key).value_or("absent"));
}

bool section_valid(const Section& section) {
  return section.field("valid") == "yes" && !section.checks.empty() &&
         std::ranges::all_of(section.checks, [](const Check& c) { return c.passed; });
}

const Step* find_step(const Section& section, std::string_view variant, std::string_view quantity) {
  constexpr std::string_view kBump = "bump-";
  if (!variant.starts_with(kBump)) {
    return nullptr;
  }
  const std::string_view scheme = variant.substr(kBump.size());
  for (const Step& step : section.steps) {
    if (step.scheme == scheme && (step.input == quantity || step.input == "all")) {
      return &step;
    }
  }
  return nullptr;
}

std::string variant_note(const Section& section, std::string_view variant,
                         const std::map<std::string, double, std::less<>>& times) {
  const double inputs = parse_number(section.field("inputs")).value_or(0.0);
  if (variant == "tape") {
    const auto record = times.find("tape-record");
    if (record == times.end()) {
      return "value and every Greek";
    }
    const double reverse = times.at("tape") - record->second;
    return "value and every Greek; reverse sweep (tape - tape-record) " +
           format("%.4g", reverse / kNanosecondsPerMillisecond) + " ms, " +
           format("%.3g", reverse / times.at("price")) + " x primal";
  }
  if (variant == "price-lanes") {
    return "value only, the lane primal at " + cell(section.field("lane_count")) + " lanes; " +
           "price / price-lanes " + format("%.3g", times.at("price") / times.at("price-lanes")) +
           " x, lane ceiling: " + cell(section.field("lane_ceiling"));
  }
  if (variant == "tape-lanes") {
    std::string out = "value and every Greek on the vector tape at " +
                      cell(section.field("lane_count")) + " lanes";
    if (const auto tape = times.find("tape"); tape != times.end()) {
      out += "; tape / tape-lanes " + format("%.3g", tape->second / times.at("tape-lanes")) + " x";
    }
    return out + ", lane ceiling: " + cell(section.field("lane_ceiling")) +
           "; fallbacks to the scalar tape: " + cell(section.field("lane_fallback_groups")) +
           " groups, " + cell(section.field("lane_fallback_paths")) + " paths";
  }
  if (variant == "tape-skip") {
    return "the tape with the zero-adjoint skip (B9)";
  }
  if (variant == "tape-record") {
    return "record and rewind, no reverse sweep";
  }
  if (variant == "hand") {
    return "hand-written adjoint";
  }
  if (variant == "bump-central") {
    return format("%.0f", (2.0 * inputs) + 1.0) + " pricings expected (2N + 1)";
  }
  if (variant == "bump-forward") {
    return format("%.0f", inputs + 1.0) + " pricings expected (N + 1)";
  }
  // The second-order variants, on the conditional kernels: their multiples against the
  // first-order AAD of the same kernels, apart from the scalar primal's column.
  const auto against = [&times](std::string_view variant_name, std::string_view base) {
    const auto found = times.find(base);
    return found == times.end()
               ? std::string()
               : ", " + format("%.3g", times.find(variant_name)->second / found->second) + " x " +
                     std::string(base);
  };
  if (variant == "cond-price") {
    return "value only, conditional kernels (last step in closed form)";
  }
  if (variant == "cond-tape") {
    return "value and every Greek, conditional kernels, one reverse sweep per path" +
           against(variant, "cond-price");
  }
  if (variant == "for-spot") {
    return "value, every Greek and the spot Hessian row (gamma, vanna) in one forward-over-reverse "
           "sweep per path, 1 tangent lane" +
           against(variant, "cond-tape") + against(variant, "cond-price");
  }
  if (variant == "for-spot-vol") {
    return "value, every Greek and the spot and vol Hessian rows (gamma, vanna, volga) in one "
           "forward-over-reverse sweep per path, 2 tangent lanes" +
           against(variant, "cond-tape") + against(variant, "cond-price");
  }
  return "value only";
}

// The variants of the section whose rows are unsteady (results/table.hpp), each with its words.
using Unsteady = std::map<std::string, std::string, std::less<>>;

// A variant's name in a table row, marked if its row is unsteady: every figure of that row that
// reads only its own times stands beside the mark.
std::string variant_cell(std::string_view variant, const Unsteady& unsteady) {
  const auto found = unsteady.find(variant);
  return std::string(variant) + (found == unsteady.end() ? "" : " (" + found->second + ")");
}

// The marks a figure carries in its own cell for the unsteady rows it reads besides its row's.
std::string read_marks(const Unsteady& unsteady, std::string_view own,
                       std::initializer_list<std::string_view> reads) {
  std::string out;
  for (const std::string_view variant : reads) {
    const auto found = unsteady.find(variant);
    if (variant != own && found != unsteady.end()) {
      out += " (" + std::string(variant) + " " + found->second + ")";
    }
  }
  return out;
}

// The marks of the rows variant_note's figures read besides the variant's own.
std::string note_marks(std::string_view variant, const Unsteady& unsteady,
                       const std::map<std::string, double, std::less<>>& times) {
  if (variant == "tape") {
    return times.contains("tape-record") ? read_marks(unsteady, variant, {"tape-record", "price"})
                                         : std::string();
  }
  if (variant == "price-lanes") {
    return read_marks(unsteady, variant, {"price"});
  }
  if (variant == "tape-lanes") {
    return read_marks(unsteady, variant, {"tape"});
  }
  if (variant == "cond-tape") {
    return read_marks(unsteady, variant, {"cond-price"});
  }
  if (variant == "for-spot" || variant == "for-spot-vol") {
    return read_marks(unsteady, variant, {"cond-tape", "cond-price"});
  }
  return {};
}

std::string cost_table(const Section& section,
                       const std::map<std::string, double, std::less<>>& times,
                       const Unsteady& unsteady) {
  const bool valid = section_valid(section);
  const double paths = parse_number(section.field("paths")).value_or(0.0);
  const double primal = times.at("price");
  // The fastest primal: the faster of the scalar and the lane primal, where the file has lanes.
  const auto lane_primal = times.find("price-lanes");
  const std::optional<double> fastest = lane_primal == times.end()
                                            ? std::nullopt
                                            : std::optional(std::min(primal, lane_primal->second));
  const auto primal_rss = section.rss.find("price");
  std::string out =
      "| variant | time per run (ms) | paths/s | x scalar primal | x fastest primal | "
      "peak RSS (MiB) | RSS / primal | tape B/path | note |\n"
      "|---|---|---|---|---|---|---|---|---|\n";
  for (const std::string_view variant : kVariantOrder) {
    const auto time = times.find(variant);
    if (time == times.end()) {
      continue;
    }
    const auto rss = section.rss.find(variant);
    const bool taped = variant.starts_with("tape");
    const std::string tape_bytes = variant == "tape-lanes"
                                       ? cell(section.field("lane_tape_bytes_per_path"))
                                       : cell(section.field("tape_bytes_per_path"));
    std::string against_fastest = "INVALID";
    if (valid) {
      against_fastest = fastest ? format("%.3g", time->second / *fastest) +
                                      read_marks(unsteady, variant, {"price", "price-lanes"})
                                : std::string("no lane primal");
    }
    out += "| " + variant_cell(variant, unsteady) + " | " +
           format("%.4g", time->second / kNanosecondsPerMillisecond) + " | " +
           format("%.4g", paths * kNanosecondsPerSecond / time->second) + " | " +
           (valid ? format("%.3g", time->second / primal) + read_marks(unsteady, variant, {"price"})
                  : std::string("INVALID")) +
           " | " + against_fastest + " | " +
           (rss == section.rss.end() ? std::string("absent")
                                     : format("%.1f", rss->second / kBytesPerMebibyte)) +
           " | " +
           (rss == section.rss.end() || primal_rss == section.rss.end()
                ? std::string("absent")
                : format("%.2f", rss->second / primal_rss->second)) +
           " | " + (taped ? tape_bytes : std::string("-")) + " | " +
           variant_note(section, variant, times) + note_marks(variant, unsteady, times) + " |\n";
  }
  return out;
}

std::string accuracy_row(std::string_view quantity, std::string_view variant,
                         std::string_view estimate, double se, const Step* step, double seconds) {
  const double bias = step == nullptr ? 0.0 : step->bias;
  const double rmse_squared = (se * se) + (bias * bias);
  return "| " + std::string(quantity) + " | " + std::string(variant) + " | " +
         std::string(estimate) + " | " + format("%.4g", se) + " | " +
         (step == nullptr ? std::string("0 (pathwise)") : format("%.3g", step->bias)) + " | " +
         (step == nullptr ? std::string("-") : format("%.2g", step->bias_se)) + " | " +
         (step == nullptr ? std::string("-") : format("%.4g", step->h)) + " | " +
         format("%.3g", rmse_squared * seconds) + " |\n";
}

// RMSE^2 x time reads the variant's own time, so the variant's cell carries its row's mark.
std::string accuracy_table(const Section& section,
                           const std::map<std::string, double, std::less<>>& times,
                           const Unsteady& unsteady) {
  std::string out =
      "| quantity | variant | estimate | SE | bias (h study) | bias SE | h | "
      "RMSE^2 x time (s) |\n"
      "|---|---|---|---|---|---|---|---|\n";
  const auto seconds = [&times](std::string_view variant) {
    const auto found = times.find(variant);
    return found == times.end() ? 0.0 : found->second / kNanosecondsPerSecond;
  };
  if (section.field("kind") == "lax-wendroff") {
    // Deterministic: no SE, and the bias is the study's at the worst input.
    for (const std::string_view variant : {"tape", "hand", "bump-central", "bump-forward"}) {
      if (times.contains(variant)) {
        out += accuracy_row("gradient (worst input)", variant_cell(variant, unsteady), "-", 0.0,
                            find_step(section, variant, "all"), seconds(variant));
      }
    }
    return out;
  }
  for (const Estimate& e : section.estimates) {
    const bool value_row = e.quantity == "value";
    // The value is Price()'s bits in every variant (cond-price's in the conditional ones), and
    // tape-skip's Greeks are the tape's.
    if ((value_row && e.variant != "price" && e.variant != "cond-price") ||
        e.variant == "tape-skip") {
      continue;
    }
    out += accuracy_row(e.quantity, variant_cell(e.variant, unsteady), format("%.8g", e.mean), e.se,
                        value_row ? nullptr : find_step(section, e.variant, e.quantity),
                        seconds(e.variant));
  }
  return out;
}

// Mean real time per run of each variant, in ns.
std::expected<std::map<std::string, double, std::less<>>, std::string> variant_times(
    const Section& section, const JsonValue& json) {
  std::map<std::string, double, std::less<>> times;
  for (const auto& [variant, name] : section.benchmarks) {
    const auto mean = benchmark_mean_time(json, name);
    if (!mean) {
      return std::unexpected(mean.error());
    }
    const auto ns = parse_number(*mean);
    if (!ns || !(*ns > 0.0)) {
      return std::unexpected("the time of " + name + " is not a positive number");
    }
    times[variant] = *ns;
  }
  return times;
}

std::expected<Unsteady, std::string> variant_unsteady(const Section& section,
                                                      const JsonValue& json) {
  Unsteady unsteady;
  for (const auto& [variant, name] : section.benchmarks) {
    const auto cv = benchmark_cv(json, name);
    if (!cv) {
      return std::unexpected(cv.error());
    }
    if (std::string words = unsteady_words(*cv); !words.empty()) {
      unsteady[variant] = std::move(words);
    }
  }
  return unsteady;
}

std::string workload_heading(const Section& section, const WorkloadNotes& notes) {
  std::string out = "\n##### " + cell(section.field("workload")) + " (" +
                    cell(section.field("targets")) + ")" +
                    (section_valid(section) ? "" : ": INVALID") + "\n\n";
  if (const auto note = notes.find(section.field("workload")); note != notes.end()) {
    out += note->second + "\n\n";
  }
  out += cell(section.field("description")) +
         ". Differences from the target: " + cell(section.field("differences")) + ".\n\n";
  out += "Paths " + cell(section.field("paths")) + " in " + cell(section.field("batches")) +
         " batches, " + cell(section.field("threads")) + " thread(s), seed " +
         cell(section.field("seed")) + "; nonzero-payoff fraction " +
         cell(section.field("nonzero_payoff_fraction")) + "; tape " +
         cell(section.field("tape_statements_per_path")) + " statements per path.\n\n";
  out += "Checks:";
  for (const Check& c : section.checks) {
    out += " " + cell(c.name) + " " + (c.passed ? "pass" : "FAIL") + " (" + cell(c.worst) +
           " of its bound);";
  }
  return out + "\n\n";
}

std::expected<std::string, std::string> file_tables(const ResultsFile& file,
                                                    const WorkloadNotes& notes,
                                                    const FileLinks& registrations) {
  std::vector<const ResultsSection*> sections;
  for (const ResultsSection& section : file.sections) {
    if (section.name.starts_with(kAadSectionPrefix)) {
      sections.push_back(&section);
    }
  }
  if (sections.empty()) {
    return std::string();
  }
  const ResultsSection* benchmark = file.section(kBenchmarkSection);
  if (benchmark == nullptr) {
    return std::unexpected("no benchmark section");
  }
  auto json = parse_json(benchmark->body);
  if (!json) {
    return std::unexpected("benchmark JSON: " + json.error());
  }
  std::string out = "\n#### AAD cost and accuracy";
  out += file.required("reportable") == "yes" ? "" : " (ITERATION ONLY: not results)";
  out += "\n\n";
  for (const std::string_view key :
       {"bench_scale", "bench_threads", "bench_thread_setup", "bench_instruction_set",
        "bench_lane_ceiling", "bench_fastest_primal", "tape_config", "bench_rss_probe",
        "gradient_check"}) {
    out += "- " + std::string(key) + ": " + header_value(file, key) + "\n";
  }
  out += "- commit: " + header_value(file, "commit") + "\n";
  const auto registered = std::ranges::find(registrations, file, &FileLinks::value_type::first);
  if (registered != registrations.end()) {
    out += "- registration: " + registered->second + "\n";
  }
  for (const ResultsSection* raw : sections) {
    auto section = parse_section(raw->body);
    if (!section) {
      return std::unexpected(raw->name + ": " + section.error());
    }
    auto times = variant_times(*section, *json);
    if (!times) {
      return std::unexpected(times.error());
    }
    auto unsteady = variant_unsteady(*section, *json);
    if (!unsteady) {
      return std::unexpected(unsteady.error());
    }
    out += workload_heading(*section, notes) + cost_table(*section, *times, *unsteady) + "\n" +
           accuracy_table(*section, *times, *unsteady);
  }
  return out;
}

}  // namespace

std::expected<std::vector<AadWorkload>, std::string> read_aad_workloads(const ResultsFile& file) {
  std::vector<AadWorkload> out;
  const ResultsSection* benchmark = file.section(kBenchmarkSection);
  for (const ResultsSection& raw : file.sections) {
    if (!raw.name.starts_with(kAadSectionPrefix)) {
      continue;
    }
    if (benchmark == nullptr) {
      return std::unexpected("no benchmark section");
    }
    auto json = parse_json(benchmark->body);
    if (!json) {
      return std::unexpected("benchmark JSON: " + json.error());
    }
    auto section = parse_section(raw.body);
    if (!section) {
      return std::unexpected(raw.name + ": " + section.error());
    }
    auto times = variant_times(*section, *json);
    if (!times) {
      return std::unexpected(times.error());
    }
    const auto paths = parse_number(section->field("paths"));
    if (!paths || !(*paths > 0.0)) {
      return std::unexpected(raw.name + ": paths is not a positive number");
    }
    auto unsteady = variant_unsteady(*section, *json);
    if (!unsteady) {
      return std::unexpected(unsteady.error());
    }
    const bool valid = section_valid(*section);
    out.push_back({.fields = std::move(section->fields),
                   .valid = valid,
                   .paths = *paths,
                   .times_ns = std::move(*times),
                   .peak_rss = std::move(section->rss),
                   .unsteady = std::move(*unsteady)});
  }
  return out;
}

std::expected<std::string, std::string> render_aad_tables(std::span<const ResultsFile> files,
                                                          const WorkloadNotes& notes,
                                                          const FileLinks& registrations) {
  std::string out;
  for (const ResultsFile& file : files) {
    auto tables = file_tables(file, notes, registrations);
    if (!tables) {
      return std::unexpected(tables.error());
    }
    out += *tables;
  }
  return out;
}

}  // namespace aadp::results
