#include "results/writeup.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "results/docs.hpp"
#include "results/results_file.hpp"

namespace aadp::results {
namespace {

// 2,500 words of prose, so the page is within the length rule.
std::string filler() {
  std::string out;
  for (int i = 0; i < 2500; ++i) {
    out += i == 0 ? "word" : " word";
  }
  return out;
}

// Line 5 holds the page's one checked figure and its year.
std::string page() {
  return "# A write-up\n\n## Where the time goes\n\nThe tape takes 2.00 pricings, in 2026.\n\n" +
         filler() +
         "\n\n## Every missed target\n\n<!-- GENERATED: scoreboard -->\n\n"
         "<!-- GENERATED: missed targets -->\n\n## After\n\nNothing.\n";
}

constexpr std::string_view kVerdicts =
    "target,host,condition,verdict,basis,files,headline,withdrawn,rerun,note\n"
    "AAD-5,linux-zen1,,missed,files,results/linux-zen1/a.txt,,,,\n"
    "AAD-5,mac-m4max,,met,files,results/mac-m4max/b.txt,,,,\n"
    "MC-1,linux-zen1,scalar,missed,files,results/linux-zen1/a.txt,step scalar,,,\n"
    "MC-1,linux-zen1,lanes,missed,files,results/linux-zen1/a.txt,step lanes,,,\n"
    "MC-1,mac-m4max,,missed,files,results/mac-m4max/b.txt,,,,\n"
    "RNG-3,any,,missed,test,T.N,,,,\n";

constexpr std::string_view kStated =
    "target,host,condition,stated\n"
    "AAD-5,linux-zen1,,1.72 against 1.5\n"
    "MC-1,mac-m4max,,slower than the bar\n"
    "RNG-3,any,,1.4 times\n";

constexpr std::string_view kBenchmarks =
    "### AAD-5: skip the tape: at most 1.5\n### MC-1: a path step: 3.80 ns\n"
    "### RNG-3: inverse normal\n";

constexpr std::string_view kGroups =
    "group,name,sentence\n"
    "design-cost,Design costs,\"The gap sits in the tape, by its split.\"\n"
    "other-hardware,Other hardware,The bar was set on another chip.\n";

constexpr std::string_view kWhy =
    "target,group,shown_linux_zen1,shown_mac_m4max,shown_any,why\n"
    "AAD-5,design-cost,(none),,,slow tape\n"
    "MC-1,other-hardware,scalar,(none),,the bar's chip is faster\n"
    "RNG-3,design-cost,,,(none),the table's precision\n";

constexpr std::string_view kFigures =
    "page,line,text,kind,file,cells\n"
    "WRITEUP.md,5,2.00,ratio,results/linux-zen1/a.txt,w.tape;w.price\n"
    "WRITEUP.md,5,2026,literal,,the year of the runs\n";

HeadlineFigure step(std::string key, double value, std::string measured) {
  return {.target = "MC-1",
          .host = "linux-zen1",
          .key = std::move(key),
          .kind = "ns_per_step",
          .better = "below",
          .measured = std::move(measured),
          .bar = "3.80 ns",
          .verdict = "missed",
          .value = value,
          .target_value = 3.80};
}

std::string file_text() {
  ResultsFile raw = testing::raw_file();
  for (ResultsSection& s : raw.sections) {
    if (s.name == kBenchmarkSection) {
      s.body =
          "{\"benchmarks\": [{\"run_name\": \"w.price/manual_time\", \"aggregate_name\": \"mean\", "
          "\"time_unit\": \"ns\", \"real_time\": 2e6}, {\"run_name\": \"w.tape/manual_time\", "
          "\"aggregate_name\": \"mean\", \"time_unit\": \"ns\", \"real_time\": 4e6}]}\n";
    }
  }
  return testing::text_of(raw);
}

WriteupInputs inputs() {
  WriteupInputs in;
  in.page = page();
  in.why = std::string(kWhy);
  in.groups = std::string(kGroups);
  in.figures = std::string(kFigures);
  in.verdicts = std::string(kVerdicts);
  in.stated = std::string(kStated);
  in.benchmarks = std::string(kBenchmarks);
  in.docs.counts = "Every target, by machine: Zen 1, 2 judged.\n";
  in.docs.figures = {step("step scalar", 45.0, "45 ns"), step("step lanes", 20.0, "20 ns")};
  in.files["results/linux-zen1/a.txt"] = file_text();
  in.files["results/linux-zen1/iteration/s.txt"] = testing::text_of(testing::raw_report_file());
  return in;
}

bool has(const std::string& text, std::string_view part) { return text.contains(part); }

std::string refusal(const WriteupInputs& in) {
  const auto out = render_writeup(in);
  return out ? std::string("accepted") : out.error();
}

TEST(Writeup, FillsBothBlocksOneRowATarget) {
  const auto out = render_writeup(inputs());
  ASSERT_TRUE(out.has_value()) << out.error();
  const std::string& page = out->page;
  EXPECT_TRUE(has(page,
                  "<!-- GENERATED: scoreboard -->\n\nEvery target, by machine: Zen 1, 2 "
                  "judged.\n\n<!-- END GENERATED: scoreboard -->"))
      << page;
  EXPECT_TRUE(has(page,
                  "<!-- GENERATED: missed targets -->\n\n### Design costs\n\nThe gap sits in "
                  "the tape, by its split.\n\n| target | Zen 1 | M4 Max | by a test | why |\n"
                  "|---|---|---|---|---|\n"
                  "| skip the tape: at most 1.5 (AAD-5) | \"1.72 against 1.5\" | - | - | "
                  "slow tape |\n"
                  "| inverse normal (RNG-3) | - | - | \"1.4 times\" | the table's precision |\n"
                  "\n### Other hardware\n\nThe bar was set on another chip.\n\n"))
      << page;
  EXPECT_TRUE(has(page,
                  "| a path step: 3.80 ns (MC-1) | scalar: 45 ns against 3.80 ns, missed; "
                  "and 1 more | \"slower than the bar\" | - | the bar's chip is faster |\n"))
      << page;
  EXPECT_TRUE(has(page, "<!-- END GENERATED: missed targets -->\n\n## After\n\nNothing.\n"));
  EXPECT_TRUE(out->largest_not_held.empty());
  WriteupInputs again = inputs();
  again.page = page;
  EXPECT_EQ(render_writeup(again).value_or(Writeup{}).page, page);
}

// Prose and headings of the hand-written page, the why cells and the group paragraphs; tables,
// link targets, comments and markers are not words.
TEST(Writeup, CountsTheReadableWords) {
  const auto out = render_writeup(inputs());
  ASSERT_TRUE(out.has_value()) << out.error();
  EXPECT_EQ(out->words.prose, 2508U);
  EXPECT_EQ(out->words.headings, 10U);
  EXPECT_EQ(out->words.why, 10U);
  EXPECT_EQ(out->words.paragraphs, 16U);
  EXPECT_EQ(word_count("A [linked page](RESULTS.md) <!-- a note --> {{check:x}} costs 1.5 — so"),
            6U);
  EXPECT_EQ(word_count("[two words](a target with spaces)"), 2U);
  WriteupInputs again = inputs();
  again.page = out->page + "| a | table | row |\n";
  EXPECT_EQ(render_writeup(again).value_or(Writeup{}).words.total(), out->words.total());
}

TEST(Writeup, RefusesAPageOutsideTheLengthRule) {
  WriteupInputs in = inputs();
  in.page.replace(in.page.find(filler()), filler().size(), "Short.");
  EXPECT_EQ(refusal(in),
            "WRITEUP.md: 45 readable words (prose 9, headings 10, why cells 10, group "
            "paragraphs 16), outside 2500 to 4000");
  in = inputs();
  in.page.replace(in.page.find(filler()), filler().size(), filler() + " " + filler());
  EXPECT_TRUE(has(refusal(in), "WRITEUP.md: 5044 readable words")) << refusal(in);
}

// The groups, their names and order, are the table's; each group holds a row.
TEST(Writeup, TheGroupsAreReadFromTheirTable) {
  WriteupInputs in = inputs();
  in.groups =
      "group,name,sentence\nother-hardware,Bars elsewhere,One.\n"
      "design-cost,The tape's design,Two.\n";
  const auto out = render_writeup(in);
  ASSERT_TRUE(out.has_value()) << out.error();
  EXPECT_LT(out->page.find("### Bars elsewhere\n\nOne."),
            out->page.find("### The tape's design\n\nTwo."));
  in.groups += "unused,Never shown,Three.\n";
  EXPECT_EQ(refusal(in),
            "results/missed-groups.csv: the group unused holds no row of "
            "results/missed-why.csv");
  in.groups = "group,name,sentence\n";
  for (const std::string_view id : {"a", "b", "c", "d", "e", "design-cost"}) {
    in.groups += std::string(id) + ",N,S.\n";
  }
  EXPECT_EQ(refusal(in), "results/missed-groups.csv: 6 groups, more than 5");
  in = inputs();
  in.groups.replace(in.groups.find("The bar was set"), 32, filler().substr(0, 61 * 5 - 1));
  EXPECT_EQ(refusal(in),
            "results/missed-groups.csv: line 3: the paragraph of other-hardware has "
            "61 words, more than 60");
}

TEST(Writeup, RefusesAMissedTargetWithNoRowOrNoShownRowForAMachine) {
  WriteupInputs in = inputs();
  in.why.erase(in.why.find("AAD-5"), in.why.find("MC-1") - in.why.find("AAD-5"));
  EXPECT_EQ(refusal(in),
            "results/verdicts.csv: AAD-5 is missed, and results/missed-why.csv has no row for it");
  in = inputs();
  in.why.replace(in.why.find("scalar,(none)"), 13, "scalar,");
  EXPECT_EQ(refusal(in),
            "results/verdicts.csv: MC-1 is missed on mac-m4max, and "
            "results/missed-why.csv shows no row of it there");
}

TEST(Writeup, RefusesAShownRowThatIsNoMissedRow) {
  WriteupInputs in = inputs();
  in.why.replace(in.why.find("scalar,(none)"), 6, "fast");
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 3: \"fast\" is not a missed row of MC-1 on "
            "linux-zen1 in results/verdicts.csv");
  in = inputs();
  in.why.replace(in.why.find("design-cost,(none),,"), 20, "design-cost,(none),(none),");
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 2: \"(none)\" is not a missed row of AAD-5 "
            "on mac-m4max in results/verdicts.csv");
  in = inputs();
  in.why += "AAD-1,design-cost,x,,,why\n";
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 5: AAD-1 is missed on no host in "
            "results/verdicts.csv");
  in = inputs();
  in.why += "AAD-5,design-cost,(none),,,again\n";
  EXPECT_EQ(refusal(in), "results/missed-why.csv: line 5: a second row for AAD-5");
}

TEST(Writeup, RefusesAnUnknownGroupAndALongWhy) {
  WriteupInputs in = inputs();
  in.why.replace(in.why.find("MC-1,other-hardware"), 19, "MC-1,other-machines");
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 3: MC-1 is in the group other-machines, "
            "which results/missed-groups.csv does not name");
  in = inputs();
  in.why.replace(in.why.find("slow tape"), 9, filler().substr(0, 41 * 5 - 1));
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 2: the why of AAD-5 has 41 words; it needs "
            "1 to 40");
}

// Where every missed row of a machine has a figure of one kind, the row shown is the largest
// miss; where they do not compare, the tool says the largest is not held.
TEST(Writeup, TheShownRowIsTheLargestMissWhereTheRowsCompare) {
  WriteupInputs in = inputs();
  in.why.replace(in.why.find("scalar,(none)"), 6, "lanes");
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 3: MC-1 on linux-zen1 shows \"lanes\", and "
            "\"scalar\" misses by more");
  // A stretch that misses by more is set aside while a row that is not a stretch misses.
  in = inputs();
  in.verdicts +=
      "MC-1,linux-zen1,lanes: stretch,missed,files,results/linux-zen1/a.txt,step stretch,,,\n";
  in.docs.figures.push_back(step("step stretch", 90.0, "90 ns"));
  EXPECT_EQ(refusal(in), "accepted");
  in = inputs();
  in.docs.figures.pop_back();
  const auto out = render_writeup(in);
  ASSERT_TRUE(out.has_value()) << out.error();
  EXPECT_EQ(out->largest_not_held, std::vector<std::string>{"MC-1 on linux-zen1"});
}

// inputs() on a host whose registered run 5 has two windows: a.txt is of the first, b.txt (the same
// text) of a later one, whose dates `in.docs.windows` has.
WriteupInputs two_windows() {
  WriteupInputs in = inputs();
  in.files["results/linux-zen1/b.txt"] = file_text();
  in.docs.windows.files["results/linux-zen1/a.txt"] = {
      .host = "linux-zen1", .window = 0, .date = "2026-01-02", .step = "simd-math-exp-novec"};
  in.docs.windows.files["results/linux-zen1/b.txt"] = {
      .host = "linux-zen1", .window = 1, .date = "2026-01-05", .step = "simd-math-exp-plain"};
  in.docs.windows.summaries = {{"results/linux-zen1/records/simd-rerun-summary.txt", "linux-zen1"}};
  return in;
}

const std::string& two_windows_words() {
  static const std::string kWords = windows_words({"2026-01-02", "2026-01-05"});
  return kWords;
}

// Rule (5) of registered run 5's later windows on the missed targets' table: the cell of a row
// whose files are of two windows says so, whether its words are a headline's or a line's quote.
TEST(Writeup, AMissedRowOnFilesOfTwoWindowsSaysSoInItsCell) {
  WriteupInputs in = two_windows();
  EXPECT_FALSE(has(render_writeup(in).value_or(Writeup{}).page, "different windows"));
  const std::string& words = two_windows_words();
  EXPECT_EQ(words,
            "rows of different windows, of 2026-01-02 and 2026-01-05 (the summary's table of the "
            "windows, `rerun_windows`)");
  for (const auto& [target, condition] : {std::pair{"MC-1", "scalar"}, std::pair{"AAD-5", ""}}) {
    in.docs.windows.rows.push_back(
        {.target = target, .host = "linux-zen1", .condition = condition, .words = words});
  }
  const auto out = render_writeup(in);
  ASSERT_TRUE(out.has_value()) << out.error();
  EXPECT_TRUE(has(out->page, "| scalar: 45 ns against 3.80 ns, missed; " + words +
                                 "; and 1 more | \"slower than the bar\" |"))
      << out->page;
  EXPECT_TRUE(has(out->page, "| \"1.72 against 1.5\"; " + words + " | - | - |")) << out->page;
}

// And on the lines by hand of WRITEUP.md, README.md and the missed tables: a line whose rows of
// results/writeup-figures.csv read files of the two windows, or that names one of each.
TEST(Writeup, ALineByHandThatReadsTwoWindowsSaysSo) {
  const std::string& words = two_windows_words();
  const std::string needs =
      " reads rows of registered run 5 of different windows and does not say so: it needs the "
      "words \"" +
      words + "\"";
  const std::string line = "2.00 pricings, in 2026.";
  const std::string second = "WRITEUP.md,5,2.00,ratio,results/linux-zen1/b.txt,w.tape;w.price\n";
  WriteupInputs in = two_windows();
  EXPECT_EQ(refusal(in), "accepted");
  in.figures += second;
  EXPECT_EQ(refusal(in), "WRITEUP.md: line 5" + needs);
  const std::size_t at = in.page.find(line);
  ASSERT_NE(at, std::string::npos) << in.page;
  in.page.insert(at + line.size(), " These are " + words + ".");
  in.figures +=
      "WRITEUP.md,5,2026-01-02,literal,,a date\nWRITEUP.md,5,2026-01-05,literal,,a date\n";
  EXPECT_EQ(refusal(in), "accepted");
  // In a comment, a reader sees none of it.
  in = two_windows();
  in.figures += second;
  in.page.insert(at + line.size(), " <!-- These are " + words + ". -->");
  EXPECT_EQ(refusal(in), "WRITEUP.md: line 5" + needs);

  // Nor in one that is not closed on the line.
  in = two_windows();
  in.figures += second;
  in.page.insert(at + line.size(), " <!-- These are " + words + ".");
  in.figures +=
      "WRITEUP.md,5,2026-01-02,literal,,a date\nWRITEUP.md,5,2026-01-05,literal,,a date\n";
  EXPECT_EQ(refusal(in), "WRITEUP.md: line 5" + needs);

  in = two_windows();
  in.why.replace(in.why.find("slow tape"), 9, "slow in a.txt and b.txt");
  EXPECT_EQ(refusal(in), "results/missed-why.csv: line 2" + needs);
  in = two_windows();
  in.readme += "The files are a.txt and b.txt.\n";
  EXPECT_EQ(refusal(in),
            "README.md: line " + std::to_string(std::ranges::count(in.readme, '\n')) + needs);
  // The same files on hosts of their own are of no two windows of one run.
  in.docs.windows.files["results/linux-zen1/b.txt"].host = "mac-m4max";
  EXPECT_EQ(refusal(in), "accepted");
}

// A sentence wrapped over lines is read whole, and may say so on any of them; two list items, or
// two paragraphs, are two.
TEST(Writeup, AWrappedSentenceThatReadsTwoWindowsSaysSo) {
  const std::string& words = two_windows_words();
  const auto page = [](std::string_view added) {
    WriteupInputs in = two_windows();
    in.readme += "\n" + std::string(added);
    return in;
  };
  const WriteupInputs base = two_windows();
  const std::string line =
      "README.md: line " + std::to_string(std::ranges::count(base.readme, '\n') + 2) +
      " reads rows of registered run 5 of different windows and does not say so: ";
  for (const std::string_view wrapped :
       {"The first is a.txt\nand the second b.txt.\n", "- The first is a.txt\n  and b.txt.\n",
        "1. The first is a.txt,\n   the second\n   b.txt.\n"}) {
    EXPECT_TRUE(refusal(page(wrapped)).starts_with(line)) << wrapped;
  }
  EXPECT_EQ(refusal(page("In a.txt\nand b.txt.\n<!-- " + words + " -->\n")).substr(0, line.size()),
            line);
  const std::size_t space = words.find(" and ");
  WriteupInputs said = page("In a.txt\nand b.txt, " + words.substr(0, space) + "\n" +
                            words.substr(space + 1) + ".\n");
  const std::size_t at = static_cast<std::size_t>(std::ranges::count(base.readme, '\n')) + 3;
  said.figures += "README.md," + std::to_string(at) + ",2026-01-02,literal,,a date\nREADME.md," +
                  std::to_string(at + 1) + ",2026-01-05,literal,,a date\n";
  EXPECT_EQ(refusal(said), "accepted");
  for (const std::string_view apart :
       {"The first is a.txt.\n\nThe second is b.txt.\n", "- a.txt\n- b.txt\n",
        "1. a.txt\n2. b.txt\n", "# a.txt\nb.txt\n", "| a.txt |\n| b.txt |\n"}) {
    EXPECT_EQ(refusal(page(apart)), "accepted") << apart;
  }
}

TEST(Writeup, RefusesAnUnfilledSlot) {
  WriteupInputs in = inputs();
  in.page += "It costs {{slot:a-call-cycles-exp}} cycles.\n";
  EXPECT_EQ(refusal(in), "WRITEUP.md: an unfilled {{slot:a-call-cycles-exp}}");
  EXPECT_EQ(unfilled_slot("a {{slot:x}} b"), "{{slot:x}}");
  EXPECT_EQ(unfilled_slot("a {{check:x}} b"), "{{check:x}}");
  EXPECT_EQ(unfilled_slot("a {{check:x}} {{slot:y}}"), "{{check:x}}");
  in = inputs();
  in.page += "A check reads this page; {{check:what-it-does-not-read}}.\n";
  EXPECT_EQ(refusal(in), "WRITEUP.md: an unfilled {{check:what-it-does-not-read}}");
}

// Every number of a hand-written line is in a row for that line, each row's text is on its line,
// and a row that names a file reads as written from it, a summary under a host's folder included.
TEST(Writeup, EveryNumberIsReadFromItsFileOrNamedALiteral) {
  WriteupInputs in = inputs();
  in.page.replace(in.page.find("2.00 pricings"), 4, "2.01");
  EXPECT_EQ(refusal(in),
            "WRITEUP.md: line 5: 2.01 is in no row of results/writeup-figures.csv "
            "for that line");
  in.figures.replace(in.figures.find(",5,2.00,"), 8, ",5,2.01,");
  EXPECT_EQ(refusal(in),
            "results/writeup-figures.csv: line 2: 2.01 is written, and "
            "results/linux-zen1/a.txt gives 2.00");
  in = inputs();
  in.figures += "WRITEUP.md,9,7,literal,,a count\n";
  EXPECT_EQ(refusal(in),
            "results/writeup-figures.csv: line 4: \"7\" is not on line 9 of WRITEUP.md");
  in = inputs();
  in.figures += "WRITEUP.md,13,7,literal,,a count\n";
  EXPECT_EQ(refusal(in),
            "results/writeup-figures.csv: line 4: WRITEUP.md has no hand-written "
            "line 13");
  in = inputs();
  in.why.replace(in.why.find("slow tape"), 9, "slow tape at 1.72");
  EXPECT_EQ(refusal(in),
            "results/missed-why.csv: line 2: 1.72 is in no row of "
            "results/writeup-figures.csv for that line");
  in.figures += "results/missed-why.csv,2,1.72,literal,,a quote of the source\n";
  EXPECT_EQ(refusal(in), "accepted");
  in = inputs();
  in.page += "The fit's error is 0.12.\n";
  const std::size_t line = static_cast<std::size_t>(std::ranges::count(in.page, '\n'));
  in.figures += "WRITEUP.md," + std::to_string(line) +
                ",0.12,cell,results/linux-zen1/iteration/s.txt,fit_error;202411;rmse\n";
  const auto out = render_writeup(in);
  EXPECT_TRUE(out.has_value() || has(out.error(), "s.txt")) << out.error();
}

// file_text() with a cv aggregate for w.price and for w.tape, each a fraction as written.
std::string file_text_cv(std::string_view price, std::string_view tape) {
  std::string text = file_text();
  const std::string aggregates =
      R"({"run_name": "w.price/manual_time", "aggregate_name": "cv", "time_unit": "ns", )"
      R"("real_time": )" +
      std::string(price) +
      R"(}, {"run_name": "w.tape/manual_time", "aggregate_name": "cv", "time_unit": "ns", )"
      R"("real_time": )" +
      std::string(tape) + "}, ";
  text.insert(text.find(R"({"run_name": "w.price/manual_time")"), aggregates);
  return text;
}

// The page with line 5's sentence after "The tape takes " as `words`.
WriteupInputs marked_inputs(std::string_view words, std::string_view rows) {
  WriteupInputs in = inputs();
  in.files["results/linux-zen1/a.txt"] = file_text_cv("0.228", "0.01");
  in.page.replace(in.page.find("2.00 pricings, in 2026."), 23, words);
  in.figures += rows;
  return in;
}

constexpr std::string_view kUnmarked =
    "results/writeup-figures.csv: line 2: 2.00 reads an unsteady row of results/linux-zen1/a.txt, "
    "and line 5 of WRITEUP.md does not give it ";

// A ratio or time_ms figure that reads the times of a row whose cv is 5% or more carries that
// row's mark after it in its cell, with no other number between, at each place its line gives it as
// a number of its own; a ratio of two such rows carries both marks.
TEST(Writeup, AFigureReadingAnUnsteadyRowCarriesItsMarkAtEachPlace) {
  const std::string mark =
      "the mark (unsteady, cv 22.8%) after it in its cell, with no other number between";
  constexpr std::string_view kCv = "WRITEUP.md,5,22.8,cv,results/linux-zen1/a.txt,w.price\n";
  EXPECT_EQ(refusal(marked_inputs("2.00 pricings, in 2026.", "")), std::string(kUnmarked) + mark);
  EXPECT_EQ(refusal(marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026.", kCv)),
            "accepted");
  EXPECT_EQ(refusal(marked_inputs("2.00 pricings in 2026 (unsteady, cv 22.8%).", kCv)),
            std::string(kUnmarked) + mark);
  EXPECT_EQ(
      refusal(marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026, and 2.00 again.", kCv)),
      std::string(kUnmarked) + mark);
  // A longer number that begins with the figure is not a place of it.
  EXPECT_EQ(refusal(marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026, and 2.005 else.",
                                  std::string(kCv) + "WRITEUP.md,5,2.005,literal,,a bound\n")),
            "accepted");
  const WriteupInputs mis = marked_inputs("2.00 (unsteady, cv 22.9%) pricings, in 2026.",
                                          "WRITEUP.md,5,22.9,literal,,a cv\n");
  EXPECT_EQ(refusal(mis), std::string(kUnmarked) + mark);

  // A time_ms figure of the unsteady row: 2e6 ns is 2.00 ms.
  WriteupInputs time = marked_inputs("2.00 pricings, in 2026.", "");
  time.figures.replace(time.figures.find("2.00,ratio"), 10, "2.00,time_ms");
  time.figures.replace(time.figures.find("w.tape;w.price"), 14, "w.price");
  EXPECT_EQ(refusal(time), std::string(kUnmarked) + mark);
  time.page.replace(time.page.find("2.00 pricings"), 4, "2.00 (unsteady, cv 22.8%)");
  time.figures += kCv;
  EXPECT_EQ(refusal(time), "accepted");

  // Both rows of a ratio unsteady: both marks, following one another.
  WriteupInputs both =
      marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026.",
                    std::string(kCv) + "WRITEUP.md,5,7.0,cv,results/linux-zen1/a.txt,w.tape\n");
  both.files["results/linux-zen1/a.txt"] = file_text_cv("0.228", "0.07");
  EXPECT_EQ(refusal(both),
            std::string(kUnmarked) +
                "the mark (unsteady, cv 7.0%) after it in its cell, with no other number between");
  both.page.replace(both.page.find("22.8%)"), 6, "22.8%) (unsteady, cv 7.0%)");
  EXPECT_EQ(refusal(both), "accepted");
  // The first row's mark alone does not stand for the second's.
  WriteupInputs first = marked_inputs("2.00 (unsteady, cv 7.0%) pricings, in 2026.",
                                      "WRITEUP.md,5,7.0,cv,results/linux-zen1/a.txt,w.tape\n");
  first.files["results/linux-zen1/a.txt"] = file_text_cv("0.228", "0.07");
  EXPECT_EQ(refusal(first), std::string(kUnmarked) + mark);
}

constexpr std::string_view kCvRow = "WRITEUP.md,5,22.8,cv,results/linux-zen1/a.txt,w.price\n";

std::string unasked(std::string_view mark) {
  return "WRITEUP.md: line 5: the mark " + std::string(mark) +
         " stands where no row of results/writeup-figures.csv asks for it: after a figure that a "
         "ratio or time_ms row reads from an unsteady row with that cv";
}

// A mark on the write-up that no row asks for at its place is refused with its line: here after
// the year, a figure no row reads from an unsteady row.
TEST(Writeup, AMarkNoRowAsksForIsRefused) {
  EXPECT_EQ(refusal(marked_inputs(
                "2.00 (unsteady, cv 22.8%) pricings, in 2026 (unsteady, cv 22.8%).", kCvRow)),
            unasked("(unsteady, cv 22.8%)"));
}

// A mark beside the figure whose cv is not the one the row needs is refused, though the needed
// mark stands there too.
TEST(Writeup, AWrongMarkBesideTheRightOneIsRefused) {
  EXPECT_EQ(
      refusal(marked_inputs("2.00 (unsteady, cv 22.8%) (unsteady, cv 7.0%) pricings, in 2026.",
                            std::string(kCvRow) + "WRITEUP.md,5,7.0,literal,,a cv\n")),
      unasked("(unsteady, cv 7.0%)"));
}

// The mark stands in the figure's own table cell: a cell boundary between them breaks "after it".
TEST(Writeup, AMarkInAnotherTableCellIsNotAfterTheFigure) {
  EXPECT_EQ(refusal(marked_inputs("2.00 | pricings | (unsteady, cv 22.8%), in 2026.", kCvRow)),
            std::string(kUnmarked) +
                "the mark (unsteady, cv 22.8%) after it in its cell, with no other number between");
}

// A figure row naming a file under a replaced/ folder is refused, though the file is in the tree.
TEST(Writeup, AFigureRowReadingAReplacedFileIsRefused) {
  WriteupInputs in =
      marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026.",
                    "WRITEUP.md,5,22.8,cv,results/linux-zen1/replaced/a.txt,w.price\n");
  in.files["results/linux-zen1/replaced/a.txt"] = in.files["results/linux-zen1/a.txt"];
  EXPECT_EQ(refusal(in),
            "results/writeup-figures.csv: line 4: results/linux-zen1/replaced/a.txt lies under a "
            "replaced/ folder, and no figure is read from a file there");
}

// A cv row reads its row's cv aggregate from its file, in percent, as written; a row with no cv
// aggregate is refused.
TEST(Writeup, ACvRowReadsItsRowsCvInPercent) {
  WriteupInputs in = marked_inputs("2.00 (unsteady, cv 22.8%) pricings, in 2026, tape cv 1.0%.",
                                   "WRITEUP.md,5,22.8,cv,results/linux-zen1/a.txt,w.price\n"
                                   "WRITEUP.md,5,1.0,cv,results/linux-zen1/a.txt,w.tape\n");
  EXPECT_EQ(refusal(in), "accepted");
  in.page.replace(in.page.find("cv 1.0%"), 7, "cv 1.1%");
  in.figures.replace(in.figures.find(",5,1.0,cv"), 9, ",5,1.1,cv");
  EXPECT_EQ(refusal(in),
            "results/writeup-figures.csv: line 5: 1.1 is written, and results/linux-zen1/a.txt "
            "gives 1.0");
  WriteupInputs none = inputs();
  none.page.replace(none.page.find(", in 2026."), 10, ", in 2026, cv 1.0%.");
  none.figures += "WRITEUP.md,5,1.0,cv,results/linux-zen1/a.txt,w.tape\n";
  EXPECT_EQ(refusal(none),
            "results/writeup-figures.csv: line 4: results/linux-zen1/a.txt: w.tape has no cv "
            "aggregate");
}

}  // namespace
}  // namespace aadp::results
