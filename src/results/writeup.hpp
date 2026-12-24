// WRITEUP.md's generated blocks and its figures check. The docs tool fills two blocks of the
// hand-written page and checks every number of its hand-written text:
//
//   <!-- GENERATED: scoreboard -->       every target's counts by machine, from verdicts.csv
//   <!-- GENERATED: missed targets -->   one row for each target with a missed row in
//                                        verdicts.csv, grouped as results/missed-why.csv says
//
// Each marker is the block's start; the tool writes the block after it and an
// "<!-- END GENERATED: <name> -->" line, and --check compares what is there with a fresh
// generation. The rest of the page is the writer's, which the tool never writes.
//
//   results/missed-groups.csv   group,name,sentence: at most five groups, each with its heading
//                               and a paragraph of at most 60 words, in the page's order
//   results/missed-why.csv      target,group,shown_linux_zen1,shown_mac_m4max,shown_any,why:
//                               one row for each target with a missed row; shown_<machine> is
//                               the condition, as verdicts.csv has it, of the row the block shows
//                               for that machine ("(none)" for the empty condition, empty where
//                               the target is missed on no row there); why is at most 40 words
//   results/writeup-figures.csv page,line,text,kind,file,cells: a figure of a page, on line
//                               `line` of `page`, as written (`text`, which must be on that line),
//                               with what it is read from (see the kinds below). `page` is
//                               WRITEUP.md, README.md, results/missed-why.csv (its why cells) or
//                               results/missed-groups.csv (names and paragraphs). Every number of
//                               every hand-written line of the three but README.md must be in the
//                               text of a row of its line; a README.md row is checked where it is.
#ifndef AADP_RESULTS_WRITEUP_HPP_
#define AADP_RESULTS_WRITEUP_HPP_

#include <cstddef>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "results/docs.hpp"

namespace aadp::results {

inline constexpr std::string_view kWhyHeader =
    "target,group,shown_linux_zen1,shown_mac_m4max,shown_any,why";
inline constexpr std::string_view kGroupsHeader = "group,name,sentence";
inline constexpr std::string_view kFiguresHeader = "page,line,text,kind,file,cells";
inline constexpr std::size_t kMinWords = 2500;
inline constexpr std::size_t kMaxWords = 4000;

// A figure's kinds, by what `cells` names in `file`:
//   ratio    "<benchmark>;<benchmark>": the two mean real times' quotient
//   time_ms  "<benchmark>": its mean real time in ms
//   cell     "<report table>;<row key>;<column>": the cell as the file holds it
//   field    "<header key>", or "<aad workload>;<key>": the value as the file holds it
//   heading  file BENCHMARKS.md, cells a target id: a number of that target's heading
//   cv       "<benchmark>": its cv aggregate (Google Benchmark's coefficient of variation of
//            its real time), in percent
//   literal  no file; `cells` says why the number is not read from one (a year, a count of
//            the page's own rows, a figure of another author)
// A computed value is rounded to the decimals `text` has, with its thousands commas if it has
// them, and must then read as `text`. A file may be under a folder of a host's directory. A
// ratio or time_ms figure that reads a row whose cv is at or above kUnsteadyCv carries that row's
// mark "(unsteady, cv X.X%)" (results/table.hpp) at each place its line gives it as a number of
// its own: after it, with no other number between, the marks of the rows it reads following one
// another.
struct WriteupInputs {
  std::string page;        // WRITEUP.md
  std::string why;         // results/missed-why.csv
  std::string groups;      // results/missed-groups.csv
  std::string figures;     // results/writeup-figures.csv
  std::string verdicts;    // results/verdicts.csv
  std::string stated;      // results/stated.csv
  std::string benchmarks;  // BENCHMARKS.md
  std::string readme;      // README.md: a figure may be on one of its hand-written lines
  Docs docs;               // the generated pages: the scoreboard line, the headline figures and
                           // the windows of registered run 5's rows
  // Every results file the figures may read, by its path from the root ("results/<host>/...",
  // including the folders under a host that the pages do not read).
  std::map<std::string, std::string, std::less<>> files;
};

// One page's figures in a table of results/writeup-figures.csv's schema and kinds: the table's
// text and path, the page its rows are of, and the lines it covers (number from 1 -> text).
struct PageFigures {
  std::string csv;
  std::string csv_path;
  std::string page;
  std::map<std::size_t, std::string> lines;
};

// Every number of each covered line is in the text of a row for that line; each row is of the
// page and of a covered line, its text is on that line, and it reads as written from what it
// names (`files`, by path from the root; `benchmarks` for the kind heading), or is a literal with
// its reason. Returns how many numbers the rows read and how many the literal rows give.
struct FigureCounts {
  std::size_t read = 0;
  std::size_t literal = 0;
};

// An inline link whose text opens at `at` ('['): `close`, the first ']' after it, which "("
// follows, and `end`, the next ')', which ends the link's destination, holding no space unless
// `spaces`. Both are npos where `at` opens no such link. A destination is read neither for
// numbers nor for words (spaces or not), nor, in a covered section of BENCHMARKS.md, for a host's
// label (with no space).
struct InlineLink {
  std::size_t close = std::string_view::npos;
  std::size_t end = std::string_view::npos;
};

InlineLink inline_link(std::string_view text, std::size_t at, bool spaces);

// The inline link (inline_link) at `at` as a reader sees one, or npos both: none where `code` (`at`
// is in a code span: an odd number of backticks before it), where the '[' is escaped ("\\["), or
// where the link's "]" closes a code span opened in its text or its destination holds a backtick.
// Both the figures' reading (readable) and the host labels' (BENCHMARKS.md's covered sections)
// skip only such a link's destination.
InlineLink shown_link(std::string_view text, std::size_t at, bool code, bool spaces);

std::expected<FigureCounts, std::string> check_page_figures(
    const PageFigures& in, const std::map<std::string, std::string, std::less<>>& files,
    std::string_view benchmarks);

// The lines of pages by hand: page -> line, from 1 -> its text.
using HandLines = std::map<std::string, std::map<std::size_t, std::string>, std::less<>>;

// A line as a reader sees it: without its comments, one that is not closed on it cut to its end,
// its unfilled markers and the destinations of its links.
std::string seen_text(std::string_view text);

// Each of `lines` that reads rows of registered run 5 of different windows says so, in
// windows_words, where a reader sees it (seen_text). The lines of one paragraph or list item of a
// page, wrapped, are read as one. A line reads what the rows of the figures table (`csv`, at
// `csv_path`) on it read (the file a row names or, for a cell of the run's summary, the step or the
// file its row is of, and the windows that row gives; but a cell read from one step alone is of
// that step, and one that the summary copies from a compiler's record of none), and each file of
// the run it names.
std::expected<void, std::string> check_windows_said(
    std::string_view csv, std::string_view csv_path, const HandLines& lines,
    const RunWindowReads& windows, const std::map<std::string, std::string, std::less<>>& files);

// The files that the rows of a figures table (`csv`, in results/writeup-figures.csv's schema, at
// `csv_path`) read, as the figures check reads its rows: each file a row names, by path -> the
// page a reader sees the row on -> how many rows. The rows of results/missed-why.csv and
// results/missed-groups.csv are seen on WRITEUP.md, which shows the why cells and the paragraphs.
using FigureReads =
    std::map<std::string, std::map<std::string, std::size_t, std::less<>>, std::less<>>;

std::expected<FigureReads, std::string> figure_reads(std::string_view csv,
                                                     std::string_view csv_path);

// A mark a `cv` row holds (cv_marks), and the texts of the figures it holds it after: those of the
// rows of the table on the cv row's page and line, of a kind read from a file's times or cells
// (not cv, literal or heading), that read the cv row's file and name its row among their cells.
struct CvHold {
  std::string mark;
  std::vector<std::string> figures;
};

// The marks "(unsteady, cv X.X%)" that the `cv` rows of a figures table (`csv`) hold on `page`,
// by line: for each such row whose text is the cv its file gives its row, at or above
// kUnsteadyCv, as the mark writes it, that mark, with the figures of its row on that line. A row
// that does not read so holds none.
std::multimap<std::size_t, CvHold> cv_marks(
    std::string_view csv, std::string_view page,
    const std::map<std::string, std::string, std::less<>>& files);

// The readable words of the page: prose outside tables, markers, comments and slots; headings;
// the why cells; the group paragraphs. A word is a whitespace token with a letter or a digit,
// after link targets, markers and comments are removed.
struct WordCounts {
  std::size_t prose = 0;
  std::size_t headings = 0;
  std::size_t why = 0;
  std::size_t paragraphs = 0;
  [[nodiscard]] std::size_t total() const { return prose + headings + why + paragraphs; }
};

struct Writeup {
  std::string page;
  WordCounts words;
  // "<target> on <machine>": a shown row the check could not compare with the target's other
  // misses there, so that it is the largest is not held.
  std::vector<std::string> largest_not_held;
};

// WRITEUP.md with its two blocks generated, or why it cannot be.
std::expected<Writeup, std::string> render_writeup(const WriteupInputs& inputs);

// The words of a text as the length rule counts them.
std::size_t word_count(std::string_view text);

// The first unfilled "{{slot:...}}" or "{{check:...}}" of a committed page, or empty: a slot
// waits for a figure, a check marker for the writer's words; nothing fills either.
std::string unfilled_slot(std::string_view page);

}  // namespace aadp::results

#endif  // AADP_RESULTS_WRITEUP_HPP_
