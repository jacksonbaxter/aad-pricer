// RESULTS.md and the README's headline table, generated from committed files and from nothing
// else; no number lives in this code. What it reads:
//
//   results/headline.csv   which result answers which target, the target's threshold, and the
//                          oracle runs RESULTS.md shows side by side
//   results/verdicts.csv   every verdict BENCHMARKS.md's "Measured" lines state, one row each
//   results/run_conditions.csv   the conditions of each run that no file's header records
//   results/stated.csv     for each met or missed verdict row, the words of its line that state it
//   results/folders.csv    for each folder under results/<host>/, what it holds and where that is
//                          explained; the pages read no file in such a folder
//   results/retired-names.csv   benchmark names a bench no longer writes, each with its
//                          successors: a later file holding each name of an earlier one, or a
//                          successor of it, replaces it, and a counted row citing a retired name is
//                          refused once its host holds a successor
//   results/registrations.csv   which heading of docs/REGISTERED-RUNS.md each registered run's
//                          results file answers; its section links the heading, and nothing more
//   docs/REGISTERED-RUNS.md   read for its headings only
//   BENCHMARKS.md         each target's heading, quoted as the target's name, and its
//                          "Measured" lines, which verdicts.csv must answer row for row
//   results/<host>/*.txt   the stamped results files, benchmark or report, and fault-injection
//                          reports
//   references/measured_results*.csv   the measured oracle runs the spec names
//   faults/manifest.json  the planted faults: the README's count of them by kind and by system
//
// The headline sits in README.md between kHeadlineBegin and kHeadlineEnd, with the count of
// verdicts by host under it, and the count of faults between kFaultCountBegin and
// kFaultCountEnd. `aadp_results_table --docs <root> --check` regenerates both files and fails on
// any difference; scripts/check.sh runs it.
#ifndef AADP_RESULTS_DOCS_HPP_
#define AADP_RESULTS_DOCS_HPP_

#include <array>
#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aadp::results {

inline constexpr std::string_view kHeadlineBegin =
    "<!-- BEGIN GENERATED HEADLINE: aadp_results_table --docs . --write; do not edit -->";
inline constexpr std::string_view kHeadlineEnd = "<!-- END GENERATED HEADLINE -->";
// The README's count of faults stands inside a paragraph, between these two markers on one line:
// comments with no "--" in them, which Markdown allows inside a line.
inline constexpr std::string_view kFaultCountBegin =
    "<!-- GENERATED FAULT COUNT, from faults/manifest.json by aadp_results_table; do not edit -->";
inline constexpr std::string_view kFaultCountEnd = "<!-- END GENERATED FAULT COUNT -->";
inline constexpr std::string_view kHeadlineSpecHeader =
    "kind,id,host,source,detail,target,target_text,better,scale,unit,label,reader_text,"
    "bar_source,screen";
inline constexpr std::string_view kMeasuredRunHeader = "id,estimate,reference,se,bound,verdict";
inline constexpr std::string_view kFaultReportMagic = "aadp-fault-injection 1";
inline constexpr std::string_view kVerdictsHeader =
    "target,host,condition,verdict,basis,files,headline,withdrawn,rerun,note";
// The host of a verdict by a test whose "Measured" line names no host.
inline constexpr std::string_view kAnyHost = "any";

// One line of results/headline.csv. Kinds:
//   measured_run      an oracle run for RESULTS.md: source is its CSV under references/
//   multiple          detail "<variant>/<base>" of workload `source`: mean time over mean time
//   paths_per_second  detail "<variant>" of workload `source`: paths over mean time
//                     For both, `source` may be "<workload>@<build>": only files whose
//                     simd_cmake_target is <build> answer, so "aad1-barrier@baseline" takes the
//                     release preset's run on a host that also ran release-avx2.
//   largest           the largest value of section key `source` in any AAD section of the host
//   oracle_run        the run in `source`, which must be a measured_run: rows that pass
//   report_cell       detail "<row key>/<column>" of report section `source` (results/report.hpp,
//                     the name after report_), a number column, in the latest result on the host
//                     by run_started_at; the section's targets must name the id
// Every kind but measured_run is a headline row, in file order. `better` is below, at_most or
// at_least; the target and the measured value are compared after dividing the value by `scale`.
struct HeadlineRow {
  std::string kind;
  std::string id;
  std::string host;
  std::string source;
  std::string detail;
  double target = 0.0;
  std::string target_text;  // must appear in the BENCHMARKS.md heading of `id`
  std::string better;
  double scale = 1.0;
  std::string unit;
  std::string label;
  // What the row measures in plain words, with no target id: the README's first screen shows
  // it. A row whose text begins "The same" is the row above it on another host.
  std::string reader_text;
  std::string bar_source;  // whose bar: words of the target's "Source:" line in BENCHMARKS.md
  // Its row on the README's first screen, from 1, or 0 for RESULTS.md only: one row a place,
  // all of one machine.
  std::size_t screen = 0;
};

struct HeadlineSpec {
  std::vector<HeadlineRow> measured_runs;
  std::vector<HeadlineRow> rows;
};

std::expected<HeadlineSpec, std::string> parse_headline_spec(std::string_view text);

struct MeasuredRow {
  std::string id;
  std::string estimate;
  std::string reference;
  std::string se;
  std::string bound;
  std::string verdict;  // pass or FAIL
};

// references/measured_results*.csv: `#` comment lines, the header, then one row per comparison.
// A `run=N passed=N failed=N` comment must agree with the rows, a `Host <label>,` comment names
// the host, and a `run at commit <hash>` comment the commit the run ran at. An oracle_run headline
// row takes its commit from there, and is refused without one.
struct MeasuredRun {
  std::vector<std::string> comments;  // without the leading "# "
  std::vector<MeasuredRow> rows;
  std::string host;    // empty if no comment names it
  std::string commit;  // empty if no comment names it; else 7 to 40 hex digits
  std::size_t passed = 0;
};

std::expected<MeasuredRun, std::string> parse_measured_run(std::string_view text);

// scripts/fault_injection.py's report: the magic, `key: value` lines up to `columns:`, one line
// per fault, and a `summary:` line. A fault's line ends in its verdict, one of kFaultVerdicts;
// other-system is a fault marked for another system, neither run nor caught here. The summary
// is `<verdict>=<count>` pairs, each the count of lines with that verdict, and names every
// verdict some line has; anything else is refused.
inline constexpr std::string_view kOtherSystem = "other-system";
inline constexpr std::array<std::string_view, 6> kFaultVerdicts = {
    "caught", "not-caught", "not-applied", "baseline-failed", "false-system-mark", kOtherSystem};

struct FaultReport {
  std::map<std::string, std::string, std::less<>> header;
  std::size_t faults = 0;  // its fault lines, those for another system among them
  std::map<std::string, std::size_t, std::less<>> verdicts;  // lines by verdict, none at 0
  std::string summary;

  // The faults it ran: its lines but those for another system.
  [[nodiscard]] std::size_t run() const;
  [[nodiscard]] std::size_t other_system() const;
};

std::expected<FaultReport, std::string> parse_fault_report(std::string_view text);

// The text of BENCHMARKS.md's `### <id>: ...` heading, without the hashes, if there is one.
std::optional<std::string> target_heading(std::string_view benchmarks, std::string_view id);

// One line of results/verdicts.csv: one verdict that a "Measured" line of BENCHMARKS.md states.
//   target     the BENCHMARKS.md id: a `### <id>:` heading's, or a code-quality bar item's (B34)
//   host       a host label, or kAnyHost for a verdict by a test whose line names no host
//   condition  which reading, where the target has several on the host (one thread, 4 lanes, a
//              slice, the stretch); empty only for the target's one row on the host. A none
//              row's condition is printed beside the target in the README's counts, so what
//              must be read with an unjudged figure is there
//   verdict    met or missed, counted; none: measured, with no verdict stated; or one of two
//              verdicts that are NOT COUNTED, neither as met nor as missed:
//                split   a step withdrawn under a host's rule and run again gave one outcome in
//                        the withdrawn run and the other in the rerun
//                marked  the figure rests on a step that failed the rule on every run it was
//                        allowed, published with its mark
//              and waiting, neither judged nor counted: the step that would answer it on the
//              host has no standing run yet (withdrawn and to run again, say); the condition
//              says what waits, and the README's counts list it after them
//   basis      files: the stamped files in `files`; test: no file, the note names the test;
//              pending, on a waiting row only: no file yet
//   files      results/<host>/<name>, space-separated, each a file in results/<host>/
//   headline   empty, or the headline.csv row of the same target and host whose verdict this is:
//              "<source> <detail>", or "<source>" for a row with no detail. Empty on a row not
//              counted, which has no headline line
//   withdrawn  empty, or "<met|missed> <figure>": a withdrawn run's outcome and figure
//   rerun      empty, or "<met|missed> <figure>": the outcome and figure of the run that answers
//              (the rerun of a withdrawn step, or a marked step's last run)
//   note       the rest of the line, commas and all: what must travel with the verdict
// No field but the note holds a comma or a `|`. (target, host, condition) is unique. A split
// row gives both runs, with different outcomes; a marked row gives its rerun; a met or missed
// row gives both runs or neither, and both outcomes are its verdict; a none row gives neither;
// a waiting row gives neither, cites no file and names no headline row.
//
// render_docs checks the rows against BENCHMARKS.md's "Measured" lines (measured_lines below):
// every target, host and verdict a line states has a row, and every row has a line that states
// it, so a judged target can be neither left out nor invented; a target measured on a host with
// no verdict stated has a `none` row there, and one whose line says "not counted" has a split or
// marked row. A "Waiting" line has a waiting row, and a waiting row a "Waiting" line. Every
// headline row but an oracle run is named by exactly one verdict row, whose verdict must be the
// headline's (met, missed, or none for an INVALID run). Files are refused unless they are under
// results/<host>/ of the row's own host.
struct VerdictRow {
  std::string target;
  std::string host;
  std::string condition;
  std::string verdict;
  std::string basis;
  std::vector<std::string> files;
  std::string headline;
  std::string withdrawn;
  std::string rerun;
  std::string note;
};

std::expected<std::vector<VerdictRow>, std::string> parse_verdicts(std::string_view text);

// A "Measured" line of BENCHMARKS.md: a bullet, at any depth, whose text begins "Measured", in a
// `### <id>:` target's section or under a top-level `- B<n>.` bar item. The hosts are the host
// labels it names in backticks; a line that names none is a host-free verdict by a test, if it
// states one. A verdict is a word: met, meets or meeting; missed, misses or missing. A line that
// carries other words for a target's outcome ("unmet", "short of", fail, fails, failed or
// failing just before "the target", "its target" or "a target") or a verdict word after "not"
// or "never" is refused by render_docs. A line that
// says "not counted" states a verdict not counted, and its verdict words are the outcomes of its
// runs, not verdicts. A "Waiting" line, a bullet whose text begins "Waiting", in the same places,
// says that the target waits on the hosts it names for a run that has no standing file yet; it
// states no verdict, whatever its words.
struct MeasuredLine {
  std::size_t line = 0;  // counted from 1
  std::string target;
  std::string anchor;  // GitHub's anchor of the heading above it; empty if it has a non-ASCII byte
  std::vector<std::string> hosts;
  bool met = false;
  bool missed = false;
  bool not_counted = false;
  bool waiting = false;
  bool negated = false;      // a verdict word just after "not" or "never", or after one earlier in
                             // its clause, which render_docs refuses
  bool other_words = false;  // other words for a target's outcome, which render_docs refuses
  std::string text;          // the line from "Measured" or "Waiting" on
};

std::vector<MeasuredLine> measured_lines(std::string_view benchmarks);

// One line of results/stated.csv: the words of BENCHMARKS.md that state a met or missed row of
// results/verdicts.csv, keyed by the row's target, host and condition, which hold no comma.
// `quotes` is the rest of the line split at " ... ", each a piece of text copied from a counted
// "Measured" line of the target that names the host (or names none, for a row on `any`).
// render_docs refuses: a quote no such line holds; a quote with a verdict word of the other
// outcome; quotes with no verdict word; a word (a run of letters and digits) of the condition
// that is no word of the quotes; a verdict word of those lines that no quote of a row of the
// same target and host covers; and a row here without its met or missed row, or the reverse.
// So a verdict swapped between two conditions of one target, or a row added beside them, is
// refused by its words, not only by the target and host.
inline constexpr std::string_view kStatedHeader = "target,host,condition,stated";
inline constexpr std::string_view kQuoteSeparator = " ... ";

struct StatedRow {
  std::string target;
  std::string host;
  std::string condition;
  std::vector<std::string> quotes;
};

// Empty text, or text of comments alone, is no row.
std::expected<std::vector<StatedRow>, std::string> parse_stated(std::string_view text);

// The gtest names, "Suite.Name", of the lines of one test source file that begin "TEST(" or
// "TEST_F(" with two identifiers.
std::vector<std::string> test_names(std::string_view source);

// One line of results/run_conditions.csv: the conditions one run of a host's steps ran under,
// which no results file's header records (what else on the machine was suspended, stopped or
// left running). The run is every results file of `host` whose run_started_at lies in
// [from, to], both UTC times of the form 2026-11-26T08:00:12Z, and `files` is how many there
// are, so a span that loses or gains a file is refused. `run` names the run, with no comma; the
// conditions are the rest of the line, commas and all, with no `|`. Spans of one host do not
// overlap and their names differ. Every results file in a row's span carries the row's run and
// conditions wherever its figures appear: the host's files table, each verdict row that cites
// it, and each headline row it answers. A file in no row says that its run's conditions are not
// recorded.
inline constexpr std::string_view kRunConditionsHeader = "host,from,to,files,run,conditions";

struct RunConditions {
  std::string host;
  std::string from;
  std::string to;
  std::size_t files = 0;
  std::string run;
  std::string conditions;
};

// Empty text, or text of comments alone, is no row.
std::expected<std::vector<RunConditions>, std::string> parse_run_conditions(std::string_view text);

// The README with the text between its two marker lines replaced by `block`. Refuses a README
// without exactly one of each marker, in order.
std::expected<std::string, std::string> splice_headline(std::string_view readme,
                                                        std::string_view block);

// The README with the text between kFaultCountBegin and kFaultCountEnd replaced by `sentence`.
// Refuses a README without exactly one of each marker, in order and on one line, and a sentence
// with a line break.
std::expected<std::string, std::string> splice_fault_count(std::string_view readme,
                                                           std::string_view sentence);

// The README's count of faults, from faults/manifest.json: the total and each kind (oracle,
// check, fuzz); then, if any fault carries `system`, how many are marked for each system and so
// not run on another, as numbers apart from the kinds, which count them too. Refuses text that is
// not a manifest with faults, a kind it does not know and a system other than Linux or Darwin.
std::expected<std::string, std::string> fault_count_sentence(std::string_view manifest);

// A file under results/<host_dir>/: a stamped results file or a fault-injection report.
struct DocsFile {
  std::string host_dir;
  std::string name;
  std::string text;
};

// A folder under results/<host>/: the pages say what it holds, and name each of its files they
// read (run_records, note_files) with what reads it.
struct DocsFolder {
  std::string host_dir;
  std::string name;
  std::size_t files = 0;  // regular files in it, at any depth
};

struct DocsInputs {
  std::string spec;
  std::string verdicts;
  std::string run_conditions;  // results/run_conditions.csv
  std::string stated;          // results/stated.csv
  // results/unsteady-sentences.csv, empty when the tree has none: for each unsteady row of a
  // file a verdict row cites, the hand sentence of BENCHMARKS.md that gives a figure of it with
  // its mark (`marked`), or why no hand sentence reads it (`not-read`).
  std::string unsteady_sentences;
  std::vector<std::string> tests;       // test_names of every source file under tests/
  std::vector<std::string> references;  // "references/<name>", every file under references/
  std::string folders_table;            // results/folders.csv
  std::vector<DocsFolder> folders;
  std::string retired_names;    // results/retired-names.csv
  std::string registrations;    // results/registrations.csv
  std::string registered_runs;  // docs/REGISTERED-RUNS.md
  std::string benchmarks;
  std::vector<DocsFile> files;
  std::map<std::string, std::string, std::less<>> measured_runs;  // spec path -> text
  // results/remeasure-notes.csv: the note on every published row of a binary measured again
  // under a registration, each row a host and a form; scripts/measured_sources.csv, whose row of
  // the binary's source gives the commit its published rows were measured at and whether it is
  // measured again; and the committed files the note's rows read, by the path each names.
  std::string remeasure_notes;
  std::string measured_sources;
  std::map<std::string, std::string, std::less<>> note_files;
  std::string faults_manifest;  // faults/manifest.json
  // scripts/commit_ids.csv, empty when there is none: for each commit id of the history before
  // the rewrite that a tracked file cites, the commit of this history with the same tree. The
  // notes' commits that have a row are named with theirs under the notes.
  std::string commit_ids;
  // The records of registered run 5 in results/<host>/records/ that the pages read, by path: each
  // step record, of the run or of a later window (simd-rerun-steps-<stamp>.txt), each record of the
  // second build's pricer unit (unit-vectorisation-pricer-<stamp>.txt), each compiler's record of
  // the bench's loops (simd-vectorisation-<stamp>.txt) and the run's summary
  // (simd-rerun-summary.txt). The results file of a later window's control, beside them, is not
  // read: the summary has its figures.
  std::map<std::string, std::string, std::less<>> run_records;
  // results/benchmarks-figures.csv, when the tree has it: BENCHMARKS.md's figures of registered
  // run 5, in results/writeup-figures.csv's schema and kinds; and every .txt file under results/,
  // by its path from the root, which its rows may read.
  std::optional<std::string> benchmarks_figures;
  std::map<std::string, std::string, std::less<>> figure_files;
  // results/writeup-figures.csv, when the tree has it: the figures of WRITEUP.md, README.md and
  // the two missed tables, which the write-up's check reads; a host folder's line names each file
  // a row of it, or of results/benchmarks-figures.csv, reads.
  std::optional<std::string> writeup_figures;
  // The files of each host's replaced/ folder: a binary's files at the commit a registered run
  // measured again, moved there when that host's new files were placed (results/
  // remeasure-notes.csv, form replaced). No row of a table shows them.
  std::vector<DocsFile> replaced;
};

// The paths of the committed files that the rows of results/remeasure-notes.csv read, for the
// caller to read into DocsInputs::note_files. A path that is missing is refused by render_docs.
std::vector<std::string> remeasure_note_reads(std::string_view notes);

// The sentence under the notes for the commits they name, in order, that have a row of
// scripts/commit_ids.csv (its text in commit_ids), each with the commit its row gives; empty when
// none has one. Refused when the map's header is not cited_id,commit,tree or a row has not three
// fields.
std::expected<std::string, std::string> cited_commits_sentence(
    const std::vector<std::string>& commits, std::string_view commit_ids);

// One kind of number on the generated pages: how many there are, and whether a check holds
// them (recomputes them from a committed results or reference file, or ties them to the words of
// BENCHMARKS.md) or none does (they are copied from a hand-written table). A number is a run of
// digits, joined across a '.' or ',' between digits and an exponent "e6" or "e-6", with no
// letter, digit or '_' on either side and no "<letter>-" before it, so an id like AAD-1, a
// commit like 8bb2116 and a stamp like 20261117T070836Z are not numbers.
struct InventoryRow {
  std::string kind;
  bool held = false;
  std::string by;  // what holds them, or why none does
  std::size_t numbers = 0;
};

// The numbers of a text as written, in order, and how many there are.
std::vector<std::string> numbers_of(std::string_view text);
std::size_t count_numbers(std::string_view text);

// A headline row's computed figure, for the write-up's missed rows: its target, host and key
// (verdicts.csv's `headline` column), kind and direction, its cells as RESULTS.md prints them,
// and the figure and bar as numbers.
struct HeadlineFigure {
  std::string target;
  std::string host;
  std::string key;
  std::string kind;
  std::string better;
  std::string measured;
  std::string bar;
  std::string verdict;
  double value = 0.0;
  double target_value = 0.0;
};

// Registered run 5's files and verdict rows on each host that has a later window than the first:
// what the lines of the pages by hand are held to say of the windows they read.
struct RunWindowReads {
  struct File {
    std::string host;
    std::size_t window = 0;  // its place among the host's windows by their start, 0 the first
    std::string date;        // of that window's start
    std::string step;        // the step whose row it is; empty for a later window's control
  };
  struct Row {
    std::string target;
    std::string host;
    std::string condition;
    std::string words;  // windows_words of its files
  };
  std::map<std::string, File, std::less<>> files;             // by path from the root
  std::map<std::string, std::string, std::less<>> summaries;  // the run's summary, by path -> host
  std::vector<Row> rows;  // the verdict rows whose files are of different windows
};

// What a sentence or cell that reads steps of different windows says of them, given the date of
// each window; nothing for no date.
std::string windows_words(const std::vector<std::string>& dates);

struct Docs {
  std::string headline;     // the README block with the verdict counts, ending in a newline
  std::string fault_count;  // the README's count of faults, fault_count_sentence
  std::string results_md;   // the whole of RESULTS.md
  // Every number of headline, fault_count and results_md by kind; the last row is the
  // generator's own text, what no other row counts, so the rows add up to every number on them.
  std::vector<InventoryRow> inventory;
  // The numbers of BENCHMARKS.md, a page by hand, on the lines results/benchmarks-figures.csv
  // covers: on neither generated page, so counted apart from them.
  std::vector<InventoryRow> hand_inventory;
  std::string counts;                   // the line of every target's counts by machine
  std::vector<HeadlineFigure> figures;  // every computed headline row
  RunWindowReads windows;               // what WRITEUP.md's check needs of run 5's windows
};

std::expected<Docs, std::string> render_docs(const DocsInputs& inputs);

// The README's first screen, its link targets left out, holds no clock reading (07:08,
// 20261117T070836Z), no bare hash (8bb2116) and no target id but in brackets after its words.
std::expected<void, std::string> check_first_screen(std::string_view text);

// The first line, counted from 1, where two texts differ, or 0 if they are equal.
std::size_t first_difference_line(std::string_view a, std::string_view b);

}  // namespace aadp::results

#endif  // AADP_RESULTS_DOCS_HPP_
