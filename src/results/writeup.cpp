#include "results/writeup.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "results/aad_table.hpp"
#include "results/docs.hpp"
#include "results/json_lite.hpp"
#include "results/report.hpp"
#include "results/results_file.hpp"
#include "results/table.hpp"

namespace aadp::results {
namespace {

constexpr std::string_view kSlot = "{{slot:";
constexpr std::string_view kCheck = "{{check:";
constexpr std::string_view kMarkerOpen = "<!-- GENERATED: ";
constexpr std::string_view kEndOpen = "<!-- END GENERATED: ";
constexpr std::string_view kMarkerClose = " -->";
constexpr std::string_view kScoreboard = "scoreboard";
constexpr std::string_view kMissed = "missed targets";
constexpr std::array<std::string_view, 3> kMachines = {"linux-zen1", "mac-m4max", kAnyHost};
constexpr std::array<std::string_view, 2> kMachineNames = {"Zen 1", "M4 Max"};

std::vector<std::string_view> text_lines(std::string_view text) {
  std::vector<std::string_view> out;
  while (!text.empty()) {
    const std::size_t end = text.find('\n');
    out.push_back(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
  }
  return out;
}

// One CSV line: fields split at commas outside double quotes, "" inside quotes for a quote.
std::expected<std::vector<std::string>, std::string> csv_fields(std::string_view line) {
  std::vector<std::string> out(1);
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') {
        out.back() += '"';
        ++i;
      } else if (c == '"') {
        quoted = false;
      } else {
        out.back() += c;
      }
    } else if (c == '"' && out.back().empty()) {
      quoted = true;
    } else if (c == ',') {
      out.emplace_back();
    } else {
      out.back() += c;
    }
  }
  if (quoted) {
    return std::unexpected(std::string("a quoted field does not end"));
  }
  return out;
}

struct Table {
  std::vector<std::pair<std::size_t, std::vector<std::string>>> rows;  // line number, fields
};

// A CSV table with '#' comments: its header, then rows of the header's width.
std::expected<Table, std::string> read_table(std::string_view text, std::string_view header,
                                             std::string_view name) {
  Table table;
  bool seen = false;
  std::size_t number = 0;
  const auto width = static_cast<std::size_t>(std::ranges::count(header, ',')) + 1;
  for (const std::string_view line : text_lines(text)) {
    ++number;
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::string where = std::string(name) + ": line " + std::to_string(number);
    if (!seen) {
      if (line != header) {
        return std::unexpected(where + " is not the header " + std::string(header));
      }
      seen = true;
      continue;
    }
    auto fields = csv_fields(line);
    if (!fields) {
      return std::unexpected(where + ": " + fields.error());
    }
    if (fields->size() != width) {
      return std::unexpected(where + ": a row has " + std::to_string(width) + " fields");
    }
    table.rows.emplace_back(number, std::move(*fields));
  }
  if (!seen) {
    return std::unexpected(std::string(name) + " has no header");
  }
  return table;
}

struct Group {
  std::string id;
  std::string name;
  std::string sentence;
  bool used = false;
};

// One row of results/missed-why.csv: a target, its group, the condition shown for each machine
// (and for a test that names none), and why.
struct Why {
  std::size_t line = 0;
  std::string target;
  std::string group;
  std::array<std::string, 3> shown;  // linux-zen1, mac-m4max, any; "(none)" is the empty condition
  std::string why;
};

constexpr std::string_view kNoCondition = "(none)";
constexpr std::size_t kMaxGroups = 5;
constexpr std::size_t kMaxWhyWords = 40;
constexpr std::size_t kMaxParagraphWords = 60;

// The missed rows of each target, by host.
using Missed =
    std::map<std::string, std::map<std::string, std::vector<const VerdictRow*>, std::less<>>,
             std::less<>>;

Missed missed_rows(const std::vector<VerdictRow>& rows) {
  Missed out;
  for (const VerdictRow& row : rows) {
    if (row.verdict == "missed") {
      out[row.target][row.host].push_back(&row);
    }
  }
  return out;
}

std::string cell_text(std::string_view text) {
  std::string out(text);
  std::ranges::replace(out, '|', '/');
  return out;
}

std::expected<std::vector<Group>, std::string> read_groups(std::string_view text) {
  auto table = read_table(text, kGroupsHeader, "results/missed-groups.csv");
  if (!table) {
    return std::unexpected(table.error());
  }
  std::vector<Group> out;
  for (const auto& [line, f] : table->rows) {
    const std::string where = "results/missed-groups.csv: line " + std::to_string(line) + ": ";
    if (f[0].empty() || f[1].empty() || f[2].empty() || f[1].contains('|')) {
      return std::unexpected(where + "a group needs an id, a name with no '|' and a paragraph");
    }
    if (std::ranges::find(out, f[0], &Group::id) != out.end()) {
      return std::unexpected(where + "a second row for the group " + f[0]);
    }
    if (const std::size_t n = word_count(f[2]); n > kMaxParagraphWords) {
      return std::unexpected(where + "the paragraph of " + f[0] + " has " + std::to_string(n) +
                             " words, more than " + std::to_string(kMaxParagraphWords));
    }
    out.push_back({.id = f[0], .name = f[1], .sentence = f[2]});
  }
  if (out.size() > kMaxGroups) {
    return std::unexpected("results/missed-groups.csv: " + std::to_string(out.size()) +
                           " groups, more than " + std::to_string(kMaxGroups));
  }
  return out;
}

// The missed row of `target` on `host` whose condition `shown` names, or nullptr.
const VerdictRow* shown_row(const Missed& missed, const std::string& target, std::string_view host,
                            std::string_view shown) {
  const auto t = missed.find(target);
  const auto h = t == missed.end() ? decltype(t->second.end()){} : t->second.find(host);
  if (t == missed.end() || h == t->second.end()) {
    return nullptr;
  }
  const std::string_view condition = shown == kNoCondition ? std::string_view{} : shown;
  const auto row = std::ranges::find_if(
      h->second, [&](const VerdictRow* r) { return r->condition == condition; });
  return row == h->second.end() ? nullptr : *row;
}

// One why row's shown cells against verdicts.csv: each names a missed row of the target on its
// machine, and each machine with a missed row of the target has one.
std::expected<void, std::string> check_shown(const Why& why, const Missed& missed,
                                             const std::string& where) {
  const auto& by_host = missed.at(why.target);
  for (std::size_t m = 0; m < kMachines.size(); ++m) {
    const bool has = by_host.contains(kMachines[m]);
    if (why.shown[m].empty()) {
      if (has) {
        return std::unexpected("results/verdicts.csv: " + why.target + " is missed on " +
                               std::string(kMachines[m]) + ", and results/missed-why.csv shows " +
                               "no row of it there");
      }
      continue;
    }
    if (shown_row(missed, why.target, kMachines[m], why.shown[m]) == nullptr) {
      return std::unexpected(where + "\"" + why.shown[m] + "\" is not a missed row of " +
                             why.target + " on " + std::string(kMachines[m]) +
                             " in results/verdicts.csv");
    }
  }
  return {};
}

// Each why row names a target with a missed row, a known group, its shown rows and a why of at
// most 40 words; each target with a missed row has one row, and each group is used.
std::expected<std::vector<Why>, std::string> read_whys(std::string_view text,
                                                       std::vector<Group>& groups,
                                                       const Missed& missed) {
  auto table = read_table(text, kWhyHeader, "results/missed-why.csv");
  if (!table) {
    return std::unexpected(table.error());
  }
  std::vector<Why> out;
  for (const auto& [line, f] : table->rows) {
    const std::string where = "results/missed-why.csv: line " + std::to_string(line) + ": ";
    Why why{.line = line, .target = f[0], .group = f[1], .shown = {f[2], f[3], f[4]}, .why = f[5]};
    const auto group = std::ranges::find(groups, why.group, &Group::id);
    if (group == groups.end()) {
      return std::unexpected(where + why.target + " is in the group " + why.group +
                             ", which results/missed-groups.csv does not name");
    }
    group->used = true;
    if (!missed.contains(why.target)) {
      return std::unexpected(where + why.target + " is missed on no host in results/verdicts.csv");
    }
    if (std::ranges::find(out, why.target, &Why::target) != out.end()) {
      return std::unexpected(where + "a second row for " + why.target);
    }
    if (auto shown = check_shown(why, missed, where); !shown) {
      return std::unexpected(shown.error());
    }
    if (const std::size_t n = word_count(why.why); n == 0 || n > kMaxWhyWords) {
      return std::unexpected(where + "the why of " + why.target + " has " + std::to_string(n) +
                             " words; it needs 1 to " + std::to_string(kMaxWhyWords));
    }
    out.push_back(std::move(why));
  }
  for (const auto& [target, hosts] : missed) {
    if (std::ranges::find(out, target, &Why::target) == out.end()) {
      return std::unexpected("results/verdicts.csv: " + target +
                             " is missed, and results/missed-why.csv has no row for it");
    }
  }
  for (const Group& g : groups) {
    if (!g.used) {
      return std::unexpected("results/missed-groups.csv: the group " + g.id +
                             " holds no row of results/missed-why.csv");
    }
  }
  return out;
}

// A missed row's figure, bar and gap: from its headline row when it names one, else the words of
// its line that state it (results/stated.csv, held to the line by the pages check).
std::string shown_cell(const VerdictRow& row, const std::vector<HeadlineFigure>& figures,
                       const std::vector<StatedRow>& stated) {
  const std::string condition = row.condition.empty() ? "" : cell_text(row.condition) + ": ";
  if (!row.headline.empty()) {
    const auto f = std::ranges::find_if(figures, [&](const HeadlineFigure& h) {
      return h.target == row.target && h.host == row.host && h.key == row.headline;
    });
    if (f != figures.end()) {
      return condition + cell_text(f->measured) + " against " + cell_text(f->bar) + ", " +
             cell_text(f->verdict);
    }
  }
  const auto s = std::ranges::find_if(stated, [&](const StatedRow& r) {
    return r.target == row.target && r.host == row.host && r.condition == row.condition;
  });
  std::string words;
  for (const std::string& q : s == stated.end() ? std::vector<std::string>{} : s->quotes) {
    words += words.empty() ? "" : " ... ";
    words += q;
  }
  return condition + "\"" + cell_text(words) + "\"";
}

// What a shown row on files of different windows of registered run 5 says of them, or nothing.
std::string row_windows(const VerdictRow& row, const RunWindowReads& windows) {
  const auto w = std::ranges::find_if(windows.rows, [&row](const RunWindowReads::Row& r) {
    return r.target == row.target && r.host == row.host && r.condition == row.condition;
  });
  return w == windows.rows.end() ? std::string() : "; " + w->words;
}

// A row's cell for machine m: the shown row, what it says of its windows and how many more of the
// target's rows miss there, or "-" where none is shown.
std::string machine_cell(const Why& w, std::size_t m, const Missed& missed, const Docs& docs,
                         const std::vector<StatedRow>& stated) {
  const VerdictRow* row =
      w.shown[m].empty() ? nullptr : shown_row(missed, w.target, kMachines[m], w.shown[m]);
  if (row == nullptr) {
    return " - |";
  }
  const std::size_t others = missed.at(w.target).at(std::string(kMachines[m])).size() - 1;
  std::string out = " " + shown_cell(*row, docs.figures, stated) + row_windows(*row, docs.windows);
  if (others > 0) {
    out += "; and " + std::to_string(others) + " more";
  }
  return out + " |";
}

// The missed-targets block: each group's name and paragraph, then one row a target: what it is
// (its BENCHMARKS.md heading) and its id, the row shown for each machine with the count of the
// target's other missed rows there, and why. The page's own lead-in links RESULTS.md.
std::string missed_block(const std::vector<Group>& groups, const std::vector<Why>& whys,
                         const Missed& missed, const Docs& docs,
                         const std::vector<StatedRow>& stated, std::string_view benchmarks) {
  std::string out;
  for (const Group& group : groups) {
    out += out.empty() ? "### " : "\n### ";
    out += group.name + "\n\n" + group.sentence + "\n\n| target | " +
           std::string(kMachineNames[0]) + " | " + std::string(kMachineNames[1]) +
           " | by a test | why |\n|---|---|---|---|---|\n";
    for (const Why& w : whys) {
      if (w.group != group.id) {
        continue;
      }
      const auto heading = target_heading(benchmarks, w.target);
      const std::string what =
          heading ? heading->substr(std::min(heading->find(": "), heading->size() - 2) + 2) : "";
      out += "| " + cell_text(what) + " (" + w.target + ") |";
      for (std::size_t m = 0; m < kMachines.size(); ++m) {
        out += machine_cell(w, m, missed, docs, stated);
      }
      out += " " + cell_text(w.why) + " |\n";
    }
  }
  return out;
}

// The largest miss of a target on a machine, where its misses compare: every missed row that is
// not a stretch (every row, if only stretches miss) names a headline row of one kind and one
// direction, and the shown row's gap, measured over bar (bar over measured where more is
// better), is the largest. Returns the target and machine of each shown row that cannot be
// compared, which the tool prints as not held; refuses a shown row that is not the largest.
// The rows a shown row is compared with: the missed rows that are not stretches, or every row if
// only stretches miss.
std::vector<const VerdictRow*> largest_pool(const std::vector<const VerdictRow*>& rows) {
  std::vector<const VerdictRow*> pool;
  for (const VerdictRow* r : rows) {
    if (!r->condition.contains("stretch")) {
      pool.push_back(r);
    }
  }
  return pool.empty() ? rows : pool;
}

// The computed headline figure a missed row names, if it names one.
const HeadlineFigure* figure_of_row(const VerdictRow* r,
                                    const std::vector<HeadlineFigure>& figures) {
  if (r->headline.empty()) {
    return nullptr;
  }
  const auto f = std::ranges::find_if(figures, [&](const HeadlineFigure& h) {
    return h.target == r->target && h.host == r->host && h.key == r->headline;
  });
  return f == figures.end() ? nullptr : &*f;
}

// Whether the shown row is in the pool and every pool row names a figure of one kind and one
// direction, its value and target above 0.
bool rows_compare(const std::vector<const VerdictRow*>& pool, const VerdictRow* shown,
                  const std::vector<HeadlineFigure>& figures) {
  const HeadlineFigure* first = figure_of_row(pool.front(), figures);
  return first != nullptr && std::ranges::find(pool, shown) != pool.end() &&
         std::ranges::all_of(pool, [&](const VerdictRow* r) {
           const HeadlineFigure* f = figure_of_row(r, figures);
           return f != nullptr && f->kind == first->kind && f->better == first->better &&
                  f->value > 0.0 && f->target_value > 0.0;
         });
}

// A missed row's gap: measured over bar, or bar over measured where more is better.
double miss_gap(const HeadlineFigure& f) {
  const bool more_better = f.better == "at_least" || f.better == "above";
  return more_better ? f.target_value / f.value : f.value / f.target_value;
}

std::expected<std::vector<std::string>, std::string> check_largest(
    const std::vector<Why>& whys, const Missed& missed,
    const std::vector<HeadlineFigure>& figures) {
  std::vector<std::string> not_held;
  for (const Why& w : whys) {
    for (std::size_t m = 0; m < kMachines.size(); ++m) {
      const VerdictRow* shown =
          w.shown[m].empty() ? nullptr : shown_row(missed, w.target, kMachines[m], w.shown[m]);
      const auto& rows = missed.at(w.target);
      const auto here = rows.find(kMachines[m]);
      if (shown == nullptr || here == rows.end() || here->second.size() < 2) {
        continue;
      }
      const std::vector<const VerdictRow*> pool = largest_pool(here->second);
      if (!rows_compare(pool, shown, figures)) {
        not_held.push_back(w.target + " on " + std::string(kMachines[m]));
        continue;
      }
      const double shown_gap = miss_gap(*figure_of_row(shown, figures));
      for (const VerdictRow* r : pool) {
        if (miss_gap(*figure_of_row(r, figures)) > shown_gap) {
          return std::unexpected("results/missed-why.csv: line " + std::to_string(w.line) + ": " +
                                 w.target + " on " + std::string(kMachines[m]) + " shows \"" +
                                 w.shown[m] + "\", and \"" + r->condition + "\" misses by more");
        }
      }
    }
  }
  return not_held;
}

// The page with `block` after the marker `name`, up to its end line, written or replaced.
std::expected<std::string, std::string> splice(std::string page, std::string_view name,
                                               const std::string& block) {
  const std::string open = std::string(kMarkerOpen) + std::string(name) + std::string(kMarkerClose);
  const std::string end = std::string(kEndOpen) + std::string(name) + std::string(kMarkerClose);
  const std::size_t at = page.find(open);
  if (at == std::string::npos || page.find(open, at + 1) != std::string::npos) {
    return std::unexpected("WRITEUP.md needs one line " + open);
  }
  const std::size_t body = at + open.size();
  const std::size_t close = page.find(end, body);
  const std::string generated = "\n\n" + block + "\n" + end;
  if (close == std::string::npos) {
    page.insert(body, generated);
  } else {
    page.replace(body, close + end.size() - body, generated);
  }
  return page;
}

// The page's hand-written lines, by number from 1: every line but a generated block's, from its
// marker line to its end line (a marker with no end line yet is a line of its own).
std::vector<std::pair<std::size_t, std::string_view>> hand_lines(std::string_view page) {
  std::vector<std::pair<std::size_t, std::string_view>> out;
  const std::vector<std::string_view> lines = text_lines(page);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string_view line = lines[i];
    if (line.starts_with(kMarkerOpen) && line.ends_with(kMarkerClose)) {
      const std::string end = std::string(kEndOpen) + std::string(line.substr(kMarkerOpen.size()));
      const auto close = std::ranges::find(lines.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                                           lines.end(), std::string_view(end));
      i = close == lines.end() ? i : static_cast<std::size_t>(close - lines.begin());
      continue;
    }
    out.emplace_back(i + 1, line);
  }
  return out;
}

// A text with its <!-- --> comments and {{slot:...}} / {{check:...}} markers made spaces and
// each [text](target) that is a link as a reader sees one (shown_link) left as its text: what a
// reader reads. In a code span, or after an escaped "\[", the text is read as it stands.
std::string readable(std::string_view text) {
  std::string out;
  bool code = false;
  std::size_t at = 0;
  while (at < text.size()) {
    const std::string_view rest = text.substr(at);
    const bool comment = rest.starts_with("<!--");
    const bool marker = rest.starts_with("{{slot:") || rest.starts_with("{{check:");
    std::size_t end = std::string_view::npos;
    if (comment) {
      end = text.find("-->", at + 4);
    } else if (marker) {
      end = text.find("}}", at);
    }
    if ((comment || marker) && end != std::string_view::npos) {
      out += ' ';
      at = end + (comment ? 3U : 2U);
      continue;
    }
    if (text[at] == '[') {
      const InlineLink link = shown_link(text, at, code, true);
      const std::size_t close = link.close;
      const std::size_t target_end = link.end;
      if (target_end != std::string_view::npos) {
        out += text.substr(at + 1, close - at - 1);
        at = target_end + 1;
        continue;
      }
    }
    code = code != (text[at] == '`');
    out += text[at];
    ++at;
  }
  return out;
}

bool is_word_char(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

// The page's hand-written words: prose lines and headings; table rows are not counted.
WordCounts page_words(std::string_view page) {
  WordCounts out;
  for (auto [number, line] : hand_lines(page)) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
      line.remove_prefix(1);
    }
    if (line.empty() || line.starts_with('|')) {
      continue;
    }
    if (line.starts_with('#')) {
      out.headings += word_count(line.substr(std::min(line.find_first_not_of('#'), line.size())));
    } else {
      out.prose += word_count(line);
    }
  }
  return out;
}

// One row of results/writeup-figures.csv.
struct Figure {
  std::size_t row = 0;  // its line in the csv
  std::string page;
  std::size_t line = 0;
  std::string text;
  std::string kind;
  std::string file;
  std::string cells;
};

// The pages a figure may be on, and the text of each line a figure is checked against: the hand
// lines of WRITEUP.md and README.md, and the text fields of the two missed tables, by the line of
// the csv they are on.
using PageLines = HandLines;

PageLines page_lines(const WriteupInputs& inputs) {
  PageLines out;
  for (const auto& [number, line] : hand_lines(inputs.page)) {
    out["WRITEUP.md"][number] = std::string(line);
  }
  for (const auto& [number, line] : hand_lines(inputs.readme)) {
    out["README.md"][number] = std::string(line);
  }
  if (const auto why = read_table(inputs.why, kWhyHeader, "results/missed-why.csv")) {
    for (const auto& [line, f] : why->rows) {
      out["results/missed-why.csv"][line] = f[5];
    }
  }
  if (const auto groups = read_table(inputs.groups, kGroupsHeader, "results/missed-groups.csv")) {
    for (const auto& [line, f] : groups->rows) {
      out["results/missed-groups.csv"][line] = f[1] + " " + f[2];
    }
  }
  return out;
}

std::optional<double> number(std::string_view text) {
  std::string plain;
  for (const char c : text) {
    if (c != ',') {
      plain += c;
    }
  }
  char* end = nullptr;
  const double value = std::strtod(plain.c_str(), &end);
  if (plain.empty() || end != plain.c_str() + plain.size() || !std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

// `value` written as `text` is: its decimals, its exponent form, its thousands commas.
std::string as_written(double value, std::string_view text) {
  value = std::fabs(value);
  const std::size_t e = text.find('e');
  const std::string_view mantissa = text.substr(0, e);
  const std::size_t dot = mantissa.find('.');
  const int decimals =
      dot == std::string_view::npos ? 0 : static_cast<int>(mantissa.size() - dot - 1);
  std::array<char, 64> buffer{};
  if (e != std::string_view::npos) {
    std::snprintf(buffer.data(), buffer.size(), "%.*e", decimals, value);
    const std::string out(buffer.data());
    const std::size_t x = out.find('e');
    std::string exponent = out.substr(x + 1);
    const bool negative = exponent.starts_with('-');
    exponent.erase(0, 1);
    exponent.erase(0, std::min(exponent.find_first_not_of('0'), exponent.size() - 1));
    return out.substr(0, x + 1) + (negative ? "-" : "") + exponent;
  }
  std::snprintf(buffer.data(), buffer.size(), "%.*f", decimals, value);
  std::string out(buffer.data());
  if (!text.contains(',')) {
    return out;
  }
  const std::size_t point = std::min(out.find('.'), out.size());
  for (std::size_t at = point; at > 3; at -= 3) {
    out.insert(at - 3, ",");
  }
  return out;
}

std::expected<JsonValue, std::string> benchmark_json(const ResultsFile& file) {
  const ResultsSection* section = file.section(kBenchmarkSection);
  if (section == nullptr) {
    return std::unexpected(std::string("the file has no benchmark JSON"));
  }
  auto json = parse_json(section->body);
  if (!json) {
    return std::unexpected("benchmark JSON: " + json.error());
  }
  return json;
}

std::expected<double, std::string> mean_ns(const ResultsFile& file, std::string_view name) {
  const auto json = benchmark_json(file);
  if (!json) {
    return std::unexpected(json.error());
  }
  const auto mean = benchmark_mean_time(*json, name);
  if (!mean) {
    return std::unexpected(mean.error());
  }
  const auto ns = number(*mean);
  if (!ns) {
    return std::unexpected("the time of " + std::string(name) + " is not a number");
  }
  return *ns;
}

std::vector<std::string> parts_of(std::string_view cells) {
  std::vector<std::string> out(1);
  for (const char c : cells) {
    if (c == ';') {
      out.emplace_back();
    } else {
      out.back() += c;
    }
  }
  return out;
}

std::expected<std::string, std::string> report_cell(const ResultsFile& file,
                                                    const std::vector<std::string>& parts) {
  const auto tables = read_report(file);
  if (!tables) {
    return std::unexpected(tables.error().detail);
  }
  const auto table = std::ranges::find(*tables, parts[0], &ReportTable::name);
  const ReportRow* row = table == tables->end() ? nullptr : table->row(parts[1]);
  const auto column = table == tables->end() ? std::nullopt : table->column(parts[2]);
  if (row == nullptr || !column) {
    return std::unexpected("no cell " + parts[0] + ";" + parts[1] + ";" + parts[2]);
  }
  return row->cells.at(*column);
}

std::expected<std::string, std::string> workload_field(const ResultsFile& file,
                                                       const std::vector<std::string>& parts) {
  const auto workloads = read_aad_workloads(file);
  if (!workloads) {
    return std::unexpected(workloads.error());
  }
  for (const AadWorkload& w : *workloads) {
    const auto name = w.fields.find("workload");
    const auto field = w.fields.find(parts[1]);
    if (name != w.fields.end() && name->second == parts[0] && field != w.fields.end()) {
      return field->second;
    }
  }
  return std::string();
}

// What a cell or field figure's file says, as text: a number rounded as `text` is written, or a
// value to match as it is.
std::expected<std::string, std::string> recorded_figure(const Figure& f, const ResultsFile& file,
                                                        const std::vector<std::string>& parts) {
  std::expected<std::string, std::string> value;
  if (f.kind == "cell" && parts.size() == 3) {
    value = report_cell(file, parts);
  } else if (f.kind == "field" && parts.size() == 1) {
    value = std::string(file.value(parts[0]).value_or(""));
  } else if (f.kind == "field" && parts.size() == 2) {
    value = workload_field(file, parts);
  } else {
    return std::unexpected("cells " + f.cells + " do not fit the kind " + f.kind);
  }
  if (!value || value->empty()) {
    return std::unexpected(value ? "no value for " + f.cells : value.error());
  }
  const auto n = number(*value);
  return n ? as_written(*n, f.text) : *value;
}

// What a figure's file says, as text: a number rounded as `text` is written, or a value to
// match as it is.
std::expected<std::string, std::string> read_figure(const Figure& f, const ResultsFile& file) {
  const std::vector<std::string> parts = parts_of(f.cells);
  if (f.kind == "ratio" && parts.size() == 2) {
    const auto a = mean_ns(file, parts[0]);
    const auto b = mean_ns(file, parts[1]);
    if (!a || !b) {
      return std::unexpected(!a ? a.error() : b.error());
    }
    return as_written(*a / *b, f.text);
  }
  if (f.kind == "time_ms" && parts.size() == 1) {
    const auto a = mean_ns(file, parts[0]);
    if (!a) {
      return std::unexpected(a.error());
    }
    return as_written(*a / 1e6, f.text);
  }
  if (f.kind == "cv" && parts.size() == 1) {
    const auto json = benchmark_json(file);
    const auto cv =
        json.and_then([&parts](const JsonValue& j) { return benchmark_cv(j, parts[0]); });
    if (!cv) {
      return std::unexpected(cv.error());
    }
    if (!cv->has_value()) {
      return std::unexpected(parts[0] + " has no cv aggregate");
    }
    return as_written(**cv * 100.0, f.text);
  }
  return recorded_figure(f, file, parts);
}

// The mark "(unsteady, cv X.X%)" of each row a ratio or time_ms figure reads whose cv in the file
// is at or above kUnsteadyCv, each mark once; none for another kind.
std::expected<std::vector<std::string>, std::string> unsteady_marks(const Figure& f,
                                                                    const ResultsFile& file) {
  std::vector<std::string> out;
  if (f.kind != "ratio" && f.kind != "time_ms") {
    return out;
  }
  const auto json = benchmark_json(file);
  if (!json) {
    return std::unexpected(json.error());
  }
  for (const std::string& name : parts_of(f.cells)) {
    const auto cv = benchmark_cv(*json, name);
    if (!cv) {
      return std::unexpected(cv.error());
    }
    const std::string words = unsteady_words(*cv);
    if (!words.empty() && std::ranges::find(out, "(" + words + ")") == out.end()) {
      out.push_back("(" + words + ")");
    }
  }
  return out;
}

constexpr std::string_view kMarkOpen = "(unsteady, cv ";

// Whether `text` at `at` of `line` is a number of its own: no letter, digit or '.' before it, and
// after it no letter or digit, nor a '.' or ',' followed by a digit.
bool whole_number_at(std::string_view line, std::size_t at, std::size_t size) {
  const std::size_t end = at + size;
  const bool before = at > 0 && (is_word_char(line[at - 1]) || line[at - 1] == '.');
  const bool digit_after = end + 1 < line.size() && line[end + 1] >= '0' && line[end + 1] <= '9';
  const bool after = end < line.size() && (is_word_char(line[end]) ||
                                           ((line[end] == '.' || line[end] == ',') && digit_after));
  return !before && !after;
}

// The marks "(unsteady, cv ...)" that follow one another from `at` of `line`, spaces between.
std::vector<std::string_view> marks_from(std::string_view line, std::size_t at) {
  std::vector<std::string_view> out;
  while (at < line.size() && line.substr(at).starts_with(kMarkOpen)) {
    const std::size_t close = line.find(')', at);
    if (close == std::string_view::npos) {
      break;
    }
    out.push_back(line.substr(at, close + 1 - at));
    at = line.find_first_not_of(' ', close + 1);
  }
  return out;
}

// Where the first mark "(unsteady, cv " after `after` of `line` opens, if it stands in the same
// table cell: npos if there is none, or if a '|' (a table's cell boundary) stands between.
std::size_t mark_in_cell(std::string_view line, std::size_t after) {
  const std::size_t open = line.find(kMarkOpen, after);
  return open == std::string_view::npos || line.substr(after, open - after).contains('|')
             ? std::string_view::npos
             : open;
}

// What the figure `text` lacks on `line` to carry `marks` (empty if nothing), and where on the
// line each of `marks` stands after it (`asked`).
struct MarkPlaces {
  std::string missing;
  std::vector<std::size_t> asked;
};

// At each place the line gives the figure `text` as a number of its own, it is followed, in its
// own table cell, by words that hold no other number, then by marks that follow one another with
// spaces between, `marks` among them. Nothing is missing if every place carries every mark, or if
// `marks` is empty.
MarkPlaces missing_mark(std::string_view line, std::string_view text,
                        const std::vector<std::string>& marks) {
  MarkPlaces out;
  bool placed = false;
  for (std::size_t at = line.find(text); !marks.empty() && at != std::string_view::npos;
       at = line.find(text, at + 1)) {
    if (!whole_number_at(line, at, text.size())) {
      continue;
    }
    placed = true;
    const std::size_t after = at + text.size();
    const std::size_t open = mark_in_cell(line, after);
    const std::vector<std::string_view> given =
        open == std::string_view::npos || !numbers_of(line.substr(after, open - after)).empty()
            ? std::vector<std::string_view>{}
            : marks_from(line, open);
    for (const std::string& mark : marks) {
      const auto found = std::ranges::find(given, std::string_view(mark));
      if (found == given.end()) {
        out.missing = "the mark " + mark + " after it in its cell, with no other number between";
        return out;
      }
      out.asked.push_back(static_cast<std::size_t>(found->data() - line.data()));
    }
  }
  if (!placed && !marks.empty()) {
    out.missing = "as a number of its own";
  }
  return out;
}

std::expected<std::vector<Figure>, std::string> read_figures(
    std::string_view text, std::string_view path = "results/writeup-figures.csv") {
  auto table = read_table(text, kFiguresHeader, path);
  if (!table) {
    return std::unexpected(table.error());
  }
  std::vector<Figure> out;
  for (const auto& [row, f] : table->rows) {
    const auto line = number(f[1]);
    if (!line || *line < 1 || *line != std::floor(*line)) {
      return std::unexpected(std::string(path) + ": line " + std::to_string(row) + ": the line " +
                             f[1] + " is not a line number");
    }
    out.push_back({.row = row,
                   .page = f[0],
                   .line = static_cast<std::size_t>(*line),
                   .text = f[2],
                   .kind = f[3],
                   .file = f[4],
                   .cells = f[5]});
  }
  return out;
}

// Each figure's value against the file it names, or its reason if it is a literal.
std::expected<void, std::string> check_figure_value(
    const Figure& f, std::string_view benchmarks,
    const std::map<std::string, std::string, std::less<>>& files, const std::string& where) {
  if (f.kind == "literal") {
    if (!f.file.empty() || f.cells.empty()) {
      return std::unexpected(where + "a literal names no file and says why in its cells");
    }
    return {};
  }
  if (f.kind == "heading") {
    const auto heading = target_heading(benchmarks, f.cells);
    const auto said = heading ? numbers_of(*heading) : std::vector<std::string>{};
    if (f.file != "BENCHMARKS.md" || std::ranges::find(said, f.text) == said.end()) {
      return std::unexpected(where + f.text + " is not a number of the heading of " + f.cells +
                             " in BENCHMARKS.md");
    }
    return {};
  }
  if (("/" + f.file).contains("/replaced/")) {
    return std::unexpected(where + f.file +
                           " lies under a replaced/ folder, and no figure is read from a file "
                           "there");
  }
  const auto text = files.find(f.file);
  if (text == files.end()) {
    return std::unexpected(where + f.file + " is not a results file of the tree");
  }
  const auto file = parse_results_file(text->second);
  if (!file) {
    return std::unexpected(where + f.file + ": " + file.error());
  }
  const auto read = read_figure(f, *file);
  if (!read) {
    return std::unexpected(where + f.file + ": " + read.error());
  }
  if (*read != f.text) {
    return std::unexpected(where + f.text + " is written, and " + f.file + " gives " + *read);
  }
  return {};
}

// A ratio or time_ms figure (check_figure_value has read it) that reads the times of an unsteady
// row carries the row's mark on `line`, its line as a reader reads it (missing_mark). Gives where
// on the line the marks it asks for stand.
std::expected<std::vector<std::size_t>, std::string> check_marked(
    const Figure& f, const std::map<std::string, std::string, std::less<>>& files,
    const std::string& where, std::string_view line) {
  const auto text = files.find(f.file);
  if ((f.kind != "ratio" && f.kind != "time_ms") || text == files.end()) {
    return {};
  }
  const auto marks = parse_results_file(text->second).and_then([&f](const ResultsFile& file) {
    return unsteady_marks(f, file);
  });
  if (!marks) {
    return std::unexpected(where + f.file + ": " + marks.error());
  }
  MarkPlaces places = missing_mark(line, f.text, *marks);
  if (!places.missing.empty()) {
    return std::unexpected(where + f.text + " reads an unsteady row of " + f.file + ", and line " +
                           std::to_string(f.line) + " of " + f.page + " does not give it " +
                           places.missing);
  }
  return std::move(places.asked);
}

// Every mark "(unsteady, cv " on the lines `lines` (as a reader reads them) stands where a row
// asks for it (`asked`, by page and line: check_marked); refused otherwise, with its line.
std::expected<void, std::string> check_unasked(
    const PageLines& lines,
    const std::map<std::pair<std::string, std::size_t>, std::vector<std::size_t>>& asked) {
  for (const auto& [page, by_line] : lines) {
    for (const auto& [number, text] : by_line) {
      const std::string line = readable(text);
      const auto marks = asked.find({page, number});
      for (std::size_t at = line.find(kMarkOpen); at != std::string::npos;
           at = line.find(kMarkOpen, at + 1)) {
        if (marks == asked.end() || std::ranges::find(marks->second, at) == marks->second.end()) {
          return std::unexpected(
              page + ": line " + std::to_string(number) + ": the mark " +
              line.substr(at, line.find(')', at) + 1 - at) +
              " stands where no row of results/writeup-figures.csv asks for it: after a "
              "figure that a ratio or time_ms row reads from an unsteady row with that cv");
        }
      }
    }
  }
  return {};
}

// Every number of a checked line (README.md's aside) is in the text of a row for that line.
std::expected<void, std::string> check_lines_covered(const std::vector<Figure>& figures,
                                                     const PageLines& lines) {
  for (const auto& [page, by_line] : lines) {
    if (page == "README.md") {
      continue;  // its figures are checked where a row names them; its other numbers are not
    }
    for (const auto& [number, text] : by_line) {
      for (const std::string& n : numbers_of(readable(text))) {
        const bool covered = std::ranges::any_of(figures, [&](const Figure& f) {
          const auto said = numbers_of(f.text);
          return f.page == page && f.line == number && std::ranges::find(said, n) != said.end();
        });
        if (!covered) {
          std::string why = page;
          why += ": line ";
          why += std::to_string(number);
          why += ": ";
          why += n;
          why += " is in no row of results/writeup-figures.csv for that line";
          return std::unexpected(why);
        }
      }
    }
  }
  return {};
}

constexpr std::string_view kUnchanged = "rerun_unchanged";
constexpr std::string_view kMathFile = "simd-math-";  // a file of one row: a kernel's own

// The summary of registered run 5 on the host of a results file directly in its folder, or that is
// the summary itself, or nothing.
std::optional<std::string> summary_beside(std::string_view path) {
  constexpr std::string_view kResults = "results/";
  constexpr std::string_view kName = "records/simd-rerun-summary.txt";
  if (!path.starts_with(kResults)) {
    return std::nullopt;
  }
  const std::size_t host = path.find('/', kResults.size());
  if (host == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view rest = path.substr(host + 1);
  if (rest.contains('/') && rest != kName) {
    return std::nullopt;
  }
  return std::string(path.substr(0, host + 1)) + std::string(kName);
}

// The widest lanes' row of rerun_unchanged among "<prefix>lanes-<n>.time", or empty.
std::string widest_time(const ReportTable& unchanged, const std::string& prefix) {
  constexpr std::string_view kTime = ".time";
  std::string out;
  double widest = 1;
  for (const ReportRow& row : unchanged.rows) {
    const std::string_view key = row.key;
    if (!key.starts_with(prefix + "lanes-") || !key.ends_with(kTime)) {
      continue;
    }
    const std::size_t at = prefix.size() + std::string_view("lanes-").size();
    const auto n = number(key.substr(at, key.size() - kTime.size() - at));
    if (n && *n > widest) {
      widest = *n;
      out = row.key;
    }
  }
  return out;
}

// The rows of rerun_unchanged that a ratio of the summary's tables of SIMD-1 is of: a form over the
// widest lanes.
std::vector<std::string> ratio_reads(const ReportTable& unchanged, const std::string& table,
                                     const std::string& key, const std::string& column) {
  constexpr std::string_view kOver = "over_";
  if (!column.starts_with(kOver)) {
    return {};
  }
  if (table == "rerun_simd1") {
    std::string form = column.substr(kOver.size());
    std::ranges::replace(form, '_', '-');
    const std::string kernel = "simd-math." + key + "-";
    return {kernel + form + ".time", widest_time(unchanged, kernel)};
  }
  if (table != "rerun_simd1_pricing") {
    return {};
  }
  std::vector<std::string> out = {widest_time(unchanged, key + ".")};
  if (column == "over_lanes_1") {
    out.push_back(key + ".lanes-1.time");
  } else if (column == "over_scalar_as_built") {
    out.push_back(key + ".scalar.time");
  }
  return out;
}

// The figures of rerun_unchanged ("<row>.time" or "<row>.cycles") a cell of the summary is read
// from: a row's own time or cycles, a margin's or a verdict's row, and the two rows of a ratio of
// SIMD-1. A name rerun_unchanged does not hold is of a row whose code changed.
std::vector<std::string> cell_reads(const std::vector<ReportTable>& tables,
                                    const ReportTable& unchanged,
                                    const std::vector<std::string>& parts) {
  const std::string& table = parts[0];
  const std::string& key = parts[1];
  const std::string& column = parts[2];
  if (table == kUnchanged && column == "new") {
    return {key};
  }
  if (table == "rerun_rows" && (column == "mean" || column == "cycles")) {
    return {key + (column == "mean" ? ".time" : ".cycles")};
  }
  if (table == "rerun_verdicts" && key == "RNG-1" && column == "plain") {
    return {"simd-math-philox-plain.cycles"};
  }
  if (table == "rerun_margins" && (column == "measured" || column == "gap" || column == "times")) {
    const auto margins = std::ranges::find(tables, table, &ReportTable::name);
    const ReportRow* row = margins == tables.end() ? nullptr : margins->row(key);
    const auto at = margins == tables.end() ? std::nullopt : margins->column("row");
    return row == nullptr || !at ? std::vector<std::string>{}
                                 : std::vector<std::string>{row->cells.at(*at)};
  }
  return ratio_reads(unchanged, table, key, column);
}

// The figures of rerun_unchanged a figure of the page is read from (cell_reads), or, for one read
// from the rows of a results file of the run, the times of those rows.
std::vector<std::string> unchanged_reads(const Figure& f, const std::vector<ReportTable>& tables,
                                         const ReportTable& unchanged) {
  const std::vector<std::string> parts = parts_of(f.cells);
  if (f.kind == "cell") {
    return parts.size() == 3 && f.file.ends_with("/simd-rerun-summary.txt")
               ? cell_reads(tables, unchanged, parts)
               : std::vector<std::string>{};
  }
  std::vector<std::string> out;
  if (f.kind != "time_ms" && f.kind != "ratio") {
    return out;
  }
  const std::string name = f.file.substr(f.file.rfind('/') + 1);
  for (const std::string& row : parts) {
    // a kernel's own file names its row by its step; the unfiltered file's name goes on with a
    // stamp
    const bool own = name.starts_with(kMathFile) &&
                     name.find_first_of("0123456789", kMathFile.size()) != kMathFile.size();
    out.push_back((own ? name.substr(0, name.rfind('-')) : row) + ".time");
  }
  return out;
}

// One figure of rerun_unchanged outside its band: the difference as the summary prints it, without
// its sign, and "above" or "below".
struct OutsideBand {
  std::string size;
  std::string way;
  std::string band;
};

std::optional<OutsideBand> outside_band(const ReportTable& unchanged, const std::string& key) {
  const ReportRow* row = unchanged.row(key);
  const auto cell = [&unchanged, row](std::string_view column) {
    const auto at = unchanged.column(column);
    return row == nullptr || !at ? std::string() : row->cells.at(*at);
  };
  if (cell("result") != "outside") {
    return std::nullopt;
  }
  const std::string said = cell("difference");
  const bool below = said.starts_with('-');
  return OutsideBand{
      .size = said.substr(below ? 1 : 0), .way = below ? "below" : "above", .band = cell("band")};
}

// A figure read from a row of registered run 5 whose code did not change, and whose time or cycles
// fell outside the band registered for it, says so where it is read: its line gives the difference
// as the summary prints it, then "above" or "below" within the same clause, and the band, and a row
// of the figures table reads that difference from the summary's rerun_unchanged. Whether the
// difference helps or hurts is no part of it.
std::expected<void, std::string> check_outside_said(
    const std::vector<Figure>& figures, const HandLines& lines, std::string_view csv_path,
    const std::map<std::string, std::string, std::less<>>& files) {
  const auto unsaid = [csv_path](const Figure& f, const std::string& key, const OutsideBand& out,
                                 const std::string& cells) {
    return std::unexpected(std::string(csv_path) + ": line " + std::to_string(f.row) + ": " +
                           f.text + " reads " + key + ", which is " + out.size + " " + out.way +
                           " the figure published before, outside its band of " + out.band +
                           ", and line " + std::to_string(f.line) + " of " + f.page +
                           " does not say so (\"" + out.size + " " + out.way + "\", read from " +
                           cells + ", and \"band of " + out.band + "\")");
  };
  std::map<std::string, std::vector<ReportTable>, std::less<>> summaries;
  for (const Figure& f : figures) {
    const std::string path = summary_beside(f.file).value_or(std::string());
    const auto text = files.find(path);
    if (text == files.end()) {
      continue;
    }
    auto held = summaries.find(path);
    if (held == summaries.end()) {
      const auto file = parse_results_file(text->second);
      auto tables = file ? read_report(*file).value_or(std::vector<ReportTable>{})
                         : std::vector<ReportTable>{};
      held = summaries.emplace(path, std::move(tables)).first;
    }
    const std::vector<ReportTable>& tables = held->second;
    const auto unchanged = std::ranges::find(tables, kUnchanged, &ReportTable::name);
    if (unchanged == tables.end()) {
      continue;
    }
    for (const std::string& key : unchanged_reads(f, tables, *unchanged)) {
      const auto out = outside_band(*unchanged, key);
      if (!out) {
        continue;
      }
      const std::string cells = std::string(kUnchanged) + ";" + key + ";difference";
      const std::string line = readable(lines.at(f.page).at(f.line));
      const bool said = std::ranges::any_of(figures, [&](const Figure& d) {
        const std::size_t at = line.find(d.text + " " + out->way);
        return d.page == f.page && d.line == f.line && d.file == path && d.cells == cells &&
               at != std::string::npos;
      });
      if (!said || !line.contains("band of " + out->band)) {
        return unsaid(f, key, *out, cells);
      }
    }
  }
  return {};
}

// Every number of a checked line is in the text of a row for that line, every row's text is on
// its line, and each row reads as written from what it names.
std::expected<void, std::string> check_figures(const WriteupInputs& inputs) {
  const auto figures = read_figures(inputs.figures);
  if (!figures) {
    return std::unexpected(figures.error());
  }
  const PageLines lines = page_lines(inputs);
  if (auto covered = check_lines_covered(*figures, lines); !covered) {
    return covered;
  }
  std::map<std::pair<std::string, std::size_t>, std::vector<std::size_t>> asked;
  for (const Figure& f : *figures) {
    const std::string where = "results/writeup-figures.csv: line " + std::to_string(f.row) + ": ";
    const auto page = lines.find(f.page);
    const auto line = page == lines.end() ? std::map<std::size_t, std::string>::const_iterator{}
                                          : page->second.find(f.line);
    if (page == lines.end() || line == page->second.end()) {
      return std::unexpected(where + f.page + " has no hand-written line " +
                             std::to_string(f.line));
    }
    if (f.text.empty() || !readable(line->second).contains(f.text)) {
      return std::unexpected(where + "\"" + f.text + "\" is not on line " + std::to_string(f.line) +
                             " of " + f.page);
    }
    if (auto value = check_figure_value(f, inputs.benchmarks, inputs.files, where); !value) {
      return value;
    }
    const auto marked = check_marked(f, inputs.files, where, readable(line->second));
    if (!marked) {
      return std::unexpected(marked.error());
    }
    std::ranges::copy(marked.value_or(std::vector<std::size_t>{}),
                      std::back_inserter(asked[{f.page, f.line}]));
  }
  if (auto said = check_windows_said(inputs.figures, "results/writeup-figures.csv", lines,
                                     inputs.docs.windows, inputs.files);
      !said) {
    return said;
  }
  if (auto said = check_outside_said(*figures, lines, "results/writeup-figures.csv", inputs.files);
      !said) {
    return said;
  }
  return check_unasked(lines, asked);
}

// The dates of the windows one line reads, by their start.
using Dates = std::vector<std::string>;

// What a line reads of registered run 5: the date of each window its files are of, by host and by
// the window's place; and the dates of each row of a summary it reads that gives its own.
struct WindowsRead {
  std::map<std::string, std::map<std::size_t, std::string>, std::less<>> files;
  std::set<Dates> rows;

  void add(const RunWindowReads::File& file) { files[file.host].emplace(file.window, file.date); }
};

// Whether a row `key` of a summary's table is of `step`: the step's name, or a kernel's without
// "simd-math-", alone or before a '.'.
bool row_of_step(std::string_view key, std::string_view step) {
  constexpr std::string_view kMath = "simd-math-";
  const auto named = [key](std::string_view name) {
    return !name.empty() && key.starts_with(name) &&
           (key.size() == name.size() || key[name.size()] == '.');
  };
  return named(step) || (step.starts_with(kMath) && named(step.substr(kMath.size())));
}

// The dates a summary's row gives: those of its column windows, or, in the table of the windows,
// its two; none where the row reads one window.
Dates dates_given(const ResultsFile& summary, const std::string& table, const std::string& key) {
  constexpr std::string_view kDifferent = "different-windows:";
  Dates out;
  if (table == "rerun_windows") {
    for (const std::string column : {"first_window", "later_window"}) {
      out.push_back(report_cell(summary, {table, key, column}).value_or(""));
    }
    return out;
  }
  const std::string said = report_cell(summary, {table, key, "windows"}).value_or("");
  if (said.starts_with(kDifferent)) {
    std::string_view rest = std::string_view(said).substr(kDifferent.size());
    for (std::size_t plus = rest.find('+'); plus != std::string_view::npos; plus = rest.find('+')) {
      out.emplace_back(rest.substr(0, plus));
      rest.remove_prefix(plus + 1);
    }
    out.emplace_back(rest);
  }
  return out;
}

// A column of a summary's table whose cells read one step though their row reads two: the step is
// the one the row's cell `named` names, a kernel's without "simd-math-", or, with `named` empty,
// the row's key and `suffix`.
struct OneStepColumn {
  std::string_view table;
  std::string_view column;
  std::string_view named;
  std::string_view suffix;
};

constexpr std::string_view kOffStep = "-scalar-vectorisers-off";
constexpr auto kOneStepColumns = std::to_array<OneStepColumn>({
    {.table = "rerun_simd1_pricing", .column = "over_scalar_as_built", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing", .column = "over_lanes_1", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing", .column = "cv_scalar_as_built", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing", .column = "cv_lanes_1", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing", .column = "cv_widest", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing", .column = "file", .named = "", .suffix = ""},
    {.table = "rerun_simd1_pricing",
     .column = "cv_scalar_vectorisers_off",
     .named = "",
     .suffix = kOffStep},
    {.table = "rerun_simd1_pricing", .column = "second_file", .named = "", .suffix = kOffStep},
    {.table = "rerun_vectorisers_off", .column = "as_built", .named = "", .suffix = ""},
    {.table = "rerun_vectorisers_off", .column = "cv_as_built", .named = "", .suffix = ""},
    {.table = "rerun_vectorisers_off",
     .column = "vectorisers_off",
     .named = "",
     .suffix = kOffStep},
    {.table = "rerun_vectorisers_off",
     .column = "cv_vectorisers_off",
     .named = "",
     .suffix = kOffStep},
    {.table = "rerun_vectorisers_off", .column = "file", .named = "", .suffix = kOffStep},
    {.table = "rerun_forms_predicted", .column = "a", .named = "a_row", .suffix = ""},
    {.table = "rerun_forms_predicted", .column = "cv_a", .named = "a_row", .suffix = ""},
    {.table = "rerun_forms_predicted", .column = "b", .named = "b_row", .suffix = ""},
    {.table = "rerun_forms_predicted", .column = "cv_b", .named = "b_row", .suffix = ""},
});

// The step a cell of a summary's table reads alone, or nothing for one that reads its whole row. A
// verdict's target, its unit and what the compiler's record says of its loops are of no step: "".
std::optional<std::string> one_step(const ResultsFile& summary,
                                    const std::vector<std::string>& parts) {
  for (const OneStepColumn& c : kOneStepColumns) {
    if (c.table != parts[0] || c.column != parts[2]) {
      continue;
    }
    return c.named.empty()
               ? parts[1] + std::string(c.suffix)
               : report_cell(summary, {parts[0], parts[1], std::string(c.named)}).value_or("");
  }
  if (parts[0] != "rerun_verdicts" || (parts[1] != "RNG-4" && parts[1] != "RNG-1")) {
    return std::nullopt;
  }
  const std::string kernel = parts[1] == "RNG-4" ? "inverse-normal-" : "philox-";
  for (const std::string form : {"novec", "plain"}) {
    if (parts[2] == form || parts[2] == "cv_" + form || parts[2] == form + "_side") {
      return kernel + form;
    }
  }
  const bool of_both = parts[2] == "verdict" || parts[2] == "straddle" || parts[2] == "unsteady";
  return of_both ? std::nullopt : std::optional<std::string>("");
}

// What a cell row of a figures table reads of the summary of `host`: nothing of a compiler's
// record, which is of a build and serves every window of it; the step of a cell that reads one;
// else the row's own dates, or the step or the file the row is of.
void read_summary_row(const ResultsFile& summary, const std::string& host,
                      const std::vector<std::string>& parts, const RunWindowReads& windows,
                      WindowsRead& read) {
  if (parts[0].starts_with("rerun_record")) {
    return;
  }
  const auto step = one_step(summary, parts);
  if (Dates dates = dates_given(summary, parts[0], parts[1]); !step && !dates.empty()) {
    read.rows.insert(std::move(dates));
    return;
  }
  const std::string key = step.value_or(parts[1]);
  const std::string named =
      step ? "" : report_cell(summary, {parts[0], parts[1], "file"}).value_or("");
  for (const auto& [path, file] : windows.files) {
    const bool by_name = !named.empty() && path.ends_with("/" + named);
    if (file.host == host && !file.step.empty() && (by_name || row_of_step(key, file.step))) {
      read.add(file);
    }
  }
}

void read_figure_row(const Figure& f, const RunWindowReads& windows,
                     const std::map<std::string, std::string, std::less<>>& files,
                     WindowsRead& read) {
  if (const auto file = windows.files.find(f.file); file != windows.files.end()) {
    read.add(file->second);
  }
  const auto host = windows.summaries.find(f.file);
  const auto text = files.find(f.file);
  const std::vector<std::string> parts = parts_of(f.cells);
  if (host == windows.summaries.end() || text == files.end() || parts.size() != 3) {
    return;
  }
  if (const auto summary = parse_results_file(text->second)) {
    read_summary_row(*summary, host->second, parts, windows, read);
  }
}

// The dates the line must give: of each host whose files it reads are of two windows or more, and
// of each summary row that gives its own, but for those another of them holds.
std::vector<Dates> dates_to_say(const WindowsRead& read) {
  std::set<Dates> all = read.rows;
  for (const auto& [host, by_window] : read.files) {
    Dates dates;
    for (const auto& [window, date] : by_window) {
      dates.push_back(date);
    }
    if (dates.size() > 1) {
      all.insert(std::move(dates));
    }
  }
  std::vector<Dates> out;
  std::ranges::copy_if(all, std::back_inserter(out), [&all](const Dates& some) {
    return std::ranges::none_of(all, [&some](const Dates& others) {
      return others != some && std::ranges::includes(others, some);
    });
  });
  return out;
}

// Refuses a line, `seen` as a reader sees it, that reads different windows and lacks the words.
std::expected<void, std::string> says_windows(const std::string& page, std::size_t number,
                                              std::string_view seen, const WindowsRead& read) {
  for (const Dates& dates : dates_to_say(read)) {
    const std::string words = windows_words(dates);
    if (!seen.contains(words)) {
      std::string why = page;
      why.append(": line ").append(std::to_string(number));
      why.append(" reads rows of registered run 5 of different windows and does not say so: ");
      return std::unexpected(why.append("it needs the words \"").append(words).append("\""));
    }
  }
  return {};
}

// Whether a line of a page goes on from the one above it: neither is blank, a heading, a table row,
// a code fence, a comment or a marker of its own, and it opens no list item.
bool goes_on(std::string_view above, std::string_view line) {
  const auto body = [](std::string_view text) {
    return text.substr(std::min(text.find_first_not_of(" \t"), text.size()));
  };
  const auto alone = [](std::string_view text) {
    return text.empty() || text.starts_with('#') || text.starts_with('|') ||
           text.starts_with("```") || text.starts_with("<!--");
  };
  const std::string_view text = body(line);
  const std::size_t digits = std::min(text.find_first_not_of("0123456789"), text.size());
  const bool item = text.starts_with("- ") || text.starts_with("* ") || text.starts_with("+ ") ||
                    (digits > 0 && text.substr(digits).starts_with(". "));
  return !alone(body(above)) && !alone(text) && !item;
}

// The first line of the paragraph or list item each line of a page is of, by number. A line of a
// table's text field (a page that is no .md file) is its own.
std::map<std::size_t, std::size_t> first_lines(std::string_view page,
                                               const std::map<std::size_t, std::string>& lines) {
  std::map<std::size_t, std::size_t> out;
  for (const auto& [number, text] : lines) {
    const auto above = lines.find(number - 1);
    const bool on = page.ends_with(".md") && above != lines.end() && goes_on(above->second, text);
    out[number] = on ? out.at(number - 1) : number;
  }
  return out;
}

// check_windows_said on one page, `by_line` its lines by number.
std::expected<void, std::string> check_page_says_windows(
    const std::string& page, const std::map<std::size_t, std::string>& by_line,
    const std::vector<Figure>& figures, const RunWindowReads& windows,
    const std::map<std::string, std::string, std::less<>>& files) {
  const std::map<std::size_t, std::size_t> first = first_lines(page, by_line);
  std::map<std::size_t, WindowsRead> read;
  std::map<std::size_t, std::string> texts;
  for (const Figure& f : figures) {
    if (const auto at = first.find(f.line); f.page == page && at != first.end()) {
      read_figure_row(f, windows, files, read[at->second]);
    }
  }
  for (const auto& [number, text] : by_line) {
    std::string& whole = texts[first.at(number)];
    whole.append(whole.empty() ? "" : " ");
    whole.append(text, std::min(text.find_first_not_of(' '), text.size()));
    for (const auto& [path, file] : windows.files) {
      if (text.contains(path.substr(path.rfind('/') + 1))) {
        read[first.at(number)].add(file);
      }
    }
  }
  for (const auto& [number, here] : read) {
    if (auto said = says_windows(page, number, seen_text(texts.at(number)), here); !said) {
      return said;
    }
  }
  return {};
}

}  // namespace

std::string seen_text(std::string_view text) {
  std::string out = readable(text);
  out.resize(std::min(out.find("<!--"), out.size()));
  return out;
}

InlineLink inline_link(std::string_view text, std::size_t at, bool spaces) {
  const std::size_t close = text.find(']', at + 1);
  if (close == std::string_view::npos || !text.substr(close).starts_with("](")) {
    return {};
  }
  const std::size_t end = text.find(')', close + 2);
  if (end == std::string_view::npos ||
      (!spaces && text.substr(close + 2, end - close - 2).contains(' '))) {
    return {};
  }
  return {.close = close, .end = end};
}

namespace {

// Whether a link (inline_link) opened at `at` is outside every code span of `text`: its "]" closes
// no span it opened, and from that "]" to the end of its destination there is no backtick.
bool link_outside_code(std::string_view text, std::size_t at, const InlineLink& link) {
  return std::ranges::count(text.substr(at, link.close - at), '`') % 2 == 0 &&
         !text.substr(link.close, link.end - link.close).contains('`');
}

}  // namespace

InlineLink shown_link(std::string_view text, std::size_t at, bool code, bool spaces) {
  const bool escaped = at > 0 && text[at - 1] == '\\';
  const bool opens = !code && !escaped && text[at] == '[';
  const InlineLink link = opens ? inline_link(text, at, spaces) : InlineLink{};
  if (link.end == std::string_view::npos || !link_outside_code(text, at, link)) {
    return {};
  }
  return link;
}

std::expected<FigureCounts, std::string> check_page_figures(
    const PageFigures& in, const std::map<std::string, std::string, std::less<>>& files,
    std::string_view benchmarks) {
  const auto figures = read_figures(in.csv, in.csv_path);
  if (!figures) {
    return std::unexpected(figures.error());
  }
  for (const auto& [number, text] : in.lines) {
    for (const std::string& n : numbers_of(readable(text))) {
      const bool in_a_row = std::ranges::any_of(*figures, [&](const Figure& f) {
        const auto said = numbers_of(f.text);
        return f.line == number && std::ranges::find(said, n) != said.end();
      });
      if (!in_a_row) {
        return std::unexpected(in.page + ": line " + std::to_string(number) + ": " + n +
                               " is in no row of " + in.csv_path + " for that line");
      }
    }
  }
  FigureCounts counts;
  for (const Figure& f : *figures) {
    const std::string where = in.csv_path + ": line " + std::to_string(f.row) + ": ";
    const auto line = in.lines.find(f.line);
    if (f.page != in.page || line == in.lines.end()) {
      return std::unexpected(where + f.page + " line " + std::to_string(f.line) +
                             " is not a line this table covers");
    }
    if (f.text.empty() || !readable(line->second).contains(f.text)) {
      return std::unexpected(where + "\"" + f.text + "\" is not on line " + std::to_string(f.line) +
                             " of " + f.page);
    }
    if (auto value = check_figure_value(f, benchmarks, files, where); !value) {
      return std::unexpected(value.error());
    }
    if (auto marked = check_marked(f, files, where, readable(line->second)); !marked) {
      return std::unexpected(marked.error());
    }
    (f.kind == "literal" ? counts.literal : counts.read) += count_numbers(f.text);
  }
  if (auto said = check_outside_said(*figures, {{in.page, in.lines}}, in.csv_path, files); !said) {
    return std::unexpected(said.error());
  }
  return counts;
}

std::expected<void, std::string> check_windows_said(
    std::string_view csv, std::string_view csv_path, const HandLines& lines,
    const RunWindowReads& windows, const std::map<std::string, std::string, std::less<>>& files) {
  if (windows.files.empty()) {
    return {};
  }
  const auto figures = read_figures(csv, csv_path);
  if (!figures) {
    return std::unexpected(figures.error());
  }
  for (const auto& [page, by_line] : lines) {
    if (auto said = check_page_says_windows(page, by_line, *figures, windows, files); !said) {
      return said;
    }
  }
  return {};
}

std::expected<FigureReads, std::string> figure_reads(std::string_view csv,
                                                     std::string_view csv_path) {
  const auto figures = read_figures(csv, csv_path);
  if (!figures) {
    return std::unexpected(figures.error());
  }
  FigureReads out;
  for (const Figure& f : *figures) {
    if (f.file.empty()) {
      continue;
    }
    const bool on_writeup =
        f.page == "results/missed-why.csv" || f.page == "results/missed-groups.csv";
    ++out[f.file][on_writeup ? std::string("WRITEUP.md") : f.page];
  }
  return out;
}

namespace {

// The texts of the figures of cv row `cv` (CvHold): the rows of `figures` on its page and line, of
// a kind other than cv, literal and heading, that read its file and name its row among their cells.
std::vector<std::string> cv_row_figures(const Figure& cv, const std::vector<Figure>& figures) {
  std::vector<std::string> out;
  for (const Figure& f : figures) {
    const bool read = f.kind != "cv" && f.kind != "literal" && f.kind != "heading";
    const std::vector<std::string> parts = parts_of(f.cells);
    if (read && f.page == cv.page && f.line == cv.line && f.file == cv.file &&
        std::ranges::find(parts, cv.cells) != parts.end()) {
      out.push_back(f.text);
    }
  }
  return out;
}

}  // namespace

std::multimap<std::size_t, CvHold> cv_marks(
    std::string_view csv, std::string_view page,
    const std::map<std::string, std::string, std::less<>>& files) {
  std::multimap<std::size_t, CvHold> out;
  const auto figures = read_figures(csv);
  for (const Figure& f : figures ? *figures : std::vector<Figure>{}) {
    const auto text = files.find(f.file);
    if (f.kind != "cv" || f.page != page || text == files.end()) {
      continue;
    }
    const auto cv =
        parse_results_file(text->second)
            .and_then(benchmark_json)
            .and_then([&f](const JsonValue& json) { return benchmark_cv(json, f.cells); });
    const std::string words = cv ? unsteady_words(*cv) : std::string();
    if (!words.empty() && words == std::string(kMarkOpen.substr(1)) + f.text + "%") {
      out.emplace(f.line,
                  CvHold{.mark = "(" + words + ")", .figures = cv_row_figures(f, *figures)});
    }
  }
  return out;
}

std::size_t word_count(std::string_view text) {
  const std::string plain = readable(text);
  std::size_t count = 0;
  bool in_token = false;
  bool has_word = false;
  for (const char c : plain + " ") {
    const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
    if (space) {
      count += in_token && has_word ? 1U : 0U;
      in_token = false;
      has_word = false;
    } else {
      in_token = true;
      has_word = has_word || is_word_char(c);
    }
  }
  return count;
}

std::string unfilled_slot(std::string_view page) {
  const std::size_t at = std::min(page.find(kSlot), page.find(kCheck));
  if (at == std::string_view::npos) {
    return {};
  }
  const std::size_t end = page.find("}}", at);
  return std::string(
      page.substr(at, end == std::string_view::npos ? page.size() - at : end + 2 - at));
}

std::expected<Writeup, std::string> render_writeup(const WriteupInputs& inputs) {
  if (const std::string slot = unfilled_slot(inputs.page); !slot.empty()) {
    return std::unexpected("WRITEUP.md: an unfilled " + slot);
  }
  const auto verdicts = parse_verdicts(inputs.verdicts);
  const auto stated = parse_stated(inputs.stated);
  if (!verdicts || !stated) {
    return std::unexpected(!verdicts ? verdicts.error() : stated.error());
  }
  auto groups = read_groups(inputs.groups);
  if (!groups) {
    return std::unexpected(groups.error());
  }
  const Missed missed = missed_rows(*verdicts);
  const auto whys = read_whys(inputs.why, *groups, missed);
  if (!whys) {
    return std::unexpected(whys.error());
  }
  auto not_held = check_largest(*whys, missed, inputs.docs.figures);
  if (!not_held) {
    return std::unexpected(not_held.error());
  }
  if (auto figures = check_figures(inputs); !figures) {
    return std::unexpected(figures.error());
  }
  Writeup out;
  out.words = page_words(inputs.page);
  for (const Why& w : *whys) {
    out.words.why += word_count(w.why);
  }
  for (const Group& g : *groups) {
    out.words.paragraphs += word_count(g.sentence);
  }
  if (out.words.total() < kMinWords || out.words.total() > kMaxWords) {
    return std::unexpected("WRITEUP.md: " + std::to_string(out.words.total()) +
                           " readable words (prose " + std::to_string(out.words.prose) +
                           ", headings " + std::to_string(out.words.headings) + ", why cells " +
                           std::to_string(out.words.why) + ", group paragraphs " +
                           std::to_string(out.words.paragraphs) + "), outside " +
                           std::to_string(kMinWords) + " to " + std::to_string(kMaxWords));
  }
  auto page = splice(inputs.page, kScoreboard, inputs.docs.counts);
  if (!page) {
    return std::unexpected(page.error());
  }
  page = splice(*page, kMissed,
                missed_block(*groups, *whys, missed, inputs.docs, *stated, inputs.benchmarks));
  if (!page) {
    return std::unexpected(page.error());
  }
  out.page = std::move(*page);
  out.largest_not_held = std::move(*not_held);
  return out;
}

}  // namespace aadp::results
