// Prints the markdown results table for the given files and directories, and with --docs writes
// or checks RESULTS.md, the README's headline and its count of faults (results/docs.hpp). It is
// the only way the docs get numbers. Each directory under results/ is named for its host, and a
// file filed under another host's directory is refused.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "results/docs.hpp"
#include "results/results_file.hpp"
#include "results/table.hpp"
#include "results/writeup.hpp"

namespace {

namespace fs = std::filesystem;

constexpr int kExitRefused = 1;
constexpr int kExitUsage = 2;
// --iteration admits files that are not reportable, under a banner: for looking at a run while
// working on it, never for the docs.
constexpr std::string_view kUsage =
    "usage: aadp_results_table [--one-table] [--iteration] <file or directory>...\n"
    "       aadp_results_table --docs <repo root> --check | --write | --inventory\n";
constexpr std::string_view kSpecName = "headline.csv";
constexpr std::string_view kVerdictsName = "verdicts.csv";
constexpr std::string_view kConditionsName = "run_conditions.csv";
constexpr std::string_view kStatedName = "stated.csv";
constexpr std::string_view kFoldersName = "folders.csv";
constexpr std::string_view kWhyName = "missed-why.csv";
constexpr std::string_view kGroupsName = "missed-groups.csv";
constexpr std::string_view kFiguresName = "writeup-figures.csv";
constexpr std::string_view kBenchmarksFiguresName = "benchmarks-figures.csv";
constexpr std::string_view kUnsteadyName = "unsteady-sentences.csv";
constexpr std::string_view kRetiredName = "retired-names.csv";
constexpr std::string_view kRegistrationsName = "registrations.csv";
constexpr std::string_view kRemeasureName = "remeasure-notes.csv";

bool is_host_directory(std::string_view name) {
  return name == "mac-m4max" || name == "linux-zen1" || name == "other";
}

// scripts/fault_injection.py files its report beside the host's results, and it holds no
// benchmark. The first line decides, not the name, so a results file cannot leave the table by
// being renamed, and any other file in the directory is still refused. Outside a host directory
// nothing is left out.
bool is_fault_report(const fs::path& path) {
  if (!is_host_directory(path.parent_path().filename().string())) {
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  std::string first_line;
  std::getline(in, first_line);
  return first_line == "aadp-fault-injection 1";
}

// A folder directly under a host's directory holds files the tables do not read (results/
// folders.csv says what each holds). The rule is the folder's place, so it is left out whatever
// its files are; named on the command line, a folder is read as any other.
bool is_host_folder(const fs::directory_entry& entry) {
  return entry.is_directory() && is_host_directory(entry.path().parent_path().filename().string());
}

void collect(const fs::path& path, std::vector<fs::path>& out) {
  if (fs::is_directory(path)) {
    for (auto it = fs::recursive_directory_iterator(path); it != fs::recursive_directory_iterator();
         ++it) {
      const fs::directory_entry& entry = *it;
      if (is_host_folder(entry)) {
        std::cerr << "results_table: left out " << entry.path().parent_path().filename().string()
                  << "/" << entry.path().filename().string()
                  << "/: a folder of a host's directory, which the tables do not read\n";
        it.disable_recursion_pending();
        continue;
      }
      if (!entry.is_regular_file() || entry.path().extension() != ".txt") {
        continue;
      }
      if (is_fault_report(entry.path())) {
        std::cerr << "results_table: left out " << entry.path().filename().string()
                  << ": a fault-injection report, not a benchmark result\n";
      } else {
        out.push_back(entry.path());
      }
    }
  } else {
    out.push_back(path);
  }
}

std::string slurp(const fs::path& path) {
  const std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// Registered run 5's records that the pages read from a host's records/ folder: its step records,
// the records of the second build's pricer unit, the compiler's records of the bench's loops and
// the run's summary (DocsInputs::run_records).
void read_run_records(const fs::path& folder, const std::string& host,
                      aadp::results::DocsInputs& inputs) {
  for (const auto& entry : fs::directory_iterator(folder)) {
    const std::string file = entry.path().filename().string();
    if (entry.is_regular_file() &&
        (file.starts_with("simd-rerun-steps-") || file.starts_with("unit-vectorisation-pricer-") ||
         file.starts_with("simd-vectorisation-") || file == "simd-rerun-summary.txt")) {
      std::string path = "results/";
      path += host;
      path += "/records/";
      path += file;
      inputs.run_records[path] = slurp(entry.path());
    }
  }
}

// A host's replaced/ folder: its .txt files, each read for the pages to hold what it is
// (DocsInputs::replaced); anything else in it is refused.
bool read_replaced(const fs::path& folder, const std::string& host,
                   aadp::results::DocsInputs& inputs) {
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(folder)) {
    files.push_back(entry.path());
  }
  std::ranges::sort(files);
  for (const fs::path& file : files) {
    if (!fs::is_regular_file(file) || file.extension() != ".txt") {
      std::cerr << "results_table: results/" << host << "/replaced/" << file.filename().string()
                << " is not a results file\n";
      return false;
    }
    inputs.replaced.push_back(
        {.host_dir = host, .name = file.filename().string(), .text = slurp(file)});
  }
  return true;
}

// One host's directory: its .txt files are read, each folder in it is counted and none of the
// folder's files is read but registered run 5's records and the files of replaced/, and anything
// else is refused.
bool read_host_directory(const fs::path& path, const std::string& name,
                         aadp::results::DocsInputs& inputs) {
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(path)) {
    if (entry.is_directory() && entry.path().filename() == "records") {
      read_run_records(entry.path(), name, inputs);
    }
    if (entry.is_directory() && entry.path().filename() == "replaced" &&
        !read_replaced(entry.path(), name, inputs)) {
      return false;
    }
    if (entry.is_directory()) {
      // A folder of a host is counted and described; of its files only the records above, and
      // those the note's rows name, are read.
      std::size_t count = 0;
      for (const auto& inner : fs::recursive_directory_iterator(entry.path())) {
        count += inner.is_regular_file() ? 1U : 0U;
      }
      inputs.folders.push_back(
          {.host_dir = name, .name = entry.path().filename().string(), .files = count});
      continue;
    }
    files.push_back(entry.path());
  }
  std::ranges::sort(files);
  for (const fs::path& file : files) {
    if (!fs::is_regular_file(file) || file.extension() != ".txt") {
      std::cerr << "results_table: results/" << name << "/" << file.filename().string()
                << " is not a results file\n";
      return false;
    }
    inputs.files.push_back(
        {.host_dir = name, .name = file.filename().string(), .text = slurp(file)});
  }
  return true;
}

// results/ holds headline.csv, verdicts.csv, run_conditions.csv, stated.csv, folders.csv,
// retired-names.csv, registrations.csv, remeasure-notes.csv, benchmarks-figures.csv,
// unsteady-sentences.csv, the
// write-up's tables (missed-why.csv, missed-groups.csv, writeup-figures.csv) and one directory per
// host, each of
// .txt files and folders, and nothing else.
bool read_results_tree(const fs::path& results, aadp::results::DocsInputs& inputs) {
  std::vector<fs::path> entries;
  for (const auto& entry : fs::directory_iterator(results)) {
    entries.push_back(entry.path());
  }
  std::ranges::sort(entries);
  for (const fs::path& path : entries) {
    const std::string name = path.filename().string();
    if (fs::is_regular_file(path) &&
        (name == kSpecName || name == kVerdictsName || name == kConditionsName ||
         name == kStatedName || name == kFoldersName || name == kWhyName || name == kGroupsName ||
         name == kFiguresName || name == kRetiredName || name == kRegistrationsName ||
         name == kRemeasureName || name == kBenchmarksFiguresName || name == kUnsteadyName)) {
      continue;
    }
    if (!fs::is_directory(path) || !is_host_directory(name)) {
      std::cerr << "results_table: results/" << name << " is neither the spec nor a host\n";
      return false;
    }
    if (!read_host_directory(path, name, inputs)) {
      return false;
    }
  }
  std::ranges::sort(inputs.folders, {},
                    [](const aadp::results::DocsFolder& f) { return f.host_dir + "/" + f.name; });
  return true;
}

// The test names of every .cpp file under tests/, and every file under references/, by its path
// from the root.
void read_names(const fs::path& root, aadp::results::DocsInputs& inputs) {
  if (fs::is_directory(root / "tests")) {
    for (const auto& entry : fs::recursive_directory_iterator(root / "tests")) {
      if (entry.is_regular_file() && entry.path().extension() == ".cpp") {
        for (std::string& name : aadp::results::test_names(slurp(entry.path()))) {
          inputs.tests.push_back(std::move(name));
        }
      }
    }
  }
  if (fs::is_directory(root / "references")) {
    for (const auto& entry : fs::recursive_directory_iterator(root / "references")) {
      if (entry.is_regular_file()) {
        inputs.references.push_back(fs::relative(entry.path(), root).generic_string());
      }
    }
  }
  std::ranges::sort(inputs.tests);
  std::ranges::sort(inputs.references);
}

// Compares or writes one generated file. Returns false on a difference.
bool settle(const fs::path& path, std::string_view label, const std::string& wanted, bool write) {
  const std::string current = fs::exists(path) ? slurp(path) : std::string();
  if (write) {
    std::ofstream(path, std::ios::binary) << wanted;
    return true;
  }
  const std::size_t line = aadp::results::first_difference_line(current, wanted);
  if (line != 0) {
    std::cerr << "results_table: " << label << " differs from a fresh generation, first at line "
              << line << ". Run aadp_results_table --docs . --write and commit the result\n";
    return false;
  }
  return true;
}

// Every number of the generated pages by kind, one line each, and their total; then, apart, the
// numbers of BENCHMARKS.md's covered lines and their total: what RESULTS.md's "What the check
// holds" shows.
void print_inventory(const std::vector<aadp::results::InventoryRow>& rows,
                     const std::vector<aadp::results::InventoryRow>& hand) {
  const auto print = [](const std::vector<aadp::results::InventoryRow>& kinds,
                        std::string_view total) {
    std::size_t all = 0;
    std::size_t held = 0;
    for (const aadp::results::InventoryRow& row : kinds) {
      std::cout << row.numbers << "\t" << (row.held ? "yes" : "no") << "\t" << row.kind << "\n";
      all += row.numbers;
      held += row.held ? row.numbers : 0;
    }
    std::cout << total << "\t" << all << "\t" << held << " held by a check, " << all - held
              << " by none\n";
  };
  std::cout << "numbers\theld\tkind\n";
  print(rows, "total");
  print(hand, "BENCHMARKS.md covered lines");
}

// The first unfilled slot of a Markdown page of the tree, build and dot folders left out, as
// "<page>: an unfilled {{slot:...}}" (or {{check:...}}), or empty.
std::string unfilled_slot_of_tree(const fs::path& root) {
  std::vector<fs::path> pages;
  for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator();
       ++it) {
    const std::string name = it->path().filename().string();
    if (it->is_directory() && (name.starts_with('.') || name == "build")) {
      it.disable_recursion_pending();
    } else if (it->is_regular_file() && it->path().extension() == ".md") {
      pages.push_back(it->path());
    }
  }
  std::ranges::sort(pages);
  for (const fs::path& page : pages) {
    if (const std::string slot = aadp::results::unfilled_slot(slurp(page)); !slot.empty()) {
      return fs::relative(page, root).generic_string() + ": an unfilled " + slot;
    }
  }
  return {};
}

// WRITEUP.md with its blocks generated, or nothing when the tree has no WRITEUP.md. Its tables
// are then needed, and every results file, those in a host's folders too, may be read.
std::expected<std::optional<aadp::results::Writeup>, std::string> render_writeup_page(
    const fs::path& root, const aadp::results::DocsInputs& docs,
    const aadp::results::Docs& generated) {
  if (!fs::is_regular_file(root / "WRITEUP.md")) {
    return std::nullopt;
  }
  aadp::results::WriteupInputs in;
  in.page = slurp(root / "WRITEUP.md");
  for (const auto& [name, text] : {std::pair<std::string_view, std::string*>{kWhyName, &in.why},
                                   {kGroupsName, &in.groups},
                                   {kFiguresName, &in.figures}}) {
    const fs::path path = root / "results" / name;
    if (!fs::is_regular_file(path)) {
      return std::unexpected("results/" + std::string(name) +
                             " is missing, and WRITEUP.md is there");
    }
    *text = slurp(path);
  }
  in.verdicts = docs.verdicts;
  in.stated = docs.stated;
  in.benchmarks = docs.benchmarks;
  in.readme = slurp(root / "README.md");
  in.docs = generated;
  for (const auto& entry : fs::recursive_directory_iterator(root / "results")) {
    if (entry.is_regular_file() && entry.path().extension() == ".txt") {
      in.files[fs::relative(entry.path(), root).generic_string()] = slurp(entry.path());
    }
  }
  auto writeup = aadp::results::render_writeup(in);
  if (!writeup) {
    return std::unexpected(writeup.error());
  }
  return std::optional<aadp::results::Writeup>(std::move(*writeup));
}

// A file of the tree that the pages need, by its path from the root: its text, or false, having
// said that it is missing.
bool read_input(const fs::path& root, std::string_view relative, std::string& text) {
  const fs::path path = root / relative;
  if (!fs::is_regular_file(path)) {
    std::cerr << "results_table: " << relative << " is missing\n";
    return false;
  }
  text = slurp(path);
  return true;
}

// A table of results/ that the pages need, as read_input.
bool read_table(const fs::path& root, std::string_view name, std::string& text) {
  return read_input(root, "results/" + std::string(name), text);
}

// A file of the tree that the pages read when it is there: its text, else left empty.
void read_if_there(const fs::path& root, std::string_view relative, std::string& text) {
  if (const fs::path file = root / relative; fs::is_regular_file(file)) {
    text = slurp(file);
  }
}

// A table of results/ that the pages read when it is there: its text, else left empty.
void read_table_if_there(const fs::path& root, std::string_view name, std::string& text) {
  if (const fs::path table = root / "results" / name; fs::is_regular_file(table)) {
    text = slurp(table);
  }
}

// --check compares, --write writes, --inventory prints the inventory of numbers and writes
// nothing.
// BENCHMARKS.md's figures of registered run 5, and every results file its rows may read, when
// results/benchmarks-figures.csv is there.
void read_benchmarks_figures(const fs::path& root, aadp::results::DocsInputs& inputs) {
  if (!fs::is_regular_file(root / "results" / kBenchmarksFiguresName)) {
    return;
  }
  inputs.benchmarks_figures = slurp(root / "results" / kBenchmarksFiguresName);
  for (const auto& entry : fs::recursive_directory_iterator(root / "results")) {
    if (entry.is_regular_file() && entry.path().extension() == ".txt") {
      inputs.figure_files[fs::relative(entry.path(), root).generic_string()] = slurp(entry.path());
    }
  }
}

// The write-up's figures, when results/writeup-figures.csv is there: a host folder's line names
// each file their rows read.
void read_writeup_figures(const fs::path& root, aadp::results::DocsInputs& inputs) {
  if (const fs::path figures = root / "results" / kFiguresName; fs::is_regular_file(figures)) {
    inputs.writeup_figures = slurp(figures);
  }
}

// The README passage that differs from a fresh generation, named by what each fresh passage alone
// changes (`headline_only`: the README with the fresh headline; `count_only`: with the fresh count
// of faults): the headline, the count of faults, or each of them.
std::string_view readme_passage(const std::string& current, const std::string& headline_only,
                                const std::expected<std::string, std::string>& count_only) {
  const bool headline_differs = headline_only != current;
  const bool count_differs = !count_only || *count_only != current;
  if (!headline_differs) {
    return "README.md fault count";
  }
  return count_differs ? "README.md headline and its fault count each" : "README.md headline";
}

int run_docs(const fs::path& root, bool write, bool inventory) {
  aadp::results::DocsInputs inputs;
  inputs.spec = slurp(root / "results" / kSpecName);
  inputs.verdicts = slurp(root / "results" / kVerdictsName);
  const fs::path conditions = root / "results" / kConditionsName;
  if (!fs::is_regular_file(conditions)) {
    std::cerr << "results_table: results/" << kConditionsName << " is missing\n";
    return kExitRefused;
  }
  inputs.run_conditions = slurp(conditions);
  const fs::path stated = root / "results" / kStatedName;
  if (!fs::is_regular_file(stated)) {
    std::cerr << "results_table: results/" << kStatedName << " is missing\n";
    return kExitRefused;
  }
  inputs.stated = slurp(stated);
  read_table_if_there(root, kUnsteadyName, inputs.unsteady_sentences);
  const fs::path folders = root / "results" / kFoldersName;
  if (!fs::is_regular_file(folders)) {
    std::cerr << "results_table: results/" << kFoldersName << " is missing\n";
    return kExitRefused;
  }
  inputs.folders_table = slurp(folders);
  // The manifest is what the README's count of faults is read from.
  if (!read_table(root, kRetiredName, inputs.retired_names) ||
      !read_table(root, kRegistrationsName, inputs.registrations) ||
      !read_input(root, "scripts/measured_sources.csv", inputs.measured_sources) ||
      !read_input(root, "faults/manifest.json", inputs.faults_manifest) ||
      !read_table(root, kRemeasureName, inputs.remeasure_notes)) {
    return kExitRefused;
  }
  // The files the note reads, each by the path its row names; render_docs refuses one missing.
  for (const std::string& path : aadp::results::remeasure_note_reads(inputs.remeasure_notes)) {
    if (fs::is_regular_file(root / path)) {
      inputs.note_files[path] = slurp(root / path);
    }
  }
  // The map of the cited commit ids of the history before the rewrite to this history's; with
  // none, no note's commit is named.
  read_if_there(root, "scripts/commit_ids.csv", inputs.commit_ids);
  // The page whose headings the registrations link; without it, any registration is refused.
  if (fs::is_regular_file(root / "docs" / "REGISTERED-RUNS.md")) {
    inputs.registered_runs = slurp(root / "docs" / "REGISTERED-RUNS.md");
  }
  inputs.benchmarks = slurp(root / "BENCHMARKS.md");
  read_benchmarks_figures(root, inputs);
  read_writeup_figures(root, inputs);
  read_names(root, inputs);
  if (!read_results_tree(root / "results", inputs)) {
    return kExitRefused;
  }
  const auto spec = aadp::results::parse_headline_spec(inputs.spec);
  if (!spec) {
    std::cerr << "results_table: " << spec.error() << "\n";
    return kExitRefused;
  }
  for (const auto& run : spec->measured_runs) {
    inputs.measured_runs[run.source] = slurp(root / run.source);
  }
  const auto docs = aadp::results::render_docs(inputs);
  if (!docs) {
    std::cerr << "results_table: " << docs.error() << "\n";
    return kExitRefused;
  }
  if (inventory) {
    print_inventory(docs->inventory, docs->hand_inventory);
    return 0;
  }
  const fs::path readme_path = root / "README.md";
  const std::string current_readme = slurp(readme_path);
  const auto headline_only = aadp::results::splice_headline(current_readme, docs->headline);
  const auto readme = headline_only.and_then([&](const std::string& text) {
    return aadp::results::splice_fault_count(text, docs->fault_count);
  });
  if (!readme) {
    std::cerr << "results_table: " << readme.error() << "\n";
    return kExitRefused;
  }
  if (const std::string slot = unfilled_slot_of_tree(root); !slot.empty()) {
    std::cerr << "results_table: " << slot << "\n";
    return kExitRefused;
  }
  const auto writeup = render_writeup_page(root, inputs, *docs);
  if (!writeup) {
    std::cerr << "results_table: " << writeup.error() << "\n";
    return kExitRefused;
  }
  const bool readme_ok =
      settle(readme_path,
             readme_passage(current_readme, *headline_only,
                            aadp::results::splice_fault_count(current_readme, docs->fault_count)),
             *readme, write);
  const bool results_ok = settle(root / "RESULTS.md", "RESULTS.md", docs->results_md, write);
  const bool writeup_ok =
      !*writeup || settle(root / "WRITEUP.md", "WRITEUP.md", (*writeup)->page, write);
  if (*writeup) {
    const aadp::results::WordCounts& w = (*writeup)->words;
    std::cout << "results_table: WRITEUP.md: " << w.total() << " readable words: prose " << w.prose
              << ", headings " << w.headings << ", why cells " << w.why << ", group paragraphs "
              << w.paragraphs << "\n";
    for (const std::string& target : (*writeup)->largest_not_held) {
      std::cout << "results_table: largest miss not held: " << target << "\n";
    }
  }
  if (!readme_ok || !results_ok || !writeup_ok) {
    return kExitRefused;
  }
  std::cout << "results_table: README.md headline and RESULTS.md "
            << (write ? "written" : "match a fresh generation") << "\n";
  return 0;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) try {
  if (argc == 4 && std::string_view(argv[1]) == "--docs") {
    const std::string_view mode = argv[3];
    if (mode != "--check" && mode != "--write" && mode != "--inventory") {
      std::cerr << kUsage;
      return kExitUsage;
    }
    return run_docs(argv[2], mode == "--write", mode == "--inventory");
  }
  bool one_table = false;
  aadp::results::TableOptions options;
  std::vector<fs::path> paths;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--one-table") {
      one_table = true;
    } else if (arg == "--iteration") {
      options.iteration = true;
    } else if (arg.starts_with("--")) {
      std::cerr << kUsage;
      return kExitUsage;
    } else {
      std::error_code error;
      if (!fs::exists(arg, error)) {
        std::cerr << "results_table: no such path: " << arg << "\n";
        return kExitRefused;
      }
      collect(arg, paths);
    }
  }
  if (paths.empty()) {
    std::cerr << kUsage;
    return kExitUsage;
  }
  std::ranges::sort(paths);

  std::vector<aadp::results::ResultsFile> files;
  for (const fs::path& path : paths) {
    const std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    auto file = aadp::results::parse_results_file(text.str());
    if (!file) {
      std::cerr << "results_table: " << path.filename().string() << ": " << file.error() << "\n";
      return kExitRefused;
    }
    const std::string parent = path.parent_path().filename().string();
    if (is_host_directory(parent) && file->value("host_label") != parent) {
      std::cerr << "results_table: " << path.filename().string() << " is under " << parent
                << " but its header says otherwise\n";
      return kExitRefused;
    }
    files.push_back(std::move(*file));
  }

  const auto table = one_table ? aadp::results::render_host_table(files, options)
                               : aadp::results::render_tables(files, options);
  if (!table) {
    std::cerr << "results_table: " << table.error() << "\n";
    return kExitRefused;
  }
  std::cout << *table;
  return 0;
} catch (const std::exception& error) {
  std::fprintf(stderr, "results_table: %s\n", error.what());
  return kExitRefused;
}
