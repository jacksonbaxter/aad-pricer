// RESULTS.md and the README's headline (results/docs.hpp), from synthetic files.
#include "results/docs.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "results/results_file.hpp"

namespace aadp::results {
namespace {

constexpr std::string_view kSpec =
    "# a comment\n"
    "kind,id,host,source,detail,target,target_text,better,scale,unit,label,reader_text,bar_source,"
    "screen\n"
    "measured_run,run 1,linux-zen1,references/r.csv,,,,,,,,,,\n"
    "multiple,AAD-1,linux-zen1,w,tape/price,3.0,below 3.0,below,1,,times one pricing,plain "
    "words,Savine,1\n"
    "multiple,AAD-5,linux-zen1,w,tape/hand,1.25,within 1.25,at_most,1,,times the hand "
    "adjoint,plain words,,\n"
    "paths_per_second,MC-1,linux-zen1,w,price,1.044e6,1.044 million,at_least,1,paths/s,,plain "
    "words,,\n"
    "largest,MEM-4,linux-zen1,tape_allocated_bytes,,50,below 50 MB,below,1e6,MB,of tape,plain "
    "words,,\n"
    "oracle_run,run 1,linux-zen1,references/r.csv,,,,,,,,reference comparisons that pass,,\n";

constexpr std::string_view kBenchmarks =
    "# BENCHMARKS\n\n### AAD-1: barrier: multiple below 3.0\n- Source: Savine, a book.\n\n"
    "### AAD-5: within 1.25 times a hand-written adjoint\n\n"
    "### MC-1: Asian: 1.044 million paths/s, single thread\n\n"
    "### MEM-4: per-path tape below 50 MB in the worst case\n";

// One row per verdict the "Measured" lines of inputs() state; AAD-1's note holds a comma.
constexpr std::string_view kVerdicts =
    "# a comment\n"
    "target,host,condition,verdict,basis,files,headline,withdrawn,rerun,note\n"
    "AAD-1,linux-zen1,,met,files,results/linux-zen1/a.txt,w tape/price,,,a note, with a comma\n"
    "AAD-5,linux-zen1,,missed,files,results/linux-zen1/a.txt,w tape/hand,,,\n"
    "MC-1,linux-zen1,,missed,files,results/linux-zen1/a.txt,w price,,,\n"
    "MEM-4,linux-zen1,,met,files,results/linux-zen1/a.txt,tape_allocated_bytes,,,\n";

// The words of inputs()'s lines that state each met or missed row of kVerdicts.
constexpr std::string_view kStated =
    "# a comment\n"
    "target,host,condition,stated\n"
    "AAD-1,linux-zen1,,met\n"
    "AAD-5,linux-zen1,,missed\n"
    "MC-1,linux-zen1,,missed\n"
    "MEM-4,linux-zen1,,met\n";

// Sets the quotes of the stated row of `key` ("<target>,<host>,<condition>"), adding the row if
// there is none; empty quotes remove it.
void quote(DocsInputs& in, std::string_view key, std::string_view quotes) {
  const std::string start = "\n" + std::string(key) + ",";
  const std::size_t at = in.stated.find(start);
  if (at != std::string::npos) {
    in.stated.erase(at + 1, in.stated.find('\n', at + 1) - at);
  }
  if (!quotes.empty()) {
    in.stated += std::string(key) + "," + std::string(quotes) + "\n";
  }
}

// Puts a "Measured" line just under the target's heading.
void state(std::string& benchmarks, std::string_view id, std::string_view text) {
  const std::size_t heading = benchmarks.find("### " + std::string(id) + ":");
  ASSERT_NE(heading, std::string::npos) << id;
  benchmarks.insert(benchmarks.find('\n', heading) + 1, "- Measured " + std::string(text) + "\n");
}

// Adds to results/benchmarks-figures.csv (made if absent) a literal row for each of `numbers` on
// the line of BENCHMARKS.md that holds `part`: a number of the target's words, not of a run.
void literal_figures(DocsInputs& in, std::string_view part,
                     std::initializer_list<std::string_view> numbers) {
  const std::string_view before =
      std::string_view(in.benchmarks).substr(0, in.benchmarks.find(part));
  const std::string line = std::to_string(std::ranges::count(before, '\n') + 1);
  std::string csv = in.benchmarks_figures.value_or("page,line,text,kind,file,cells\n");
  for (const std::string_view n : numbers) {
    csv += "BENCHMARKS.md," + line + "," + std::string(n) + ",literal,,the target's words\n";
  }
  in.benchmarks_figures = csv;
}

std::string stated_benchmarks(std::string_view aad1 = "met") {
  std::string out(kBenchmarks);
  state(out, "AAD-1", "on `linux-zen1`: " + std::string(aad1) + ".");
  state(out, "AAD-5", "on `linux-zen1`: missed.");
  state(out, "MC-1", "on `linux-zen1`: missed.");
  state(out, "MEM-4", "on `linux-zen1`: met.");
  return out;
}

// AAD-1 judged missed: its "Measured" line and its row.
// Every verdicts row that cites `from` cites `to`, as after a rerun brought up to date.
void recite(DocsInputs& in, std::string_view from, std::string_view to) {
  const std::string old = "results/linux-zen1/" + std::string(from);
  const std::string now = "results/linux-zen1/" + std::string(to);
  for (std::size_t at = in.verdicts.find(old); at != std::string::npos;
       at = in.verdicts.find(old, at + now.size())) {
    in.verdicts.replace(at, old.size(), now);
  }
}

void judge_aad1_missed(DocsInputs& in) {
  in.benchmarks = stated_benchmarks("missed");
  in.verdicts.replace(in.verdicts.find("AAD-1,linux-zen1,,met,"), 22, "AAD-1,linux-zen1,,missed,");
  quote(in, "AAD-1,linux-zen1,", "missed");
}

constexpr std::string_view kRun =
    "# Measured run 1. Host linux-zen1, Linux.\n"
    "# Code of 1234567 run at commit 89abcde, seed 1.\n"
    "# run=3 passed=2 failed=1 skipped=0.\n"
    "id,estimate,reference,se,bound,verdict\n"
    "A.value,1.0,1.0,0.1,0.5,pass\n"
    "A.delta,0.5,0.4,0.01,0.05,FAIL\n"
    "A.vega,2.0,2.0,0.1,0.5,pass\n";

constexpr std::string_view kFaultReport =
    "aadp-fault-injection 1\nclaim: none\ncommit: 0123456789abcdef\nhost_label: linux-zen1\n"
    "utc_time: 2026-01-02T03:04:05Z\nselected: 2\nscope: all 2 faults\n"
    "columns: id | covers | baseline | mutated_exit | reason | verdict\n"
    "a | x | pass | 1 | r | caught\nb | y | pass | 1 | r | caught\n"
    "summary: caught=2 not-caught=0\n";

// faults/manifest.json with three faults, none marked for a system.
constexpr std::string_view kManifest =
    "{\n  \"schema\": 1,\n  \"faults\": [\n"
    "    {\"id\": \"a\", \"kind\": \"oracle\", \"edits\": [{\"file\": \"x\"}]},\n"
    "    {\"id\": \"b\", \"kind\": \"check\"},\n"
    "    {\"id\": \"c\", \"kind\": \"check\"}\n  ]\n}\n";

// A manifest of `oracle`, `check` and `fuzz` faults of those kinds, then one fault of kind check
// for each system given, marked for it.
std::string manifest(std::size_t oracle, std::size_t check, std::size_t fuzz,
                     const std::vector<std::string_view>& systems = {}) {
  std::string faults;
  const auto add = [&](std::string_view kind, std::string_view system) {
    faults += faults.empty() ? "" : ",\n";
    faults += R"({"id": "f)";
    faults += std::to_string(faults.size());
    faults += R"(", "kind": ")";
    faults += kind;
    faults += '"';
    if (!system.empty()) {
      faults += R"(, "system": ")";
      faults += system;
      faults += '"';
    }
    faults += '}';
  };
  for (const auto& [kind, n] : {std::pair<std::string_view, std::size_t>{"oracle", oracle},
                                {"check", check},
                                {"fuzz", fuzz}}) {
    for (std::size_t i = 0; i < n; ++i) {
      add(kind, "");
    }
  }
  for (const std::string_view system : systems) {
    add("check", system);
  }
  return "{\"schema\": 1, \"faults\": [\n" + faults + "\n]}\n";
}

// price 2 ms, tape 4 ms and hand 2.5 ms per run of 1000 paths.
std::string section(std::string_view targets = "AAD-1, AAD-5, MC-1", bool valid = true) {
  return "workload w\ntargets " + std::string(targets) +
         "\ndescription d\ndifferences none\nkind pricer\npaths 1000\nbatches 50\nthreads 1\n"
         "seed 20261104\nsteps 12\ninputs 5\ntape_statements_per_path 63\n"
         "tape_bytes_per_path 1239\ntape_allocated_bytes 46000000\n"
         "nonzero_payoff_fraction 0.5\nvalid yes\ncheck value-bits " +
         (valid ? "pass" : "fail") +
         " 0\npeak_rss price 2097152\npeak_rss tape 4194304\n"
         "variant price w.price\nvariant tape w.tape\nvariant hand w.hand\n"
         "estimate price value 5.5 0.25\nestimate tape delta 0.5 0.01\n";
}

// The benchmark section of a file of workload `w`, with the price row's cv if one is given.
std::string benchmark_json(std::string_view price_ns, std::string_view price_cv = {}) {
  std::string entries = R"({"run_name": "harness_selftest/manual_time", "aggregate_name": "mean", )"
                        R"("time_unit": "ns", "real_time": 4100.5})";
  if (!price_cv.empty()) {
    entries += R"(, {"run_name": "w.price/iterations:1/repeats:3/manual_time", )"
               R"("aggregate_name": "cv", "time_unit": "ns", "real_time": )" +
               std::string(price_cv) + "}";
  }
  const std::vector<std::pair<std::string_view, std::string_view>> times = {
      {"w.price", price_ns}, {"w.tape", "4e6"}, {"w.hand", "2.5e6"}};
  for (const auto& [name, ns] : times) {
    entries += R"(, {"run_name": ")" + std::string(name) +
               R"(/iterations:1/repeats:3/manual_time", "aggregate_name": "mean", )"
               R"("time_unit": "ns", "real_time": )" +
               std::string(ns) + "}";
  }
  return "{\n  \"context\": {\"date\": \"2026-01-02T03:04:06+00:00\"},\n  \"benchmarks\": [" +
         entries + "]\n}\n";
}

std::string results_text(std::string_view label, const std::string& aad,
                         std::string_view started = "2026-01-02T03:04:06Z",
                         std::string_view price_ns = "2e6",
                         std::pair<std::string_view, std::string_view> build = {"baseline", "SSE2"},
                         std::string_view price_cv = {}) {
  ResultsFile raw = testing::raw_file();
  testing::set_field(raw, "claim", "result");
  testing::set_field(raw, "host_label", label);
  testing::set_field(raw, "os", label == "mac-m4max" ? "macOS 27.2" : "Linux, synthetic");
  testing::set_field(raw, "run_started_at", started);
  testing::set_field(raw, "simd_cmake_target", build.first);
  testing::set_field(raw, "simd_target", build.second);
  for (ResultsSection& s : raw.sections) {
    if (s.name == kBenchmarkSection) {
      s.body = benchmark_json(price_ns, price_cv);
    }
  }
  raw.sections.push_back({.name = "aad_w", .body = aad});
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  test_case.request.current_host_label = std::string(label);
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return stamped.value_or("");
}

DocsInputs inputs() {
  DocsInputs in;
  in.spec = kSpec;
  in.verdicts = kVerdicts;
  in.stated = kStated;
  in.folders_table = "folder,what,explained\n";
  in.benchmarks = stated_benchmarks();
  in.files.push_back(
      {.host_dir = "linux-zen1", .name = "a.txt", .text = results_text("linux-zen1", section())});
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "fault-injection-1.txt",
                      .text = std::string(kFaultReport)});
  in.measured_runs["references/r.csv"] = kRun;
  in.faults_manifest = kManifest;
  return in;
}

bool has(const std::string& text, std::string_view part) { return text.contains(part); }

// judged_inputs()'s numbers by kind, as TheInventoryCountsEveryNumberOnThePagesByKind finds them.
constexpr std::string_view kInventoryCounts =
    "116 held: figures, verdicts, bars, counts, commits and times computed from results and "
    "reference files\n"
    "25 held: verdict counts\n"
    "0 held: met or missed rows' conditions\n"
    "0 not held: other rows' conditions\n"
    "0 not held: withdrawn and rerun figures\n"
    "0 not held: verdict rows' notes\n"
    "0 not held: runs' conditions in words, wherever shown\n"
    "4 held: the README's count of faults\n"
    "0 held: registered run 5's figures, copied from each host's summary\n"
    "29 held: the generator's own text (headings, sentences, links, this section)\n";

TEST(Docs, TheHeadlineComesFromTheFiles) {
  const auto docs = render_docs(inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& h = docs->results_md;
  EXPECT_TRUE(has(h, "| target | measured | host | verdict | computed as |\n")) << h;
  EXPECT_TRUE(has(h,
                  "| AAD-1: barrier: multiple below 3.0 | 2 times one pricing | "
                  "[linux-zen1](results/linux-zen1/a.txt), Linux | met, by 1.00 |"))
      << h;
  EXPECT_TRUE(has(h,
                  "| 1.6 times the hand adjoint | [linux-zen1](results/linux-zen1/a.txt), "
                  "Linux | missed, by 0.35 |"))
      << h;
  // 1000 paths in 2 ms; 1.044e6 / 5e5 = 2.088.
  EXPECT_TRUE(has(h,
                  "| 500,000 paths/s | [linux-zen1](results/linux-zen1/a.txt), Linux | "
                  "missed, by 2.1 times |"))
      << h;
  EXPECT_TRUE(has(h, "| 46 MB of tape (`w`) |")) << h;
  EXPECT_TRUE(has(h, "met, by 4.00 MB |")) << h;
  EXPECT_TRUE(has(h, "| Oracle plan, run 1: all 3 registered comparisons pass the tolerance rule"))
      << h;
  EXPECT_TRUE(has(h, "| 2 of 3 pass | [linux-zen1](references/r.csv), Linux | 1 failed: A.delta |"))
      << h;
}

// The results files' rows were measured at 0123456 and the oracle run at 89abcde, which its own
// file names; no commit is said of a row whose file does not give it.
TEST(Docs, EachRowSaysTheCommitItsSourceFileGives) {
  const auto docs = render_docs(inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md,
          " Each row's commit, as its source file says: `0123456` for AAD-1, AAD-5, MC-1 "
          "and MEM-4; `89abcde` for the oracle plan's run 1. The oracle plan's run 1 is 2 of 3 "
          "pass, counted from `references/r.csv` as committed"))
      << docs->results_md;

  DocsInputs in = inputs();
  std::string& run = in.measured_runs["references/r.csv"];
  run.erase(run.find("# Code of"), run.find("# run=") - run.find("# Code of"));
  const auto none = render_docs(in);
  ASSERT_FALSE(none.has_value());
  EXPECT_TRUE(has(none.error(), "references/r.csv names no commit it ran at")) << none.error();

  run.insert(0, "# Code run at commit 89abcdX.\n");
  const auto bad = render_docs(in);
  ASSERT_FALSE(bad.has_value());
  EXPECT_TRUE(has(bad.error(), "does not name a commit")) << bad.error();
}

TEST(Docs, ResultsMdHoldsEachHostApartAndTheRunsSideBySide) {
  DocsInputs in = inputs();
  in.files.push_back(
      {.host_dir = "mac-m4max", .name = "m.txt", .text = results_text("mac-m4max", section())});
  in.measured_runs["references/s.csv"] =
      "id,estimate,reference,se,bound,verdict\nA.value,1.5,1.0,0.1,0.5,pass\n";
  in.spec += "measured_run,run 2,linux-zen1,references/s.csv,,,,,,,,,,\n";
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& r = docs->results_md;
  const auto zen = r.find("\n## linux-zen1\n");
  const auto mac = r.find("\n## mac-m4max\n");
  ASSERT_NE(zen, std::string::npos);
  ASSERT_NE(mac, std::string::npos);
  EXPECT_LT(zen, mac);
  EXPECT_LT(r.find("[a.txt](results/linux-zen1/a.txt)"), mac);
  EXPECT_GT(r.find("[m.txt](results/mac-m4max/m.txt)"), mac);
  EXPECT_TRUE(has(r,
                  "| [fault-injection-1.txt](results/linux-zen1/fault-injection-1.txt) | "
                  "`0123456` | 2026-01-02T03:04:05Z | 2 | 0 | all 2 faults | caught=2 "
                  "not-caught=0 |"))
      << r;
  // Run 2 lists its row first; run 1's other rows follow, and run 2 did not run them.
  EXPECT_TRUE(has(r, "| A.value | 1.0 | 1.0 | 0.1 | 0.5 | pass | 1.5 | 1.0 | 0.1 | 0.5 | pass |"))
      << r;
  EXPECT_TRUE(has(r, "| A.delta | 0.5 | 0.4 | 0.01 | 0.05 | FAIL | - | - | - | - | not run |"))
      << r;
  EXPECT_FALSE(has(r, "    # run=3"));
  EXPECT_TRUE(has(r, "    run=3 passed=2 failed=1 skipped=0.\n")) << r;
  EXPECT_TRUE(has(r,
                  "| run 1 | [references/r.csv](references/r.csv) | linux-zen1, Linux | 3 | 2 | "
                  "1 |"))
      << r;
  EXPECT_TRUE(has(r, "| target | measured | host | verdict | computed as |")) << r;
  EXPECT_TRUE(has(r, "| harness_selftest | `baseline`, SSE2 | 3 |")) << r;
  EXPECT_TRUE(has(r, "the `release` preset builds `baseline` and `release-avx2` builds `avx2`"))
      << r;
}

TEST(Docs, TheLatestRunOfAWorkloadAnswersItsTarget) {
  DocsInputs in = inputs();
  in.files.push_back(
      {.host_dir = "linux-zen1",
       .name = "b.txt",
       .text = results_text("linux-zen1", section(), "2026-01-02T03:04:08Z", "1e6")});
  judge_aad1_missed(in);
  recite(in, "a.txt", "b.txt");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md, "| 4 times one pricing | [linux-zen1](results/linux-zen1/b.txt)"))
      << docs->results_md;
}

// Two files tie for the largest value: the later one is linked, the file a verdict row brought up
// to date cites. The second file is of another build, so it replaces nothing.
TEST(Docs, ATieForTheLargestGoesToTheLaterFile) {
  DocsInputs in = inputs();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "z-later.txt",
                      .text = results_text("linux-zen1", section(), "2026-01-02T03:04:08Z", "2e6",
                                           {"avx2", "AVX2"})});
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md, "| 46 MB of tape (`w`) | [linux-zen1](results/linux-zen1/z-later.txt)"))
      << docs->results_md;
  // Read first, started first: the later a.txt is linked.
  in.files.back() = {.host_dir = "linux-zen1",
                     .name = "0-first.txt",
                     .text = results_text("linux-zen1", section(), "2026-01-02T03:04:05Z", "2e6",
                                          {"avx2", "AVX2"})};
  const auto earlier = render_docs(in);
  ASSERT_TRUE(earlier.has_value()) << earlier.error();
  EXPECT_TRUE(
      has(earlier->results_md, "| 46 MB of tape (`w`) | [linux-zen1](results/linux-zen1/a.txt)"))
      << earlier->results_md;
}

// a.txt is the baseline build's run; b.txt, later, is another build's. A row naming the baseline
// build takes a.txt, a row naming none takes b.txt, and a build no file has is refused.
TEST(Docs, AWorkloadRowCanNameItsBuild) {
  DocsInputs in = inputs();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "b.txt",
                      .text = results_text("linux-zen1", section(), "2026-01-02T03:04:08Z", "1e6",
                                           {"avx2", "AVX2"})});
  const std::string bare = in.spec;
  const auto replace_source = [&bare](std::string_view source) {
    std::string spec = bare;
    for (std::size_t at = spec.find(",linux-zen1,w,"); at != std::string::npos;
         at = spec.find(",linux-zen1,w,", at + 1)) {
      spec.replace(at, 14, ",linux-zen1," + std::string(source) + ",");
    }
    return spec;
  };
  in.spec = replace_source("w@baseline");
  const std::string verdicts = in.verdicts;
  for (std::size_t at = in.verdicts.find(",w "); at != std::string::npos;
       at = in.verdicts.find(",w ", at + 1)) {
    in.verdicts.replace(at, 3, ",w@baseline ");
  }
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md, "| 2 times one pricing | [linux-zen1](results/linux-zen1/a.txt)"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "| 500,000 paths/s | [linux-zen1](results/linux-zen1/a.txt)"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "mean time of `tape` over mean time of `price` on `w` in the `baseline` build "
                  "(SSE2), each the mean of"))
      << docs->results_md;

  in.spec = bare;
  in.verdicts = verdicts;
  judge_aad1_missed(in);  // b.txt's AAD-1 is 4
  const auto latest = render_docs(in);
  ASSERT_TRUE(latest.has_value()) << latest.error();
  EXPECT_TRUE(
      has(latest->results_md, "| 4 times one pricing | [linux-zen1](results/linux-zen1/b.txt)"))
      << latest->results_md;

  in.spec = replace_source("w@avx512");
  const auto none = render_docs(in);
  ASSERT_FALSE(none.has_value());
  EXPECT_TRUE(has(none.error(), "no result on this host has workload w in build avx512"))
      << none.error();
}

TEST(Docs, RefusesTwoRunsOfAWorkloadStartedTogether) {
  DocsInputs in = inputs();
  in.files.push_back(
      {.host_dir = "linux-zen1", .name = "b.txt", .text = results_text("linux-zen1", section())});
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "two runs of w started at")) << docs.error();
}

TEST(Docs, RefusesATargetItsHeadingDoesNotState) {
  DocsInputs in = inputs();
  in.benchmarks = "### AAD-1: barrier: multiple below 2.0\n" + std::string(kBenchmarks);
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "the heading of AAD-1 does not say below 3.0")) << docs.error();
}

TEST(Docs, RefusesAWorkloadThatDoesNotNameItsTarget) {
  DocsInputs in = inputs();
  in.files[0].text = results_text("linux-zen1", section("AAD-4, MC-1"));
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "w's targets do not name AAD-1")) << docs.error();
}

TEST(Docs, MarksAWorkloadWhoseChecksFailedInvalid) {
  DocsInputs in = inputs();
  in.files[0].text = results_text("linux-zen1", section("AAD-1, AAD-5, MC-1", false));
  in.spec =
      std::string(kSpec).substr(0, std::string(kSpec).find("largest")) +
      "oracle_run,run 1,linux-zen1,references/r.csv,,,,,,,,reference comparisons that pass,,\n";
  // An INVALID run has no verdict: its lines state none and its rows say none.
  in.benchmarks = kBenchmarks;
  for (const std::string_view id : {"AAD-1", "AAD-5", "MC-1"}) {
    state(in.benchmarks, id, "on `linux-zen1`: INVALID.");
  }
  state(in.benchmarks, "MEM-4", "on `linux-zen1`: met.");
  in.verdicts = std::string(kVerdictsHeader) +
                "\nAAD-1,linux-zen1,,none,files,results/linux-zen1/a.txt,w tape/price,,,\n"
                "AAD-5,linux-zen1,,none,files,results/linux-zen1/a.txt,w tape/hand,,,\n"
                "MC-1,linux-zen1,,none,files,results/linux-zen1/a.txt,w price,,,\n"
                "MEM-4,linux-zen1,,met,files,results/linux-zen1/a.txt,,,,\n";
  for (const std::string_view key :
       {"AAD-1,linux-zen1,", "AAD-5,linux-zen1,", "MC-1,linux-zen1,"}) {
    quote(in, key, "");
  }
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| INVALID | [linux-zen1](results/linux-zen1/a.txt), Linux | "
                  "INVALID: the run's in-run checks did not all pass |"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "met, by"));
  EXPECT_TRUE(has(docs->results_md,
                  "Measured with no verdict stated: [AAD-1](BENCHMARKS.md#aad-1-barrier-multiple-"
                  "below-30), [AAD-5]"))
      << docs->results_md;

  // A row that calls an INVALID run met disagrees with the headline.
  state(in.benchmarks, "AAD-1", "on `linux-zen1`: met.");
  in.verdicts.replace(in.verdicts.find("AAD-1,linux-zen1,,none,"), 23, "AAD-1,linux-zen1,,met,");
  const auto met = render_docs(in);
  ASSERT_FALSE(met.has_value());
  EXPECT_TRUE(has(met.error(), "computes none, and results/verdicts.csv says met")) << met.error();
}

TEST(Docs, RefusesAFileUnderAnotherHostsDirectory) {
  DocsInputs in = inputs();
  in.files[0].host_dir = "mac-m4max";
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "mac-m4max/a.txt is under mac-m4max but its header says otherwise"))
      << docs.error();
}

TEST(Docs, RefusesARunWhoseFileNamesAnotherHost) {
  DocsInputs in = inputs();
  in.measured_runs["references/r.csv"] = "# Host mac-m4max, macOS.\n" + std::string(kRun);
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "references/r.csv names host mac-m4max, not linux-zen1"))
      << docs.error();
}

// --- report files and the report_cell headline ---

std::string report_text(std::string_view started = "2026-01-02T03:04:06Z",
                        std::string_view error = "0.25", bool uses_chain = false,
                        std::string_view claim = "result") {
  std::string body(testing::kReportBody);
  body.replace(body.find("row s1 0.25"), 11, "row s1 " + std::string(error));
  if (uses_chain) {
    body.replace(body.find("uses_chain no"), 13, "uses_chain yes");
  }
  ResultsFile raw = testing::raw_report_file(body);
  testing::set_field(raw, "claim", claim);
  testing::set_field(raw, "run_started_at", started);
  if (uses_chain) {
    raw.sections.insert(raw.sections.begin(),
                        {.name = "attribution", .body = testing::attribution_body()});
  }
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return stamped.value_or("");
}

constexpr std::string_view kReportRow =
    "report_cell,SVI-6,linux-zen1,fit_error,s1/error,4,at most 4 bp,at_most,1,bp of F,on s1,plain "
    "words,,\n";
constexpr std::string_view kReportHeading = "\n### SVI-6: fit error at most 4 bp of forward\n";

constexpr std::string_view kReportVerdict =
    "SVI-6,linux-zen1,,met,files,results/linux-zen1/r1.txt,fit_error s1/error,,,\n";

DocsInputs report_inputs(std::string_view row = kReportRow,
                         std::string_view verdict = kReportVerdict, std::string_view word = "met") {
  DocsInputs in = inputs();
  in.spec += row;
  in.verdicts += verdict;
  in.benchmarks += kReportHeading;
  in.benchmarks += "- Measured on `linux-zen1`: " + std::string(word) + ".\n";
  in.files.push_back({.host_dir = "linux-zen1", .name = "r1.txt", .text = report_text()});
  if (word == "met" || word == "missed") {
    quote(in, "SVI-6,linux-zen1,", word);
  }
  return in;
}

// The registered barrier-bias report, in the form its sample has: two tables that name no
// target, filed beside the published files.
std::string barrier_bias_text() {
  ResultsFile raw = testing::raw_report_file(
      "type table\ntitle Bias of each barrier treatment\ntargets none\ntiming no\n"
      "uses_chain no\ncolumn against text none\ncolumn value real none\n"
      "column value_bias_over_se real none\ncolumn value_ok text none\n"
      "row bridge continuous 4.3692 -0.8709 yes\nrow one-step-survival discrete 4.8834 -0.7559 "
      "yes\n");
  raw.sections.front().name = "report_barrier_bias";
  raw.sections.push_back({.name = "report_barrier_bias_verdict",
                          .body = "type table\ntitle Verdict: every expectation of the bias "
                                  "table\ntargets none\ntiming no\nuses_chain no\n"
                                  "column expectations integer count\ncolumn verdict text none\n"
                                  "row all 9 every-expectation-holds\n"});
  testing::set_field(raw, "barrier_bias_run", "seed 1, paths 65536, batches 64, threads 2; a call");
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return stamped.value_or("");
}

TEST(DocsReport, TheBarrierBiasReportRendersAsAReportAndChangesNoRow) {
  DocsInputs in = inputs();
  const auto before = render_docs(in);
  ASSERT_TRUE(before.has_value()) << before.error();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "barrier-bias-20260102T030406Z.txt",
                      .text = barrier_bias_text()});
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_EQ(docs->headline, before->headline);
  const std::string& r = docs->results_md;
  EXPECT_TRUE(has(r, "#### Bias of each barrier treatment")) << r;
  EXPECT_TRUE(has(r, "#### Verdict: every expectation of the bias table")) << r;
  EXPECT_TRUE(has(r,
                  "[barrier-bias-20260102T030406Z.txt](results/linux-zen1/"
                  "barrier-bias-20260102T030406Z.txt)"));
  // Everything before the Files table is as it was: the headline, the verdicts, their counts.
  const std::size_t files = r.find("\n### Files\n");
  EXPECT_EQ(r.substr(0, r.find("\n## linux-zen1\n")),
            before->results_md.substr(0, before->results_md.find("\n## linux-zen1\n")));
  EXPECT_NE(files, std::string::npos);
}

constexpr std::string_view kRegisteredRuns =
    "# Registered runs\n\nIntro.\n\n## 3. The bias of each treatment (linux-zen1)\n\nText.\n\n"
    "## 4. A plain rerun of `w` (linux-zen1)\n\nText.\n";

constexpr std::string_view kBiasLink =
    "[3. The bias of each treatment (linux-zen1)](docs/REGISTERED-RUNS.md#"
    "3-the-bias-of-each-treatment-linux-zen1)";

// inputs() with the barrier-bias report and the registrations `rows`.
DocsInputs registered_inputs(std::string_view rows) {
  DocsInputs in = inputs();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "barrier-bias-20260102T030406Z.txt",
                      .text = barrier_bias_text()});
  in.registered_runs = kRegisteredRuns;
  in.registrations = "# a comment\nhost,files,registration\n" + std::string(rows);
  return in;
}

// A file in results/registrations.csv, by its name or a pattern, carries one bare line that links
// its registration's heading in docs/REGISTERED-RUNS.md: a report file under its first table's
// line, a benchmark file in its AAD list. Nothing else is said of it.
TEST(DocsReport, ARegisteredFileLinksItsRegistration) {
  const auto bare = render_docs(registered_inputs(""));
  ASSERT_TRUE(bare.has_value()) << bare.error();
  EXPECT_FALSE(has(bare->results_md, "](docs/REGISTERED-RUNS.md")) << bare->results_md;

  const auto docs = render_docs(
      registered_inputs("linux-zen1,barrier-bias-*.txt,3. The bias of each treatment (linux-zen1)\n"
                        "linux-zen1,a.txt,4. A plain rerun of `w` (linux-zen1)\n"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& r = docs->results_md;
  const std::string line = "\nRegistration: " + std::string(kBiasLink) + ".\n\n";
  const std::size_t at = r.find(line);
  ASSERT_NE(at, std::string::npos) << r;
  EXPECT_EQ(r.find(line, at + 1), std::string::npos) << r;
  EXPECT_LT(r.find("#### Bias of each barrier treatment"), at);
  EXPECT_GT(r.find("#### Verdict: every expectation of the bias table"), at);
  EXPECT_TRUE(has(r,
                  "- commit: 0123456789abcdef0123456789abcdef01234567\n- registration: [4. A plain "
                  "rerun of `w` (linux-zen1)](docs/REGISTERED-RUNS.md#4-a-plain-rerun-of-w-linux-"
                  "zen1)\n"))
      << r;
  // The rest of the page is as it was, but for the check's count of numbers.
  EXPECT_EQ(r.substr(0, r.find("\n## linux-zen1\n")),
            bare->results_md.substr(0, bare->results_md.find("\n## linux-zen1\n")));
  EXPECT_EQ(docs->headline, bare->headline);
}

TEST(DocsReport, RefusesARegistrationItsPageDoesNotHeadOrNoFileMatches) {
  for (const auto& [rows, reason] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"linux-zen1,barrier-bias-*.txt,5. A run to come\n",
            "results/registrations.csv: line 3: docs/REGISTERED-RUNS.md has no heading "
            "\"5. A run to come\""},
           {"linux-zen1,lw-worst-*.txt,3. The bias of each treatment (linux-zen1)\n",
            "results/registrations.csv: line 3: lw-worst-*.txt matches no results file of "
            "linux-zen1"},
           {"mac-m4max,barrier-bias-*.txt,3. The bias of each treatment (linux-zen1)\n",
            "line 3: barrier-bias-*.txt matches no results file of mac-m4max"},
           {"linux,barrier-bias-*.txt,3. The bias of each treatment (linux-zen1)\n",
            "line 3: linux is not a host"},
           {"linux-zen1,results/a.txt,3. The bias of each treatment (linux-zen1)\n",
            "line 3: results/a.txt is not a file's name or a pattern of names"},
           {"linux-zen1,a.txt\n", "line 3: a row is host,files,registration"},
           {"linux-zen1,*.txt,3. The bias of each treatment (linux-zen1)\n"
            "linux-zen1,a.txt,4. A plain rerun of `w` (linux-zen1)\n",
            "line 4: a.txt is registered by line 3 already"}}) {
    const auto docs = render_docs(registered_inputs(rows));
    ASSERT_FALSE(docs.has_value()) << rows;
    EXPECT_TRUE(has(docs.error(), reason)) << docs.error();
  }
  DocsInputs header = registered_inputs("");
  header.registrations = "host,file,registration\n";
  const auto bad = render_docs(header);
  ASSERT_FALSE(bad.has_value());
  EXPECT_TRUE(
      has(bad.error(), "results/registrations.csv: the header is not host,files,registration"))
      << bad.error();
  // The generated sections say nothing of prediction: a heading that would put it there is
  // refused.
  DocsInputs said = registered_inputs(
      "linux-zen1,barrier-bias-*.txt,3. The bias of each treatment, as predicted\n");
  said.registered_runs += "\n## 3. The bias of each treatment, as predicted\n";
  const auto predicted = render_docs(said);
  ASSERT_FALSE(predicted.has_value());
  EXPECT_TRUE(has(predicted.error(),
                  "the section of linux-zen1 says \"as predicted\": a generated "
                  "section links a registration and says nothing of prediction"))
      << predicted.error();
}

TEST(DocsReport, AReportCellAnswersItsTarget) {
  const auto docs = render_docs(report_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| SVI-6: fit error at most 4 bp of forward | 0.25 bp of F on s1 | "
                  "[linux-zen1](results/linux-zen1/r1.txt), Linux | met, by 3.75 bp of F |"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "| `error` of row `s1` in report section `fit_error` of the latest result on "
                  "the host |"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "`0123456` for AAD-1, AAD-5, MC-1, MEM-4 and SVI-6;"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "NOTICE")) << docs->results_md;
}

TEST(DocsReport, ResultsMdRendersTheReportUnderItsHost) {
  const auto docs = render_docs(report_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& r = docs->results_md;
  const auto benchmarks = r.find("\n### Benchmarks\n");
  const auto reports = r.find("\n### Reports\n\n#### Fit error per slice\n");
  ASSERT_NE(benchmarks, std::string::npos) << r;
  ASSERT_NE(reports, std::string::npos) << r;
  EXPECT_LT(benchmarks, reports);
  EXPECT_TRUE(has(r, "| [r1.txt](results/linux-zen1/r1.txt) | result | `0123456` |")) << r;
  EXPECT_TRUE(has(r, "| row | error (bp_of_F) | quotes (count) | class |\n")) << r;
  EXPECT_TRUE(has(r, "commit `0123456789ab`, claim `result`")) << r;
  // The report file is not a benchmark: the benchmark table has the one row it had.
  EXPECT_EQ(r.find("| harness_selftest |", r.find("| harness_selftest |") + 1), std::string::npos);
}

TEST(DocsReport, NothingChangesWithoutAReportFile) {
  const DocsInputs plain = inputs();
  const auto before = render_docs(plain);
  ASSERT_TRUE(before.has_value()) << before.error();
  EXPECT_FALSE(has(before->results_md, "### Reports"));
  EXPECT_FALSE(has(before->headline, "the attribution is in")) << before->headline;
}

TEST(DocsReport, TheLatestRunAnswersAndTiesAreRefused) {
  DocsInputs in = report_inputs();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "r0.txt",
                      .text = report_text("2026-01-02T03:04:05Z", "9")});
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "r2.txt",
                      .text = report_text("2026-01-02T03:04:08Z", "1.5")});
  recite(in, "r1.txt", "r2.txt");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md, "| 1.5 bp of F on s1 | [linux-zen1](results/linux-zen1/r2.txt)"))
      << docs->results_md;

  // A tie between earlier runs, a1 and r0, read before the latest, does not stand in its way.
  DocsInputs earlier = in;
  earlier.files.push_back({.host_dir = "linux-zen1",
                           .name = "a1.txt",
                           .text = report_text("2026-01-02T03:04:05Z", "7")});
  const auto past_tie = render_docs(earlier);
  ASSERT_TRUE(past_tie.has_value()) << past_tie.error();
  EXPECT_TRUE(
      has(past_tie->results_md, "| 1.5 bp of F on s1 | [linux-zen1](results/linux-zen1/r2.txt)"))
      << past_tie->results_md;

  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "r3.txt",
                      .text = report_text("2026-01-02T03:04:08Z", "2")});
  const auto tie = render_docs(in);
  ASSERT_FALSE(tie.has_value());
  EXPECT_TRUE(has(tie.error(), "two runs of report section fit_error started at")) << tie.error();
}

TEST(DocsReport, OnlyAResultAnswers) {
  DocsInputs in = report_inputs();
  in.files.back().text = report_text("2026-01-02T03:04:06Z", "0.25", false, "none");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "no result on this host has report section fit_error"))
      << docs.error();
}

TEST(DocsReport, RefusesACellThatIsMissingNotANumberOrNotForTheTarget) {
  const std::string head = "report_cell,SVI-6,linux-zen1,fit_error,";
  const std::string tail = ",4,at most 4 bp,at_most,1,bp of F,,plain words,,\n";
  for (const auto& [detail, error] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"s9/error", "has no cell s9/error"},
           {"s1/width", "has no cell s1/width"},
           {"s1/class", "is not a number"},
       }) {
    std::string row = head;
    row += detail;
    row += tail;
    const auto docs = render_docs(report_inputs(row));
    ASSERT_FALSE(docs.has_value()) << detail;
    EXPECT_TRUE(has(docs.error(), error)) << docs.error();
  }
  DocsInputs other = report_inputs(
      "report_cell,SVI-7,linux-zen1,fit_error,s1/error,15,15 ms,at_most,1,ms,,plain words,,\n");
  other.benchmarks += "\n### SVI-7: calibration time: 15 ms per slice\n";
  const auto docs = render_docs(other);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "report section fit_error's targets do not name SVI-7"))
      << docs.error();
  const auto wrong_text =
      render_docs(report_inputs("report_cell,SVI-6,linux-zen1,fit_error,s1/error,4,at most 3 "
                                "bp,at_most,1,bp of F,,plain words,,\n"));
  ASSERT_FALSE(wrong_text.has_value());
  EXPECT_TRUE(has(wrong_text.error(), "the heading of SVI-6 does not say at most 3 bp"))
      << wrong_text.error();
}

TEST(DocsReport, AnIntegerCellAnswersAndScaleDivides) {
  const auto docs = render_docs(report_inputs(
      "report_cell,SVI-6,linux-zen1,fit_error,s2W4/quotes,40,at most 4 bp,at_least,10,,,plain "
      "words,,\n",
      "SVI-6,linux-zen1,,missed,files,results/linux-zen1/r1.txt,fit_error s2W4/quotes,,,\n",
      "missed"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| 5.1 | [linux-zen1](results/linux-zen1/r1.txt), Linux | "
                  "missed, by 34.90 |"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, ", divided by 10 |")) << docs->results_md;
}

TEST(DocsReport, ARowFromTheChainPointsToTheAttribution) {
  DocsInputs in = report_inputs();
  in.files.back().text = report_text("2026-01-02T03:04:06Z", "0.25", true);
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "the attribution is in [NOTICE](NOTICE)")) << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "    A synthetic attribution.\n")) << docs->results_md;
}

TEST(DocsReport, RefusesAReportFileOutOfTheGrammar) {
  DocsInputs in = report_inputs();
  std::string& text = in.files.back().text;
  text.replace(text.find("row s2W4"), 8, "row s1");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "linux-zen1/r1.txt: ")) << docs.error();
  EXPECT_TRUE(has(docs.error(), "repeated row key s1")) << docs.error();
}

TEST(HeadlineSpec, RefusesAReportCellWithoutRowAndColumn) {
  const std::string header(kHeadlineSpecHeader);
  for (const std::string_view detail : {"s1", "s1/", "/error", "s1/error/x", ""}) {
    EXPECT_FALSE(parse_headline_spec(header + "\nreport_cell,SVI-6,linux-zen1,fit_error," +
                                     std::string(detail) +
                                     ",4,4 bp,at_most,1,,,plain words,Savine,1\n")
                     .has_value())
        << detail;
  }
  EXPECT_TRUE(parse_headline_spec(header + "\nreport_cell,SVI-6,linux-zen1,fit_error,s1/error,4,"
                                           "4 bp,at_most,1,,,plain words,Savine,1\n")
                  .has_value());
  EXPECT_FALSE(parse_headline_spec(header + "\nreport_cell,SVI-6,linux-zen1,Fit,s1/error,4,"
                                            "4 bp,at_most,1,,,plain words,Savine,1\n")
                   .has_value());
}

TEST(HeadlineSpec, RefusesWhatIsNotASpec) {
  const std::string header(kHeadlineSpecHeader);
  EXPECT_FALSE(parse_headline_spec("kind,id\n").has_value());
  EXPECT_FALSE(parse_headline_spec(header + "\n").has_value());  // no rows
  EXPECT_FALSE(
      parse_headline_spec(
          header + "\nbest,AAD-1,linux-zen1,w,tape/price,3,3,below,1,,,plain words,Savine,1\n")
          .has_value());
  EXPECT_FALSE(
      parse_headline_spec(header +
                          "\nmultiple,AAD-1,linux-zen1,w,tape,3,3,below,1,,,plain words,Savine,1\n")
          .has_value());
  EXPECT_FALSE(
      parse_headline_spec(
          header + "\nmultiple,AAD-1,linux-zen1,w,tape/price,3,3,under,1,,,plain words,Savine,1\n")
          .has_value());
  EXPECT_FALSE(
      parse_headline_spec(
          header + "\nmultiple,AAD-1,linux-zen1,w,tape/price,x,3,below,1,,,plain words,Savine,1\n")
          .has_value());
  EXPECT_FALSE(
      parse_headline_spec(
          header + "\nmultiple,AAD-1,linux-zen1,w,tape/price,3,3,below,0,,,plain words,Savine,1\n")
          .has_value());
  // A build only after a workload, and only for a workload's row.
  for (const std::string_view source : {"w@", "@baseline", "w@base@line", "w@Base"}) {
    EXPECT_FALSE(parse_headline_spec(header + "\nmultiple,AAD-1,linux-zen1," + std::string(source) +
                                     ",tape/price,3,3,below,1,,,plain words,Savine,1\n")
                     .has_value())
        << source;
  }
  EXPECT_TRUE(
      parse_headline_spec(
          header +
          "\nmultiple,AAD-1,linux-zen1,w@baseline,tape/price,3,3,below,1,,,plain words,Savine,1\n")
          .has_value());
  EXPECT_FALSE(parse_headline_spec(header +
                                   "\nlargest,MEM-4,linux-zen1,tape_allocated_bytes@baseline,,50,"
                                   "below 50 MB,below,1e6,MB,,plain words,Savine,1\n")
                   .has_value());
  // An oracle run that is not also a measured run, and a path out of references/.
  EXPECT_FALSE(parse_headline_spec(
                   header + "\noracle_run,run 1,linux-zen1,references/r.csv,,,,,,,,reference "
                            "comparisons that pass,,1\n")
                   .has_value());
  EXPECT_FALSE(parse_headline_spec(
                   header +
                   "\nmeasured_run,run 1,linux-zen1,references/../r.csv,,,,,,,,,,\n"
                   "multiple,AAD-1,linux-zen1,w,tape/price,3,3,below,1,,,plain words,Savine,1\n")
                   .has_value());
  const auto spec = parse_headline_spec(kSpec);
  ASSERT_TRUE(spec.has_value()) << spec.error();
  EXPECT_EQ(spec->measured_runs.size(), 1U);
  EXPECT_EQ(spec->rows.size(), 5U);
  EXPECT_EQ(spec->rows[2].target, 1.044e6);
  EXPECT_EQ(spec->rows[3].scale, 1e6);
}

TEST(MeasuredRun, ReadsTheRowsTheHostAndTheCounts) {
  const auto run = parse_measured_run(kRun);
  ASSERT_TRUE(run.has_value()) << run.error();
  EXPECT_EQ(run->rows.size(), 3U);
  EXPECT_EQ(run->passed, 2U);
  EXPECT_EQ(run->host, "linux-zen1");
  EXPECT_EQ(run->commit, "89abcde");
  EXPECT_EQ(run->comments.front(), "Measured run 1. Host linux-zen1, Linux.");
}

TEST(MeasuredRun, RefusesASummaryTheRowsContradict) {
  std::string text(kRun);
  text.replace(text.find("passed=2"), 8, "passed=3");
  const auto run = parse_measured_run(text);
  ASSERT_FALSE(run.has_value());
  EXPECT_TRUE(has(run.error(), "says passed=3 but the rows give 2")) << run.error();
}

TEST(MeasuredRun, RefusesMalformedRows) {
  const std::string header = std::string(kMeasuredRunHeader) + "\n";
  EXPECT_FALSE(parse_measured_run(header).has_value());
  EXPECT_FALSE(parse_measured_run(header + "A,1,1,1,1,maybe\n").has_value());
  EXPECT_FALSE(parse_measured_run(header + "A,1,1,1,pass\n").has_value());
  EXPECT_FALSE(parse_measured_run(header + "A,1,1,1,1,pass\nA,1,1,1,1,pass\n").has_value());
  EXPECT_FALSE(parse_measured_run("id,x\nA,1,1,1,1,pass\n").has_value());
  EXPECT_TRUE(parse_measured_run(header + "A,1,1,1,1,pass\n").has_value());
}

TEST(FaultReport, ReadsTheHeaderTheFaultsAndTheSummary) {
  const auto report = parse_fault_report(kFaultReport);
  ASSERT_TRUE(report.has_value()) << report.error();
  EXPECT_EQ(report->faults, 2U);
  EXPECT_EQ(report->summary, "caught=2 not-caught=0");
  EXPECT_EQ(report->header.at("scope"), "all 2 faults");
  std::string no_summary(kFaultReport);
  no_summary.resize(no_summary.find("summary:"));
  EXPECT_FALSE(parse_fault_report(no_summary).has_value());
  EXPECT_FALSE(parse_fault_report("aadp-fault-injection 1\ncolumns: x\nsummary: y\n").has_value());
}

// A fault-injection report with a fault marked for another system: the line of the third fault
// says other-system, and the summary is `summary`.
std::string report_with_other_system(std::string_view summary, std::string_view third) {
  std::string text(kFaultReport);
  text.resize(text.find("summary:"));
  return text + "c | z | - | - | needs Linux: t not built on Darwin | " + std::string(third) +
         "\nsummary: " + std::string(summary) + "\n";
}

// A line for another system is not a fault run and not a fault caught: it is counted apart, on
// the page as in the report, and a summary that counts it as caught, or leaves it out, is
// refused, as is a verdict the tool does not know.
TEST(FaultReport, CountsALineForAnotherSystemApartFromTheFaultsRun) {
  const auto report = parse_fault_report(report_with_other_system(
      "caught=2 not-caught=0 false-system-mark=0 other-system=1", "other-system"));
  ASSERT_TRUE(report.has_value()) << report.error();
  EXPECT_EQ(report->faults, 3U);
  EXPECT_EQ(report->run(), 2U);
  EXPECT_EQ(report->other_system(), 1U);
  EXPECT_EQ(report->verdicts.at("caught"), 2U);

  DocsInputs in = inputs();
  in.files.back().text = report_with_other_system("caught=2 other-system=1", "other-system");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| faults run | for another system, not run | scope | summary |\n"
                  "|---|---|---|---|---|---|---|\n"
                  "| [fault-injection-1.txt](results/linux-zen1/fault-injection-1.txt) | "
                  "`0123456` | 2026-01-02T03:04:05Z | 2 | 1 | all 2 faults | caught=2 "
                  "other-system=1 |\n"))
      << docs->results_md;
  const auto plain = render_docs(inputs());
  ASSERT_TRUE(plain.has_value()) << plain.error();
  EXPECT_TRUE(has(plain->results_md, "2026-01-02T03:04:05Z | 2 | 0 | all 2 faults |"))
      << plain->results_md;

  for (const auto& [summary, third, error] : std::initializer_list<std::array<std::string_view, 3>>{
           {"caught=3 other-system=0", "other-system",
            "the summary says caught=3, and 2 of its lines are caught"},
           {"caught=2 not-caught=0", "other-system",
            "the summary does not name other-system, the verdict of 1 of its lines"},
           {"caught=2 other-system=1 caught=2", "other-system", "\"caught=2\" is not a verdict"},
           {"caught=2 run=1", "other-system", "\"run=1\" is not a verdict the tool knows"},
           {"caught=2 skipped=1", "skipped",
            "a fault's verdict is not one the tool knows: skipped"},
       }) {
    const auto refused = parse_fault_report(report_with_other_system(summary, third));
    ASSERT_FALSE(refused.has_value()) << summary;
    EXPECT_TRUE(has(refused.error(), error)) << refused.error();
  }
}

TEST(FaultCount, CountsTheManifestByKindAndTheMarkedFaultsApart) {
  const auto plain = fault_count_sentence(kManifest);
  ASSERT_TRUE(plain.has_value()) << plain.error();
  EXPECT_EQ(*plain,
            "There are 3 faults: 1 against the oracles, 2 against the checks and 0 against the "
            "fuzz targets.");
  // A marked fault is one of its kind too: 5 checks marked for Linux are 5 of the 707.
  const auto marked =
      fault_count_sentence(manifest(75, 702, 32, {"Linux", "Linux", "Linux", "Linux", "Linux"}));
  ASSERT_TRUE(marked.has_value()) << marked.error();
  EXPECT_EQ(*marked,
            "There are 814 faults: 75 against the oracles, 707 against the checks and 32 against "
            "the fuzz targets. 5 of them are marked for Linux and are not run on another system.");
  const auto one = fault_count_sentence(manifest(1, 1, 1, {"Darwin"}));
  ASSERT_TRUE(one.has_value()) << one.error();
  EXPECT_EQ(*one,
            "There are 4 faults: 1 against the oracles, 2 against the checks and 1 against the "
            "fuzz targets. 1 of them is marked for macOS and is not run on another system.");
  const auto both = fault_count_sentence(manifest(0, 0, 1, {"Darwin", "Linux", "Linux"}));
  ASSERT_TRUE(both.has_value()) << both.error();
  EXPECT_EQ(*both,
            "There are 4 faults: 0 against the oracles, 3 against the checks and 1 against the "
            "fuzz targets. 2 of them are marked for Linux and 1 for macOS, and none of them is "
            "run on a system other than its own.");
}

TEST(FaultCount, RefusesAManifestItCannotRead) {
  for (const auto& [text, error] : std::initializer_list<std::pair<std::string, std::string_view>>{
           {"", "faults/manifest.json: "},
           {R"({"faults": [)", "faults/manifest.json: "},
           {"[]", "no list of faults"},
           {R"({"faults": []})", "no list of faults"},
           {R"({"faults": {}})", "no list of faults"},
           {R"({"faults": [1]})", "fault 1 is not an object"},
           {R"({"faults": [{"id": "a"}]})", R"(fault 1's kind "" is not one the tool knows)"},
           {manifest(1, 0, 0) + "x", "faults/manifest.json: "},
           {R"({"faults": [{"kind": "oracle"}, {"kind": "sanitizer"}]})",
            R"(fault 2's kind "sanitizer" is not one the tool knows)"},
           {R"({"faults": [{"kind": 1}]})", "fault 1's kind is not a string"},
           {manifest(1, 0, 0, {"Windows"}),
            R"(fault 2's system "Windows" is not one the tool knows)"},
           {R"({"faults": [{"kind": "check", "system": ""}]})",
            R"(fault 1's system "" is not one the tool knows)"},
           {manifest(1, 0, 0, {"linux"}), R"(fault 2's system "linux" is not one the tool knows)"},
           {R"({"faults": [{"kind": "check", "system": null}]})",
            "fault 1's system is not a string"},
       }) {
    const auto refused = fault_count_sentence(text);
    ASSERT_FALSE(refused.has_value()) << text << " gave " << refused.value();
    EXPECT_TRUE(has(refused.error(), error)) << refused.error();
  }
}

TEST(FaultCount, SplicesBetweenItsMarkersOnOneLine) {
  const std::string begin(kFaultCountBegin);
  const std::string end(kFaultCountEnd);
  const std::string readme = "# r\n\nA check. " + begin + "There are 2." + end + " More.\n";
  const auto spliced = splice_fault_count(readme, "There are 3.");
  ASSERT_TRUE(spliced.has_value()) << spliced.error();
  EXPECT_EQ(*spliced, "# r\n\nA check. " + begin + "There are 3." + end + " More.\n");
  EXPECT_EQ(splice_fault_count(*spliced, "There are 3."), *spliced);
  const std::string no_end = "# r " + begin + " x\n";
  const std::string reversed = end + " x " + begin + "\n";
  const std::string two_lines = begin + "x\n" + end + "\n";
  const std::string twice = begin + end + begin + end + "\n";
  for (const std::string& bad : {std::string("# r\n"), no_end, reversed, two_lines, twice}) {
    EXPECT_FALSE(splice_fault_count(bad, "There are 3.").has_value()) << bad;
  }
  EXPECT_FALSE(splice_fault_count(readme, "There are\n3.").has_value());
}

TEST(Headline, SplicesBetweenTheMarkersOnly) {
  const std::string begin(kHeadlineBegin);
  const std::string end(kHeadlineEnd);
  const std::string readme = "# r\n\n" + begin + "\nold\n" + end + "\n\nrest\n";
  const auto spliced = splice_headline(readme, "new\n");
  ASSERT_TRUE(spliced.has_value()) << spliced.error();
  EXPECT_EQ(*spliced, "# r\n\n" + begin + "\nnew\n" + end + "\n\nrest\n");
  EXPECT_FALSE(splice_headline("# r\n", "new\n").has_value());
  EXPECT_FALSE(splice_headline(end + "\n" + begin + "\n", "new\n").has_value());
  EXPECT_FALSE(splice_headline(readme + begin + "\n", "new\n").has_value());
}

TEST(Headline, FindsTheTargetHeadingAndTheFirstDifference) {
  EXPECT_EQ(target_heading(kBenchmarks, "MC-1"),
            "MC-1: Asian: 1.044 million paths/s, single thread");
  EXPECT_FALSE(target_heading(kBenchmarks, "MC-2").has_value());
  EXPECT_FALSE(target_heading(kBenchmarks, "MC").has_value());
  EXPECT_EQ(first_difference_line("a\nb\n", "a\nb\n"), 0U);
  EXPECT_EQ(first_difference_line("a\nb\n", "a\nc\n"), 2U);
  EXPECT_EQ(first_difference_line("a\n", "a\nb\n"), 2U);
}

// --- results/verdicts.csv ---

// inputs() with AAD-1 met on its scalar reading and missed on lanes, a host-free test verdict
// (RNG-3), and a target measured with no verdict (AAD-8).
DocsInputs judged_inputs() {
  DocsInputs in = inputs();
  in.benchmarks = kBenchmarks;
  in.benchmarks +=
      "\n### AAD-8: second order\n\n### RNG-3: accuracy\n- Measured: missed, by a test.\n";
  state(in.benchmarks, "AAD-1", "on `linux-zen1`: 2 on scalar code, met; on lanes it misses.");
  state(in.benchmarks, "AAD-5", "on `linux-zen1`: missed.");
  state(in.benchmarks, "MC-1", "on `linux-zen1`: missed.");
  state(in.benchmarks, "MEM-4", "on `linux-zen1`: met.");
  state(in.benchmarks, "AAD-8", "on `linux-zen1`: reported, no bar; the parameters are fixed.");
  in.verdicts.replace(in.verdicts.find("AAD-1,linux-zen1,,met,"), 22,
                      "AAD-1,linux-zen1,scalar,met,");
  in.verdicts +=
      "AAD-1,linux-zen1,lanes,missed,files,results/linux-zen1/a.txt,,,,\n"
      "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,,,,\n"
      "RNG-3,any,,missed,test,MathInverseNormal.ProductionMatchesTheTable,,,,the test\n";
  in.tests = {"MathInverseNormal.ProductionMatchesTheTable", "Other.Test"};
  quote(in, "AAD-1,linux-zen1,", "");
  quote(in, "AAD-1,linux-zen1,scalar", "2 on scalar code, met");
  quote(in, "AAD-1,linux-zen1,lanes", "on lanes it misses");
  quote(in, "RNG-3,any,", "Measured: missed");
  return in;
}

// judged_inputs() with MEM-5, two conditions on linux-zen1 and two outcomes on one line, each
// row with the words of the line that state it.
DocsInputs two_conditions() {
  DocsInputs in = judged_inputs();
  in.benchmarks +=
      "\n### MEM-5: peak RSS\n- Measured on `linux-zen1`: 1.05 on one thread, met; "
      "1.15 on two threads, missed.\n";
  in.verdicts +=
      "MEM-5,linux-zen1,one thread,met,files,results/linux-zen1/a.txt,,,,\n"
      "MEM-5,linux-zen1,two threads,missed,files,results/linux-zen1/a.txt,,,,\n";
  quote(in, "MEM-5,linux-zen1,one thread", "1.05 on one thread, met");
  quote(in, "MEM-5,linux-zen1,two threads", "1.15 on two threads, missed");
  return in;
}

std::string swapped(std::string text, std::string_view a, std::string_view b) {
  const std::size_t at = text.find(a);
  text.replace(at, a.size(), b);
  return text;
}

TEST(Verdicts, TwoConditionsOfOneLineEachQuoteTheirWords) {
  const auto docs = render_docs(two_conditions());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "| one thread | met |")) << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "| two threads | missed |"));
  EXPECT_TRUE(has(docs->results_md, "[`results/stated.csv`](results/stated.csv)"));
}

// The verdicts of two conditions swapped: the union of a target's outcomes on its host is the
// same, so only the words each row quotes can tell.
TEST(Verdicts, RefusesVerdictsSwappedBetweenConditions) {
  DocsInputs in = two_conditions();
  in.verdicts = swapped(in.verdicts, "one thread,met", "one thread,missed");
  in.verdicts = swapped(in.verdicts, "two threads,missed", "two threads,met");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "results/stated.csv: MEM-5 on linux-zen1 (one thread): "
                  "\"1.05 on one thread, met\" holds met, and the row is missed"))
      << docs.error();

  // Swapping the quotes as well leaves each row's condition in none of its words.
  quote(in, "MEM-5,linux-zen1,one thread", "1.15 on two threads, missed");
  quote(in, "MEM-5,linux-zen1,two threads", "1.05 on one thread, met");
  const auto both = render_docs(in);
  ASSERT_FALSE(both.has_value());
  EXPECT_TRUE(has(both.error(),
                  "MEM-5 on linux-zen1 (one thread): the condition's word `one` "
                  "is in none of its quotes"))
      << both.error();
}

// A quote cut off before the size or the bar its sentence goes on to give is refused, whether the
// rest begins with a comma, a space or "is"; one that ends where its clause does, or before "by
// test", stands.
TEST(Verdicts, RefusesAQuoteCutOffBeforeItsSizeOrItsBar) {
  const auto with = [](std::string_view line, std::string_view quoted) {
    DocsInputs in = two_conditions();
    in.benchmarks = swapped(in.benchmarks, "1.15 on two threads, missed", line);
    quote(in, "MEM-5,linux-zen1,two threads", quoted);
    return render_docs(in);
  };
  constexpr std::string_view kQuote = "1.15 on two threads, missed";
  for (const std::string_view rest :
       {" by 0.06", ", by 0.06", ", against 1.09", " against 1.09", " over 1.09"}) {
    const auto docs = with(std::string(kQuote) + std::string(rest), kQuote);
    ASSERT_FALSE(docs.has_value()) << rest;
    EXPECT_TRUE(has(docs.error(), "results/stated.csv: MEM-5 on linux-zen1 (two threads): \"" +
                                      std::string(kQuote) + "\" stops before \"" +
                                      std::string(rest)))
        << docs.error();
    const std::string whole = std::string(kQuote) + std::string(rest);
    const auto stands = with(whole, whole);
    EXPECT_TRUE(stands.has_value()) << stands.error();
  }
  const auto bar = with("on two threads, missed: 1.15, where the bar is 1.09",
                        "on two threads, missed: 1.15, where the bar");
  ASSERT_FALSE(bar.has_value());
  EXPECT_TRUE(has(bar.error(), "stops before \" is 1.09")) << bar.error();
  const auto tested = with(std::string(kQuote) + ", by test", kQuote);
  EXPECT_TRUE(tested.has_value()) << tested.error();
}

// A row beside the two, with a verdict the line states for another condition.
TEST(Verdicts, RefusesARowNoWordsOfItsLineState) {
  DocsInputs in = two_conditions();
  in.verdicts += "MEM-5,linux-zen1,eight threads,met,files,results/linux-zen1/a.txt,,,,\n";
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "results/verdicts.csv: MEM-5 on linux-zen1 (eight threads) is "
                  "met, and results/stated.csv has no row for it"))
      << docs.error();
  quote(in, "MEM-5,linux-zen1,eight threads", "eight threads, met");
  const auto quoted = render_docs(in);
  ASSERT_FALSE(quoted.has_value());
  EXPECT_TRUE(has(quoted.error(),
                  "MEM-5 on linux-zen1 (eight threads): \"eight threads, met\" is "
                  "in no counted \"Measured\" line of MEM-5 that names linux-zen1"))
      << quoted.error();
}

// A verdict a line states that no row's words cover: a third reading of the same target.
TEST(Verdicts, RefusesAVerdictWordNoRowQuotes) {
  DocsInputs in = two_conditions();
  in.benchmarks =
      swapped(in.benchmarks, "two threads, missed.", "two threads, missed; 1.2 on eight, missed.");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  ": `missed` in \"1.2 on eight, missed\" states a verdict of MEM-5 "
                  "on linux-zen1 that no row of results/stated.csv quotes"))
      << docs.error();
}

TEST(Verdicts, RefusesQuotesWithNoVerdictWordOrNoRow) {
  DocsInputs in = two_conditions();
  quote(in, "MEM-5,linux-zen1,one thread", "1.05 on one thread");
  const auto bare = render_docs(in);
  ASSERT_FALSE(bare.has_value());
  EXPECT_TRUE(has(bare.error(), "MEM-5 on linux-zen1 (one thread): no quote holds a verdict word"))
      << bare.error();

  in = two_conditions();
  quote(in, "MEM-5,linux-zen1,three threads", "1.05 on one thread, met");
  const auto orphan = render_docs(in);
  ASSERT_FALSE(orphan.has_value());
  EXPECT_TRUE(has(orphan.error(),
                  "results/stated.csv: MEM-5 on linux-zen1 (three threads) has no "
                  "met or missed row in results/verdicts.csv"))
      << orphan.error();
}

TEST(Docs, RefusesWhatIsNotAFoldersTable) {
  DocsInputs in = inputs();
  for (const auto& [table, reason] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"folder,what\n", "results/folders.csv: the header is not folder,what,explained"},
           {"folder,what,explained\na/b,x,docs/R.md\n", "line 2: a/b is not a folder's name"},
           {"folder,what,explained\na,,docs/R.md\n", "line 2: a folder needs a what and a page"},
           {"folder,what,explained\na,x|y,docs/R.md\n", "line 2: the what holds a '|'"},
           {"folder,what,explained\na,x,R.md\n", "line 2: R.md is not docs/<name>.md"},
           {"folder,what,explained\na,x,docs/R.md\na,y,docs/R.md\n",
            "line 3: a second row for a"}}) {
    in.folders_table = std::string(table);
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << table;
    EXPECT_TRUE(has(docs.error(), reason)) << docs.error();
  }
  in.folders_table = "folder,what,explained\n# a comment\na,x,docs/R.md\n";
  in.folders = {{.host_dir = "linux-zen1", .name = "a", .files = 1}};
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "`results/linux-zen1/a/` holds 1 file: x."));
}

// A rerun of a workload in the same build: the tables read the later file and the earlier one
// stays in the Files table; a verdicts row that cites the earlier file, or a "Measured" line that
// names it, is refused until the writer brings it up to date.
TEST(Verdicts, ALaterRunOfAWorkloadIsReadAndWhatCitesTheEarlierOneIsRefused) {
  DocsInputs in = judged_inputs();
  const auto first = render_docs(in);
  ASSERT_TRUE(first.has_value()) << first.error();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "z-rerun.txt",
                      .text = results_text("linux-zen1", section(), "2026-01-02T03:04:07Z")});
  const auto refused = render_docs(in);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(has(refused.error(),
                  "on linux-zen1 cites a.txt, and z-rerun.txt is a later run of "
                  "w in build baseline: the row is the writer's to bring up to "
                  "date"))
      << refused.error();

  recite(in, "a.txt", "z-rerun.txt");
  const std::string counted = in.benchmarks;
  in.benchmarks = swapped(in.benchmarks, "on lanes it misses.", "on lanes it misses, in a.txt.");
  const auto line = render_docs(in);
  ASSERT_FALSE(line.has_value());
  EXPECT_TRUE(has(line.error(),
                  "a \"Measured\" line of AAD-1 names a.txt, and z-rerun.txt is a "
                  "later run of w in build baseline: the line is the writer's to "
                  "bring up to date"))
      << line.error();

  in.benchmarks = counted;
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "[z-rerun.txt](results/linux-zen1/z-rerun.txt)"));
  EXPECT_TRUE(has(docs->results_md, "[a.txt](results/linux-zen1/a.txt)"));
  EXPECT_NE(docs->headline, first->headline);
}

// --- later runs by benchmark name, the retired names, and files a line names ---

// A file of benchmark rows only, one a name, as the SIMD bench writes them.
std::string named_text(std::string_view started, std::initializer_list<std::string_view> names,
                       std::string_view build = "baseline", std::string_view label = "linux-zen1") {
  ResultsFile raw = testing::raw_file();
  testing::set_field(raw, "claim", "result");
  testing::set_field(raw, "host_label", label);
  testing::set_field(raw, "os", label == "mac-m4max" ? "macOS 27.2" : "Linux, synthetic");
  testing::set_field(raw, "run_started_at", started);
  testing::set_field(raw, "simd_cmake_target", build);
  testing::set_field(raw, "simd_target", build == "avx2" ? "AVX2" : "SSE2");
  raw.sections.clear();
  std::string entries;
  for (const std::string_view name : names) {
    entries += std::string(entries.empty() ? "" : ", ") + R"({"run_name": ")" + std::string(name) +
               R"(/iterations:1/repeats:3/manual_time", "aggregate_name": "mean", )"
               R"("time_unit": "ns", "real_time": 100})";
  }
  raw.sections.push_back({.name = std::string(kBenchmarkSection),
                          .body = "{\n  \"context\": {\"date\": \"2026-01-02T03:04:06+00:00\"},\n"
                                  "  \"benchmarks\": [" +
                                  entries + "]\n}\n"});
  for (const std::string_view name : names) {
    raw.sections.push_back({.name = "histogram_" + std::string(name),
                            .body = "unit ns\nbatches 60000\ngate_ns 200.0\np50 100\np99 120\n"
                                    "max 900\n"});
  }
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  test_case.request.current_host_label = std::string(label);
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return stamped.value_or("");
}

DocsFile named_file(std::string_view name, std::string_view started,
                    std::initializer_list<std::string_view> names,
                    std::string_view build = "baseline", std::string_view label = "linux-zen1") {
  return {.host_dir = std::string(label),
          .name = std::string(name),
          .text = named_text(started, names, build, label)};
}

// judged_inputs() with AAD-8's row citing `also` (paths under results/linux-zen1/) beside a.txt.
DocsInputs citing(std::initializer_list<std::string_view> also) {
  DocsInputs in = judged_inputs();
  std::string files = "results/linux-zen1/a.txt";
  for (const std::string_view name : also) {
    files += " results/linux-zen1/" + std::string(name);
  }
  in.verdicts = swapped(in.verdicts, "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,",
                        "AAD-8,linux-zen1,,none,files," + files + ",");
  return in;
}

constexpr std::string_view kRetired =
    "# a comment\nretired,successors,why\n"
    "simd-math.exp-scalar,simd-math.exp-novec simd-math.exp-plain simd-math.exp-indirect,timed "
    "through a pointer, one call a value\n";

constexpr std::string_view kOld = "2026-01-02T03:04:07Z";
constexpr std::string_view kNew = "2026-01-02T03:04:09Z";

// A later file of the same host, build and claim replaces an earlier one when it holds each of the
// earlier one's benchmark names, or a successor the retired list gives it; a file holding only
// some of them replaces nothing.
TEST(Verdicts, ALaterFileHoldingEveryNameOrASuccessorReplacesTheEarlierOne) {
  // A new combined file, without exp-scalar but with its successors, replaces the old one.
  DocsInputs in = citing({"s1.txt"});
  in.retired_names = kRetired;
  in.files.push_back(named_file(
      "s1.txt", kOld, {"simd-math.exp-scalar", "simd-math.exp-lanes-1", "simd-math.log-scalar"}));
  const auto alone = render_docs(in);
  ASSERT_TRUE(alone.has_value()) << alone.error();
  in.files.push_back(
      named_file("s2.txt", kNew,
                 {"simd-math.exp-novec", "simd-math.exp-plain", "simd-math.exp-indirect",
                  "simd-math.exp-lanes-1", "simd-math.log-scalar"}));
  const auto combined = render_docs(in);
  ASSERT_FALSE(combined.has_value());
  EXPECT_TRUE(has(combined.error(),
                  "results/verdicts.csv: AAD-8 on linux-zen1 cites s1.txt, and s2.txt is a later "
                  "run of every benchmark of s1.txt in build baseline: the row is the writer's to "
                  "bring up to date"))
      << combined.error();

  // A file of one successor replaces the old file of the one retired name.
  in = citing({"s3.txt"});
  in.retired_names = kRetired;
  in.files.push_back(named_file("s3.txt", kOld, {"simd-math.exp-scalar"}));
  in.files.push_back(named_file("s4.txt", kNew, {"simd-math.exp-novec"}));
  const auto one = render_docs(in);
  ASSERT_FALSE(one.has_value());
  EXPECT_TRUE(has(one.error(),
                  "cites s3.txt, and s4.txt is a later run of every benchmark of "
                  "s3.txt in build baseline"))
      << one.error();
  // Without the retired list the successor is another name, and nothing is replaced.
  in.retired_names = "retired,successors,why\n";
  const auto unlisted = render_docs(in);
  EXPECT_TRUE(unlisted.has_value()) << unlisted.error();

  // A per-kernel file never replaces a combined one: it holds only some of its names.
  in = citing({"s5.txt"});
  in.retired_names = kRetired;
  in.files.push_back(named_file("s5.txt", kOld, {"simd-math.exp-scalar", "simd-math.exp-lanes-1"}));
  in.files.push_back(named_file("s6.txt", kNew, {"simd-math.exp-scalar"}));
  const auto partial = render_docs(in);
  EXPECT_TRUE(partial.has_value()) << partial.error();
  // Nor does a file of another build, or a file started earlier.
  in.files.back() =
      named_file("s6.txt", kNew, {"simd-math.exp-scalar", "simd-math.exp-lanes-1"}, "avx2");
  const auto other_build = render_docs(in);
  EXPECT_TRUE(other_build.has_value()) << other_build.error();
  in.files.back() = named_file("s6.txt", "2026-01-02T03:04:06Z",
                               {"simd-math.exp-scalar", "simd-math.exp-lanes-1"});
  const auto earlier = render_docs(in);
  EXPECT_TRUE(earlier.has_value()) << earlier.error();
}

// A row or a counted line that names an earlier file stands when it also names every later file
// that replaces it: it speaks of each run. The earlier file alone, or with some of the later ones,
// is refused.
TEST(Verdicts, AnEarlierFileStandsBesideEveryLaterFileThatReplacesIt) {
  DocsInputs in = judged_inputs();
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "b.txt",
                      .text = results_text("linux-zen1", section(), kOld)});
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "c.txt",
                      .text = results_text("linux-zen1", section(), kNew)});
  const std::string bare = in.verdicts;
  recite(in, "a.txt", "a.txt results/linux-zen1/b.txt results/linux-zen1/c.txt");
  const auto every = render_docs(in);
  ASSERT_TRUE(every.has_value()) << every.error();
  EXPECT_TRUE(has(every->results_md,
                  "[a.txt](results/linux-zen1/a.txt), [b.txt](results/linux-zen1/b.txt), "
                  "[c.txt](results/linux-zen1/c.txt)"))
      << every->results_md;

  in.verdicts = bare;
  recite(in, "a.txt", "a.txt results/linux-zen1/c.txt");
  const auto some = render_docs(in);
  ASSERT_FALSE(some.has_value());
  EXPECT_TRUE(has(some.error(),
                  "on linux-zen1 cites a.txt, and b.txt is a later run of w in build baseline: "
                  "the row is the writer's to bring up to date"))
      << some.error();

  in.verdicts = bare;
  recite(in, "a.txt", "c.txt");
  const auto latest = render_docs(in);
  ASSERT_TRUE(latest.has_value()) << latest.error();
  in.benchmarks = swapped(in.benchmarks, "on lanes it misses.",
                          "on lanes it misses, in a.txt, b.txt and c.txt.");
  const auto line = render_docs(in);
  EXPECT_TRUE(line.has_value()) << line.error();
  in.benchmarks = swapped(in.benchmarks, "in a.txt, b.txt and c.txt.", "in a.txt and c.txt.");
  const auto short_line = render_docs(in);
  ASSERT_FALSE(short_line.has_value());
  EXPECT_TRUE(has(short_line.error(),
                  "a \"Measured\" line of AAD-1 names a.txt, and b.txt is a later run of w in "
                  "build baseline: the line is the writer's to bring up to date"))
      << short_line.error();
}

TEST(Verdicts, ARowCitingARetiredNameIsRefusedOnceItsHostHasASuccessor) {
  DocsInputs in = citing({"s1.txt"});
  in.retired_names = kRetired;
  in.files.push_back(named_file("s1.txt", kOld, {"simd-math.exp-scalar", "simd-math.exp-lanes-1"}));
  ASSERT_TRUE(render_docs(in).has_value());
  // Another host's successor is not this host's.
  in.files.push_back(named_file("m9.txt", kNew, {"simd-math.exp-plain"}, "baseline", "mac-m4max"));
  const auto other_host = render_docs(in);
  ASSERT_TRUE(other_host.has_value()) << other_host.error();
  // A file of another build replaces nothing, and still holds a successor on the host.
  in.files.push_back(named_file("s9.txt", kNew, {"simd-math.exp-novec"}, "avx2"));
  const auto refused = render_docs(in);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(has(refused.error(),
                  "results/verdicts.csv: AAD-8 on linux-zen1 cites s1.txt, which holds "
                  "simd-math.exp-scalar, a retired name, and s9.txt holds its successor "
                  "simd-math.exp-novec: the row is the writer's to bring up to date"))
      << refused.error();
  // Without s1.txt the row stands.
  in.verdicts = swapped(in.verdicts, "results/linux-zen1/a.txt results/linux-zen1/s1.txt,",
                        "results/linux-zen1/a.txt,");
  EXPECT_TRUE(render_docs(in).has_value());
}

TEST(Docs, RefusesWhatIsNotARetiredNamesTable) {
  DocsInputs in = judged_inputs();
  in.retired_names = kRetired;
  ASSERT_TRUE(render_docs(in).has_value());
  for (const auto& [table, reason] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"retired,successors\n",
            "results/retired-names.csv: the header is not retired,successors,why"},
           {"retired,successors,why\nx.a-scalar\n", "line 2: a row is retired,successors,why"},
           {"retired,successors,why\nx.a-scalar,,why\n", "line 2: x.a-scalar has no successor"},
           {"retired,successors,why\nx.a-scalar,x.a-novec,\n", "line 2: x.a-scalar gives no why"},
           {"retired,successors,why\nx a,x.a-novec,why\n", "line 2: x a is not a benchmark name"},
           {"retired,successors,why\nx.a-scalar,x.a-scalar,why\n",
            "line 2: x.a-scalar is its own successor"},
           {"retired,successors,why\nx.a-scalar,x.a-novec,why\nx.a-scalar,x.a-plain,why\n",
            "line 3: a second row for x.a-scalar"}}) {
    in.retired_names = std::string(table);
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << table;
    EXPECT_TRUE(has(docs.error(), reason)) << docs.error();
  }
}

// A counted "Measured" line that names a results file, by its path, its name or its
// stamp-ended stem, names one the tree holds under that host. A folder's files are not read,
// and a line that names one is not held to this.
TEST(Verdicts, RefusesACountedLineNamingAResultsFileNotInTheTree) {
  DocsInputs in = judged_inputs();
  in.files.push_back(named_file("s-20260102T030407Z.txt", kOld, {"simd-math.exp-lanes-1"}));
  const std::string counted = in.benchmarks;
  for (const std::string_view named :
       {"`results/linux-zen1/s-20260102T030407Z.txt`", "`s-20260102T030407Z`",
        "`s-20260102T030407Z.txt`", "`results/linux-zen1/iteration/x-20260102T030407Z.txt`",
        "the run 20260102T030407Z"}) {
    in.benchmarks = swapped(counted, "on lanes it misses.",
                            "on lanes it misses, in " + std::string(named) + ".");
    const auto docs = render_docs(in);
    EXPECT_TRUE(docs.has_value()) << named << ": " << docs.error();
  }
  for (const auto& [named, reason] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"`results/linux-zen1/gone-20260102T030407Z.txt`",
            "names results/linux-zen1/gone-20260102T030407Z.txt, which is not a results file "
            "in the tree"},
           {"`gone-20260102T030407Z`",
            "names gone-20260102T030407Z, which is not a results file in the tree"},
           {"`results/mac-m4max/s-20260102T030407Z.txt`",
            "names results/mac-m4max/s-20260102T030407Z.txt, which is not a results file in the "
            "tree"}}) {
    in.benchmarks = swapped(counted, "on lanes it misses.",
                            "on lanes it misses, in " + std::string(named) + ".");
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << named;
    EXPECT_TRUE(has(docs.error(), "BENCHMARKS.md line ")) << docs.error();
    EXPECT_TRUE(has(docs.error(), reason)) << docs.error();
  }
  // A "Waiting" line is not counted, and may name a file to come.
  in.benchmarks =
      counted + "\n### AAD-9: later\n- Waiting on `linux-zen1` for gone-20260102T030407Z.\n";
  in.verdicts += "AAD-9,linux-zen1,a run,waiting,pending,,,,,runs again\n";
  const auto waiting = render_docs(in);
  EXPECT_TRUE(waiting.has_value()) << waiting.error();
}

// A reportable file is read back against the stamp's rules, so an edit after stamping that
// breaks one keeps it off the pages.
TEST(Docs, RefusesAReportableFileThatTheStampsRulesRefuse) {
  DocsInputs in = inputs();
  in.files.front().text =
      swapped(in.files.front().text, "build_type: Release", "build_type: Debug");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "linux-zen1/a.txt: reportable, and the stamp's rules refuse it: "
                  "build type is Debug"))
      << docs.error();
}

// A test row names the tests that hold it, each a TEST line under tests/; a curated file under
// references/ has a basis of its own, and is not shown as a test.
TEST(Verdicts, ATestRowNamesItsTestsAndACuratedFileIsNoTest) {
  DocsInputs in = judged_inputs();
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "| the test `MathInverseNormal.ProductionMatchesTheTable` |"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "| a test |"));

  in.verdicts =
      swapped(in.verdicts, ",test,MathInverseNormal.ProductionMatchesTheTable,", ",test,,");
  const auto unnamed = render_docs(in);
  ASSERT_FALSE(unnamed.has_value());
  EXPECT_TRUE(has(unnamed.error(), "a files, test or reference row names what holds it"))
      << unnamed.error();

  in = judged_inputs();
  in.tests = {"Other.Test"};
  const auto renamed = render_docs(in);
  ASSERT_FALSE(renamed.has_value());
  EXPECT_TRUE(has(renamed.error(),
                  "RNG-3 on any names the test "
                  "MathInverseNormal.ProductionMatchesTheTable, which no TEST or "
                  "TEST_F line under tests/ defines"))
      << renamed.error();

  in = judged_inputs();
  in.benchmarks += "\n### QL-2: accuracy\n- Measured on `mac-m4max`: met, in a curated file.\n";
  in.verdicts += "QL-2,mac-m4max,,met,reference,references/q.csv,,,,curated\n";
  quote(in, "QL-2,mac-m4max,", "met, in a curated file");
  in.references = {"references/q.csv"};
  const auto curated = render_docs(in);
  ASSERT_TRUE(curated.has_value()) << curated.error();
  EXPECT_TRUE(has(curated->results_md,
                  "| the curated file [references/q.csv](references/q.csv), "
                  "rerun by no check |"))
      << curated->results_md;
  EXPECT_TRUE(has(curated->results_md, "`mac-m4max`, from a curated file: 1 target judged."));
  in.references.clear();
  const auto missing = render_docs(in);
  ASSERT_FALSE(missing.has_value());
  EXPECT_TRUE(has(missing.error(), "names references/q.csv, which is not a file under references/"))
      << missing.error();
}

TEST(Verdicts, ReadsTheTestNamesOfASourceFile) {
  EXPECT_EQ(test_names("#include <x>\nTEST(Suite, OneName) {\n  TEST(Not, AtTheStart);\n"
                       "TEST_F(Fixture, Two) {}\nTEST_P(Param, Three) {}\nTEST(Bad name, X) {}\n"
                       "TEST(Suite,Spaceless) {}\n"),
            (std::vector<std::string>{"Suite.OneName", "Fixture.Two", "Suite.Spaceless"}));
}

// A number is a run of digits with its decimal point, thousands commas and exponent; an id, a
// commit and a stamp are not numbers.
TEST(Docs, CountsTheNumbersOfAText) {
  EXPECT_EQ(count_numbers("AAD-1 2.18 8bb2116 20261117T070836Z 1,044,000 1e6 3.0e-6 x2 0.5."), 5U);
  EXPECT_EQ(count_numbers("cpus 4,6; at 03:04:05; [a.txt](results/a.txt)"), 4U);
  EXPECT_EQ(count_numbers(""), 0U);
}

// The pages say what --check holds and does not read, and count every number on them by kind:
// the kinds add up to every number of both pages, and each count is the fixture's.
TEST(Docs, TheInventoryCountsEveryNumberOnThePagesByKind) {
  const auto docs = render_docs(judged_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  std::size_t all = 0;
  std::size_t held = 0;
  for (const InventoryRow& row : docs->inventory) {
    all += row.numbers;
    held += row.held ? row.numbers : 0;
  }
  EXPECT_EQ(all, count_numbers(docs->headline) + count_numbers(docs->fault_count) +
                     count_numbers(docs->results_md));
  std::string counts;
  for (const InventoryRow& row : docs->inventory) {
    counts +=
        std::to_string(row.numbers) + (row.held ? " held: " : " not held: ") + row.kind + "\n";
  }
  EXPECT_EQ(counts, kInventoryCounts) << counts;
  EXPECT_TRUE(has(docs->results_md, "## What the check holds\n")) << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "Held by a check: " + std::to_string(held) +
                                        "; held by none: " + std::to_string(all - held) + "."))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "It does not read: "));
  EXPECT_TRUE(has(docs->results_md,
                  "Of the 1 reportable results files, 1 were run from an "
                  "exported tree"))
      << docs->results_md;
}

// The verdicts section says which of its rows a check recomputes and which rest on quoted words.
TEST(Docs, TheVerdictsSayWhatHoldsThem) {
  const auto docs = render_docs(judged_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "Of the 6 met or missed rows, 4 name a headline row, whose verdict the generator "
                  "computes from its file and its bar; the other "))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "and the withdrawn and rerun figures, are copied from "
                  "`results/verdicts.csv`"));
  EXPECT_FALSE(has(docs->results_md, "Every number here comes from a committed file"));
}

// The oracle row says that its file records one run, which no check reruns.
TEST(Docs, TheOracleRowSaysNoCheckRerunsIt) {
  const auto docs = render_docs(inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "counted from `references/r.csv` as committed, which records "
                  "one run; no check reruns that run"))
      << docs->results_md;
}

// The README's first screen: one machine named once above the table, then four columns: what,
// the source's bar and whose, the figure linked to its file, the outcome; then one count line.
TEST(Docs, TheFirstScreenShowsTheSpecsRowsInFourColumns) {
  const auto docs = render_docs(inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(docs->headline.starts_with(
      "Every figure in this table is from Zen 1, and each links its results file.\n\n"
      "| what | the source's bar | measured | verdict |\n|---|---|---|---|\n"
      "| plain words | below 3.0, Savine | [2](results/linux-zen1/a.txt) | met |\n\n"
      "Every target, by machine: Zen 1, "))
      << docs->headline;
  EXPECT_TRUE(has(docs->headline, ". [Every verdict, with its file](RESULTS.md#verdicts).\n"));
  EXPECT_FALSE(has(docs->headline, "AAD-"));
  EXPECT_FALSE(has(docs->headline, "commit"));
  // RESULTS.md keeps the whole table and the counts.
  EXPECT_TRUE(has(docs->results_md, "| target | measured | host | verdict | computed as |"));
  EXPECT_TRUE(has(docs->results_md, "AAD-5: within 1.25"));
}

// A place on the first screen holds one row of the spec, and every row there is of one machine.
TEST(Docs, RefusesTwoRowsInOnePlaceOrTwoMachinesOnTheFirstScreen) {
  DocsInputs in = inputs();
  in.spec = swapped(in.spec, "times the hand adjoint,plain words,,",
                    "times the hand adjoint,plain "
                    "words,Savine,1");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "headline.csv: AAD-5 on linux-zen1 takes first-screen "
                  "row 1, which AAD-1 on linux-zen1 has: a row there "
                  "holds one figure"))
      << render_docs(in).error();
  in = inputs();
  in.files.push_back(
      {.host_dir = "mac-m4max", .name = "m.txt", .text = results_text("mac-m4max", section())});
  in.spec = swapped(in.spec, "multiple,AAD-5,",
                    "multiple,AAD-1,mac-m4max,w,tape/price,3.0,below "
                    "3.0,below,1,,times one pricing,The same on the "
                    "other host,Savine,2\nmultiple,AAD-5,");
  in.verdicts += "AAD-1,mac-m4max,,met,files,results/mac-m4max/m.txt,w tape/price,,,\n";
  in.benchmarks = swapped(in.benchmarks, "multiple below 3.0\n",
                          "multiple below 3.0\n- Measured "
                          "on `mac-m4max`: met.\n");
  quote(in, "AAD-1,mac-m4max,", "met");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "headline.csv: the first screen holds linux-zen1's "
                  "AAD-1 and mac-m4max's AAD-1: its rows are all of one "
                  "machine"))
      << render_docs(in).error();
}

TEST(Docs, RefusesAHeadlineRowWithoutReaderWordsOrWithAnIdInThem) {
  DocsInputs in = inputs();
  in.spec = swapped(in.spec, "times one pricing,plain words,", "times one pricing,,");
  EXPECT_TRUE(has(render_docs(in).error(), "a headline row needs its reader text"));
  in = inputs();
  in.spec = swapped(in.spec, "times one pricing,plain words,", "times one pricing,AAD-1 barrier,");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "the reader text names AAD-1; the first screen keeps "
                  "ids off its rows"))
      << render_docs(in).error();
  in = inputs();
  in.spec = swapped(in.spec, "plain words,Savine,1", "plain words,Hogan,1");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "the bar source `Hogan` is not in the \"Source:\" line "
                  "under AAD-1's heading"))
      << render_docs(in).error();
  in = inputs();
  in.spec = swapped(in.spec, "plain words,Savine,1", "plain words,Savine,");
  EXPECT_TRUE(has(render_docs(in).error(), "no row is on the README's first screen"));
}

// "The same" names the row above: it must be the same measurement on another host.
TEST(Docs, RefusesTheSameUnlessTheRowAboveIsItOnAnotherHost) {
  DocsInputs in = inputs();
  in.spec = swapped(in.spec, "times the hand adjoint,plain words,",
                    "times the hand adjoint,The "
                    "same ratio,");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "AAD-5 on linux-zen1: \"The same ratio\" begins \"The "
                  "same\", and the row above is not the same measurement "
                  "on another host"))
      << render_docs(in).error();
  // The same measurement on the same host is not "the same" of another machine.
  in = inputs();
  in.spec = swapped(in.spec, "multiple,AAD-5,",
                    "multiple,AAD-1,linux-zen1,w,tape/price,3.0,below 3.0,below,1,,times one "
                    "pricing,The same on this host,,\nmultiple,AAD-5,");
  EXPECT_TRUE(has(render_docs(in).error(),
                  "AAD-1 on linux-zen1: \"The same on this host\" begins \"The same\", and the "
                  "row above is not the same measurement on another host"))
      << render_docs(in).error();
  in = inputs();
  in.files.push_back(
      {.host_dir = "mac-m4max", .name = "m.txt", .text = results_text("mac-m4max", section())});
  in.spec = swapped(in.spec, "multiple,AAD-5,",
                    "multiple,AAD-1,mac-m4max,w,tape/price,3.0,below "
                    "3.0,below,1,,times one pricing,The same on the "
                    "other host,,\nmultiple,AAD-5,");
  in.verdicts += "AAD-1,mac-m4max,,met,files,results/mac-m4max/m.txt,w tape/price,,,\n";
  in.benchmarks = swapped(in.benchmarks, "multiple below 3.0\n",
                          "multiple below 3.0\n- Measured "
                          "on `mac-m4max`: met.\n");
  quote(in, "AAD-1,mac-m4max,", "met");
  const auto docs = render_docs(in);
  EXPECT_TRUE(docs.has_value()) << docs.error();
}

// No id but in brackets after its words, no clock reading and no bare hash on the first screen.
TEST(Docs, TheFirstScreenHasNoClockReadingNoHashAndNoBareId) {
  EXPECT_TRUE(check_first_screen("| plain words (AAD-1) | [2](results/a-20261117T070836Z.txt) |")
                  .has_value());
  EXPECT_EQ(check_first_screen("AAD-1 is met").error(),
            "README.md's first screen names AAD-1 with no gloss before it; an id goes in brackets "
            "after its words");
  EXPECT_EQ(check_first_screen("run at 07:08").error(),
            "README.md's first screen holds the clock reading 07:08");
  EXPECT_EQ(check_first_screen("at 20261117T070836Z").error(),
            "README.md's first screen holds the clock reading 20261117T070836Z");
  EXPECT_EQ(check_first_screen("at commit 8bb2116").error(),
            "README.md's first screen holds the bare hash 8bb2116");
}

TEST(Verdicts, RefusesWhatIsNotAStatedFile) {
  EXPECT_TRUE(parse_stated("").has_value());
  const auto rows = parse_stated("target,host,condition,stated\nA-1,linux-zen1,c d,x, y ... z\n");
  ASSERT_TRUE(rows.has_value()) << rows.error();
  ASSERT_EQ(rows->size(), 1U);
  EXPECT_EQ((*rows)[0].condition, "c d");
  EXPECT_EQ((*rows)[0].quotes, (std::vector<std::string>{"x, y", "z"}));
  for (const std::string_view bad :
       {"target,host,stated\n", "target,host,condition,stated\nA-1,linux-zen1,c\n",
        "target,host,condition,stated\nA-1,nowhere,,x\n",
        "target,host,condition,stated\nA-1,linux-zen1,,\n",
        "target,host,condition,stated\nA-1,linux-zen1,,x ...  ... y\n",
        "target,host,condition,stated\nA-1,linux-zen1,,x\nA-1,linux-zen1,,y\n"}) {
    EXPECT_FALSE(parse_stated(bad).has_value()) << bad;
  }
}

TEST(Verdicts, TheCountsNameEveryTargetAndTheTableEveryRow) {
  const auto docs = render_docs(judged_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& h = docs->results_md;
  EXPECT_TRUE(has(h, "a target with a missed row is never counted as met. A row is not counted,"))
      << h;
  EXPECT_TRUE(has(h,
                  "- `linux-zen1`, from the files of commit `0123456`: 4 targets judged. Met, 1: "
                  "[MEM-4](BENCHMARKS.md#mem-4-per-path-tape-below-50-mb-in-the-worst-case). "
                  "Missed, 2: [AAD-5](BENCHMARKS.md#aad-5-within-125-times-a-hand-written-adjoint) "
                  "and [MC-1](BENCHMARKS.md#mc-1-asian-1044-million-pathss-single-thread). Met in "
                  "part, 1: [AAD-1](BENCHMARKS.md#aad-1-barrier-multiple-below-30). Not counted, "
                  "0. Measured with no verdict stated: [AAD-8](BENCHMARKS.md#aad-8-second-order)."
                  "\n"))
      << h;
  EXPECT_TRUE(has(h,
                  "- By tests whose \"Measured\" line names no host: 1 target judged. Met, 0. "
                  "Missed, 1: [RNG-3](BENCHMARKS.md#rng-3-accuracy). Met in part, 0. Not counted, "
                  "0.\n"))
      << h;
  // The README keeps one line of counts, which links the page.
  EXPECT_TRUE(has(docs->headline,
                  "Every target, by machine: Zen 1, 4 judged: 1 met, 2 missed, 1 met in part, "
                  "0 waiting; by tests that name no machine, 1 judged: 0 met, 1 missed, 0 met "
                  "in part, 0 waiting. [Every verdict, with its file](RESULTS.md#verdicts).\n"))
      << docs->headline;
  const std::string& r = docs->results_md;
  EXPECT_TRUE(has(r, "\n## Verdicts\n\n")) << r;
  EXPECT_TRUE(
      has(r,
          "| [AAD-1](BENCHMARKS.md#aad-1-barrier-multiple-below-30) | linux-zen1 | scalar | "
          "met | - | `w tape/price` | [a.txt](results/linux-zen1/a.txt) | not recorded for a.txt "
          "| a note, with a comma |\n"))
      << r;
  EXPECT_TRUE(has(r,
                  "| [RNG-3](BENCHMARKS.md#rng-3-accuracy) | any | - | missed | - | - | the test "
                  "`MathInverseNormal.ProductionMatchesTheTable` "
                  "| - | the test |\n"))
      << r;
  EXPECT_TRUE(has(r, "| linux-zen1 | - | none stated | - |")) << r;
}

TEST(Verdicts, RefusesAStatedVerdictLeftOut) {
  DocsInputs in = judged_inputs();
  in.verdicts.erase(in.verdicts.find("AAD-1,linux-zen1,lanes"));
  in.verdicts +=
      "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,,,,\n"
      "RNG-3,any,,missed,test,MathInverseNormal.ProductionMatchesTheTable,,,,the test\n";
  const auto missed = render_docs(in);
  ASSERT_FALSE(missed.has_value());
  EXPECT_TRUE(has(missed.error(),
                  "AAD-1 on linux-zen1 is stated missed, and results/verdicts.csv "
                  "has no missed row for it"))
      << missed.error();

  in = judged_inputs();
  in.verdicts.erase(in.verdicts.find("RNG-3,any"));
  const auto any = render_docs(in);
  ASSERT_FALSE(any.has_value());
  EXPECT_TRUE(has(any.error(), "RNG-3 on any is stated missed")) << any.error();

  in = judged_inputs();
  state(in.benchmarks, "MEM-4", "on `mac-m4max`: met.");
  const auto host = render_docs(in);
  ASSERT_FALSE(host.has_value());
  EXPECT_TRUE(has(host.error(), "MEM-4 on mac-m4max is stated met")) << host.error();

  in = judged_inputs();
  in.verdicts.erase(in.verdicts.find("AAD-8,"),
                    in.verdicts.find("RNG-3,") - in.verdicts.find("AAD-8,"));
  const auto none = render_docs(in);
  ASSERT_FALSE(none.has_value());
  EXPECT_TRUE(has(none.error(), "AAD-8 on linux-zen1 is measured with no verdict")) << none.error();
}

TEST(Verdicts, RefusesARowNoLineStates) {
  DocsInputs in = judged_inputs();
  in.verdicts += "AAD-1,linux-zen1,other,none,files,results/linux-zen1/a.txt,,,,\n";
  const auto invented = render_docs(in);
  ASSERT_FALSE(invented.has_value());
  EXPECT_TRUE(has(invented.error(), "AAD-1 on linux-zen1 is none, which no \"Measured\" line"))
      << invented.error();

  in = judged_inputs();
  in.verdicts += "AAD-5,linux-zen1,skip,met,files,results/linux-zen1/a.txt,,,,\n";
  in.verdicts.replace(in.verdicts.find("AAD-5,linux-zen1,,"), 18, "AAD-5,linux-zen1,tape,");
  const auto met = render_docs(in);
  ASSERT_FALSE(met.has_value());
  EXPECT_TRUE(has(met.error(), "AAD-5 on linux-zen1 is met, which no \"Measured\" line"))
      << met.error();

  in = judged_inputs();
  in.verdicts += "MEM-4,mac-m4max,,met,test,Other.Test,,,,\n";
  const auto host = render_docs(in);
  ASSERT_FALSE(host.has_value());
  EXPECT_TRUE(has(host.error(), "MEM-4 on mac-m4max has no \"Measured\" line")) << host.error();
}

TEST(Verdicts, AHeadlineRowIsNamedOnceAndAgrees) {
  DocsInputs in = judged_inputs();
  in.verdicts.replace(in.verdicts.find("MEM-4,linux-zen1,,met,"), 22, "MEM-4,linux-zen1,a,missed,");
  in.verdicts += "MEM-4,linux-zen1,b,met,files,results/linux-zen1/a.txt,,,,\n";
  state(in.benchmarks, "MEM-4", "on `linux-zen1`: missed.");
  const auto disagrees = render_docs(in);
  ASSERT_FALSE(disagrees.has_value());
  EXPECT_TRUE(has(disagrees.error(),
                  "headline MEM-4 on linux-zen1 (tape_allocated_bytes) computes "
                  "met, and results/verdicts.csv says missed"))
      << disagrees.error();

  in = judged_inputs();
  in.verdicts.replace(in.verdicts.find(",w price,"), 9, ",,");
  const auto unnamed = render_docs(in);
  ASSERT_FALSE(unnamed.has_value());
  EXPECT_TRUE(has(unnamed.error(), "headline MC-1 on linux-zen1 (w price) is named by 0 rows"))
      << unnamed.error();

  in = judged_inputs();
  in.verdicts.replace(in.verdicts.find(",w price,"), 9, ",w paths,");
  const auto unknown = render_docs(in);
  ASSERT_FALSE(unknown.has_value());
  EXPECT_TRUE(has(unknown.error(),
                  "names headline row w paths, which results/headline.csv does "
                  "not have") ||
              has(unknown.error(), "is named by 0 rows"))
      << unknown.error();
}

TEST(Verdicts, RefusesACitedFileThatIsNotInItsHostsResults) {
  DocsInputs in = judged_inputs();
  in.verdicts += "MEM-4,linux-zen1,other,met,files,results/linux-zen1/zz.txt,,,,\n";
  in.verdicts.replace(in.verdicts.find("MEM-4,linux-zen1,,"), 18, "MEM-4,linux-zen1,one,");
  const auto absent = render_docs(in);
  ASSERT_FALSE(absent.has_value());
  EXPECT_TRUE(has(absent.error(),
                  "results/linux-zen1/zz.txt is not a results file in "
                  "results/linux-zen1/"))
      << absent.error();

  in = judged_inputs();
  in.files.push_back(
      {.host_dir = "mac-m4max", .name = "m.txt", .text = results_text("mac-m4max", section())});
  in.verdicts += "AAD-8,mac-m4max,,none,files,results/mac-m4max/m.txt,,,,\n";
  in.verdicts.replace(in.verdicts.find("AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt"), 53,
                      "AAD-8,linux-zen1,,none,files,results/mac-m4max/m.txt");
  const auto other_host = render_docs(in);
  ASSERT_FALSE(other_host.has_value());
  EXPECT_TRUE(has(other_host.error(), "results/mac-m4max/m.txt is not results/linux-zen1/"))
      << other_host.error();

  // A file of the host's replaced/ folder: no verdict reads it.
  in = judged_inputs();
  in.replaced.push_back(
      {.host_dir = "linux-zen1", .name = "r.txt", .text = results_text("linux-zen1", section())});
  in.verdicts.replace(in.verdicts.find("AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt"), 53,
                      "AAD-8,linux-zen1,,none,files,results/linux-zen1/replaced/r.txt");
  const auto replaced = render_docs(in);
  ASSERT_FALSE(replaced.has_value());
  EXPECT_TRUE(has(replaced.error(), "results/linux-zen1/replaced/r.txt is not results/linux-zen1/"))
      << replaced.error();
}

TEST(Verdicts, RefusesWhatIsNotAVerdictsFile) {
  const std::string header = std::string(kVerdictsHeader) + "\n";
  const std::string row = "AAD-1,linux-zen1,,met,files,results/linux-zen1/a.txt,,,,";
  EXPECT_TRUE(parse_verdicts(header + row + "\n").has_value());
  EXPECT_EQ(parse_verdicts(header + row + "a, b, c\n")->front().note, "a, b, c");
  for (const std::string_view bad : {
           "AAD-1,linux-zen1,,met,files,results/linux-zen1/a.txt,,",       // no run fields
           "aad-1,linux-zen1,,met,files,results/linux-zen1/a.txt,,,,",     // not an id
           "AAD-1,linux,,met,files,results/linux-zen1/a.txt,,,,",          // not a host
           "AAD-1,linux-zen1,,good,files,results/linux-zen1/a.txt,,,,",    // not a verdict
           "AAD-1,linux-zen1,,met,file,results/linux-zen1/a.txt,,,,",      // not a basis
           "AAD-1,linux-zen1,,met,files,,,,,",                             // files with none
           "AAD-1,linux-zen1,,met,test,results/linux-zen1/a.txt,,,,",      // a test with files
           "AAD-1,any,,met,files,results/any/a.txt,,,,",                   // any host on files
           "AAD-1,linux-zen1,,met,files,results/linux-zen1/../a.txt,,,,",  // a path out
           "AAD-1,linux-zen1,,met,files,results/linux-zen1/a.txt,a b c,,,",
           "AAD-1,linux-zen1,,met,files,results/linux-zen1/a.txt,,,,a | b",
       }) {
    EXPECT_FALSE(parse_verdicts(header + std::string(bad) + "\n").has_value()) << bad;
  }
  EXPECT_FALSE(parse_verdicts("target,host\n" + row + "\n").has_value());
  EXPECT_FALSE(parse_verdicts(header).has_value());
  const std::string two = "AAD-1,linux-zen1,lanes,met,files,results/linux-zen1/a.txt,,,,\n";
  EXPECT_TRUE(
      parse_verdicts(header + two + "AAD-1,linux-zen1,scalar,met,test,A.B,,,,\n").has_value());
  EXPECT_TRUE(
      parse_verdicts(header + two + "AAD-1,mac-m4max,lanes,met,test,A.B,,,,\n").has_value());
  const auto same = parse_verdicts(header + two + two);
  ASSERT_FALSE(same.has_value());
  EXPECT_TRUE(has(same.error(), "two rows of one condition")) << same.error();
  EXPECT_FALSE(parse_verdicts(header + two + row + "\n").has_value());  // empty beside another
  EXPECT_FALSE(parse_verdicts(header + row + "\n" + two).has_value());  // and in the other order
}

// inputs() with a split verdict (AAD-8 on lanes: the withdrawn run met, the rerun missed) and a
// marked one (RNG-4), each with its "Measured" line.
DocsInputs uncounted_inputs() {
  DocsInputs in = judged_inputs();
  in.benchmarks += "\n### RNG-4: per kernel\n";
  state(in.benchmarks, "AAD-8",
        "on `linux-zen1`, lanes: 1.9 in the withdrawn run, met; 2.2 in its rerun, missed; not "
        "counted.");
  state(in.benchmarks, "RNG-4", "on `linux-zen1`: 3.1 ns, missed, marked; not counted.");
  in.verdicts.replace(in.verdicts.find("AAD-8,linux-zen1,,none,"), 23,
                      "AAD-8,linux-zen1,reported,none,");
  in.verdicts +=
      "AAD-8,linux-zen1,lanes,split,files,results/linux-zen1/a.txt,,met 1.9,missed 2.2,a rerun\n"
      "RNG-4,linux-zen1,,marked,files,results/linux-zen1/a.txt,,,missed 3.1 ns,twice\n";
  return in;
}

// The counts repeat, in brackets, a row's withdrawn and rerun figures and the condition of a row
// with no verdict. Copied from results/verdicts.csv there too, they count with their kinds, held by
// no check, and not as counts.
TEST(Docs, TheInventoryCountsWhatTheVerdictCountsRepeatWithItsKind) {
  DocsInputs in = uncounted_inputs();
  in.verdicts.replace(in.verdicts.find("AAD-8,linux-zen1,reported,none,"), 31,
                      "AAD-8,linux-zen1,reported 2 ways,none,");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "[AAD-8](BENCHMARKS.md#aad-8-second-order) (reported 2 ways)"))
      << docs->results_md;
  EXPECT_TRUE(
      has(docs->results_md, "(lanes: the withdrawn run met at 1.9, the rerun missed at 2.2)"))
      << docs->results_md;
  std::map<std::string, std::size_t, std::less<>> by_kind;
  std::size_t all = 0;
  for (const InventoryRow& row : docs->inventory) {
    by_kind[row.kind] = row.numbers;
    all += row.numbers;
  }
  EXPECT_EQ(all, count_numbers(docs->headline) + count_numbers(docs->fault_count) +
                     count_numbers(docs->results_md));
  // 1.9, 2.2 and 3.1, each in the verdicts table and in the counts.
  EXPECT_EQ(by_kind["withdrawn and rerun figures"], 6U);
  // The 2 of "reported 2 ways", in the table and in the counts.
  EXPECT_EQ(by_kind["other rows' conditions"], 2U);
}

TEST(Verdicts, ARowNotCountedGivesBothRunsAndCountsNeither) {
  const auto docs = render_docs(uncounted_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& h = docs->results_md;
  EXPECT_TRUE(has(h, "such a row is listed as not counted and names no headline row. ")) << h;
  EXPECT_TRUE(
      has(h,
          "- `linux-zen1`, from the files of commit `0123456`: 4 targets judged. Met, 1: "
          "[MEM-4](BENCHMARKS.md#mem-4-per-path-tape-below-50-mb-in-the-worst-case). "
          "Missed, 2: [AAD-5](BENCHMARKS.md#aad-5-within-125-times-a-hand-written-adjoint) "
          "and [MC-1](BENCHMARKS.md#mc-1-asian-1044-million-pathss-single-thread). Met in "
          "part, 1: [AAD-1](BENCHMARKS.md#aad-1-barrier-multiple-below-30). Not counted, 2: "
          "[AAD-8](BENCHMARKS.md#aad-8-second-order) (lanes: the withdrawn run met at 1.9, "
          "the rerun missed at 2.2) and [RNG-4](BENCHMARKS.md#rng-4-per-kernel) (marked, "
          "failed the rule on every run, its last run missed at 3.1 ns). Measured with no "
          "verdict stated: [AAD-8](BENCHMARKS.md#aad-8-second-order) (reported).\n"))
      << h;
  const std::string& r = docs->results_md;
  EXPECT_TRUE(has(r,
                  "| [AAD-8](BENCHMARKS.md#aad-8-second-order) | linux-zen1 | lanes | not counted: "
                  "the runs differ | withdrawn run met at 1.9; rerun missed at 2.2 | - | "
                  "[a.txt](results/linux-zen1/a.txt) | not recorded for a.txt | a rerun |\n"))
      << r;
  EXPECT_TRUE(
      has(r,
          "| [RNG-4](BENCHMARKS.md#rng-4-per-kernel) | linux-zen1 | - | not counted: marked "
          "| last run missed at 3.1 ns | - | [a.txt](results/linux-zen1/a.txt) | "
          "not recorded for a.txt | twice |\n"))
      << r;
}

TEST(Verdicts, RefusesANotCountedVerdictLeftOutInventedOrHalfGiven) {
  DocsInputs in = uncounted_inputs();
  in.verdicts.erase(in.verdicts.find("RNG-4,"));
  const auto left_out = render_docs(in);
  ASSERT_FALSE(left_out.has_value());
  EXPECT_TRUE(has(left_out.error(),
                  "RNG-4 on linux-zen1 is stated not counted, and "
                  "results/verdicts.csv has no split or marked row for it"))
      << left_out.error();

  in = uncounted_inputs();
  const std::size_t split_line = in.benchmarks.find("- Measured on `linux-zen1`, lanes");
  in.benchmarks.erase(split_line, in.benchmarks.find('\n', split_line) + 1 - split_line);
  const auto invented = render_docs(in);
  ASSERT_FALSE(invented.has_value());
  EXPECT_TRUE(has(invented.error(), "AAD-8 on linux-zen1 is split, which no \"Measured\" line"))
      << invented.error();

  const std::string header = std::string(kVerdictsHeader) + "\n";
  const std::string head = "AAD-1,linux-zen1,,";
  const std::string files = ",files,results/linux-zen1/a.txt,";
  EXPECT_TRUE(parse_verdicts(header + head + "met" + files + ",met 1.9,met 2.0,\n").has_value());
  EXPECT_TRUE(
      parse_verdicts(header + head + "split" + files + ",met 1.9,missed 2.2,\n").has_value());
  EXPECT_TRUE(
      parse_verdicts(header + head + "marked" + files + ",met 1.9,missed 2.2,\n").has_value());
  EXPECT_TRUE(parse_verdicts(header + head + "marked" + files + ",,missed 2.2,\n").has_value());
  for (const std::string_view bad : {
           "split,,met 1.9,met 2.0,",           // a split whose runs agree
           "split,,,missed 2.2,",               // a split with one run
           "met,,met 1.9,missed 2.2,",          // runs that differ, counted
           "met,,missed 1.9,met 2.2,",          // the withdrawn run missed, counted met
           "missed,,met 1.9,met 2.2,",          // runs that are not the verdict
           "met,,met 1.9,,",                    // one run on a counted row
           "none,,met 1.9,met 2.0,",            // runs on a none row
           "marked,,met 1.9,,",                 // marked with no figure it publishes
           "split,w tape,met 1.9,missed 2.2,",  // a headline line for a verdict not counted
           "split,,fine 1.9,missed 2.2,",       // not an outcome
           "split,,met,missed 2.2,",            // no figure
       }) {
    std::string text = header;
    text += head;
    text += bad.substr(0, bad.find(','));
    text += files;
    text += bad.substr(bad.find(',') + 1);
    text += '\n';
    EXPECT_FALSE(parse_verdicts(text).has_value()) << text;
  }
}

// judged_inputs() with RNG-4 waiting for a run on linux-zen1: its "Waiting" line and its row.
DocsInputs waiting_inputs() {
  DocsInputs in = judged_inputs();
  in.benchmarks += "\n### RNG-4: per kernel\n";
  const std::size_t heading = in.benchmarks.find("### RNG-4:");
  in.benchmarks.insert(in.benchmarks.find('\n', heading) + 1,
                       "- Waiting on `linux-zen1`: its run was withdrawn, missed nothing yet.\n");
  in.verdicts += "RNG-4,linux-zen1,cycles,waiting,pending,,,,,runs again\n";
  return in;
}

TEST(Verdicts, AWaitingRowIsListedAfterTheCountsAndCountsNeither) {
  const auto docs = render_docs(waiting_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& h = docs->results_md;
  EXPECT_TRUE(has(h,
                  "has a waiting row there, neither judged nor counted, listed after the "
                  "counts with what waits.\n\n"))
      << h;
  EXPECT_TRUE(has(h,
                  "- `linux-zen1`, from the files of commit `0123456`: 4 targets judged. Met, 1: "
                  "[MEM-4](BENCHMARKS.md#mem-4-per-path-tape-below-50-mb-in-the-worst-case). "
                  "Missed, 2: [AAD-5](BENCHMARKS.md#aad-5-within-125-times-a-hand-written-adjoint) "
                  "and [MC-1](BENCHMARKS.md#mc-1-asian-1044-million-pathss-single-thread). Met in "
                  "part, 1: [AAD-1](BENCHMARKS.md#aad-1-barrier-multiple-below-30). Not counted, "
                  "0. Measured with no verdict stated: [AAD-8](BENCHMARKS.md#aad-8-second-order). "
                  "Waiting for a run, neither judged nor counted: "
                  "[RNG-4](BENCHMARKS.md#rng-4-per-kernel) (cycles).\n"))
      << h;
  EXPECT_TRUE(has(docs->results_md,
                  "| [RNG-4](BENCHMARKS.md#rng-4-per-kernel) | linux-zen1 | cycles | waiting for a "
                  "run | - | - | none yet | - | runs again |\n"))
      << docs->results_md;
}

TEST(Verdicts, RefusesAWaitingRowLeftOutInventedOrWithAFigure) {
  DocsInputs in = waiting_inputs();
  in.verdicts.erase(in.verdicts.find("RNG-4,"));
  const auto left_out = render_docs(in);
  ASSERT_FALSE(left_out.has_value());
  EXPECT_TRUE(has(left_out.error(),
                  "RNG-4 on linux-zen1 is stated waiting, and results/verdicts.csv has no "
                  "waiting row for it"))
      << left_out.error();

  in = waiting_inputs();
  const std::size_t line = in.benchmarks.find("- Waiting on");
  in.benchmarks.replace(line, std::string_view("- Waiting").size(), "- Measured");
  const auto measured = render_docs(in);
  ASSERT_FALSE(measured.has_value());
  EXPECT_TRUE(has(measured.error(), "RNG-4 on linux-zen1 is stated missed") ||
              has(measured.error(), "RNG-4 on linux-zen1 is waiting, which no \"Measured\" line"))
      << measured.error();

  in = waiting_inputs();
  in.benchmarks.erase(line, in.benchmarks.find('\n', line) + 1 - line);
  const auto invented = render_docs(in);
  ASSERT_FALSE(invented.has_value());
  EXPECT_TRUE(has(invented.error(), "RNG-4 on linux-zen1 has no \"Measured\" line"))
      << invented.error();

  const std::string header = std::string(kVerdictsHeader) + "\n";
  EXPECT_TRUE(parse_verdicts(header + "RNG-4,mac-m4max,cycles,waiting,pending,,,,,\n").has_value());
  for (const std::string_view bad : {
           "RNG-4,mac-m4max,,waiting,files,results/mac-m4max/a.txt,,,,",    // a waiting file
           "RNG-4,mac-m4max,,waiting,pending,results/mac-m4max/a.txt,,,,",  // pending with files
           "RNG-4,mac-m4max,,waiting,test,,,,,",                            // not pending
           "RNG-4,mac-m4max,,met,pending,,,,,",                             // pending, counted
           "RNG-4,mac-m4max,,waiting,pending,,,met 1.9,,",                  // a run that waits
           "RNG-4,mac-m4max,,waiting,pending,,,,missed 2.2,",               // and its rerun
           "RNG-4,mac-m4max,,waiting,pending,,w tape,,,",                   // a headline row
           "RNG-4,any,,waiting,pending,,,,,",                               // on any host
       }) {
    EXPECT_FALSE(parse_verdicts(header + std::string(bad) + "\n").has_value()) << bad;
  }
}

// A file's AAD table names among its targets one that waits on the host for a run: the table is
// still shown for the targets that cite the file, and says that no figure of the waiting one is
// published from it.
TEST(Verdicts, ATableAWaitingTargetNamesPublishesNoFigureOfIt) {
  DocsInputs in = waiting_inputs();
  in.files.front().text = results_text("linux-zen1", section("AAD-1, AAD-5, MC-1, RNG-4 (cycles)"));
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "##### w (AAD-1, AAD-5, MC-1, RNG-4 (cycles))\n\nNo figure of RNG-4 is published "
                  "from this table: RNG-4 waits for a run on `linux-zen1` (cycles; see "
                  "[Verdicts](#verdicts)). The table stands for AAD-1, AAD-5, MC-1, MEM-4 and "
                  "AAD-8, whose verdict rows cite its file.\n\n"))
      << docs->results_md;
  // Without the waiting row the table carries no such line.
  const auto plain = render_docs(judged_inputs());
  ASSERT_TRUE(plain.has_value()) << plain.error();
  EXPECT_FALSE(has(plain->results_md, "is published from this table")) << plain->results_md;
}

// A row of the host that states no verdict cites the file of an AAD workload whose heading names
// its target: the row's note, word for word, stands under the heading, and its numbers are counted
// with the notes, held by no check, wherever it is shown.
TEST(Verdicts, ATableARowWithNoVerdictCitesCarriesTheRowsNote) {
  const std::string note = "read beside 2.5 with care, 7 of 8 checks";
  const std::string row = "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,,,,";
  DocsInputs in = judged_inputs();
  in.files.front().text = results_text("linux-zen1", section("AAD-1, AAD-5, MC-1, AAD-8"));
  in.verdicts = swapped(in.verdicts, row + "\n", row + note + "\n");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "##### w (AAD-1, AAD-5, MC-1, AAD-8)\n\nThe note of AAD-8's verdict row on "
                  "`linux-zen1` ([Verdicts](#verdicts)): read beside 2.5 with care, 7 of 8 "
                  "checks.\n\nd. Differences"))
      << docs->results_md;
  std::map<std::string, std::size_t, std::less<>> by_kind;
  std::size_t all = 0;
  for (const InventoryRow& kind : docs->inventory) {
    by_kind[kind.kind] = kind.numbers;
    all += kind.numbers;
  }
  EXPECT_EQ(all, count_numbers(docs->headline) + count_numbers(docs->fault_count) +
                     count_numbers(docs->results_md));
  // In the verdicts table and under the heading.
  EXPECT_EQ(by_kind["verdict rows' notes"], 2 * count_numbers(note));

  // Under a heading that does not name the target, or from a row that cites no file of the
  // workload, or with no note, nothing is said.
  DocsInputs other = in;
  other.files.front().text = results_text("linux-zen1", section());
  DocsInputs elsewhere = in;
  elsewhere.verdicts =
      swapped(in.verdicts, row + note, "AAD-8,linux-zen1,,none,test,Other.Test,,,," + note);
  DocsInputs bare = judged_inputs();
  bare.files.front().text = in.files.front().text;
  for (const DocsInputs& without : {other, elsewhere, bare}) {
    const auto plain = render_docs(without);
    ASSERT_TRUE(plain.has_value()) << plain.error();
    EXPECT_FALSE(has(plain->results_md, "##### w (AAD-1, AAD-5, MC-1, AAD-8)\n\nThe note of"))
        << plain->results_md;
    EXPECT_FALSE(has(plain->results_md, "##### w (AAD-1, AAD-5, MC-1)\n\nThe note of"))
        << plain->results_md;
  }
}

// --- results/run_conditions.csv ---

constexpr std::string_view kQuietRun =
    "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,the quiet run,two other long-running "
    "processes of mine on the machine were suspended, and a daemon was held stopped\n";

// judged_inputs() with the run of its one results file, a.txt, started 03:04:06Z.
DocsInputs conditioned_inputs(std::string_view rows = kQuietRun) {
  DocsInputs in = judged_inputs();
  in.run_conditions = "# a comment\nhost,from,to,files,run,conditions\n" + std::string(rows);
  return in;
}

TEST(RunConditions, EachFileVerdictAndHeadlineRowCarriesItsRunsConditions) {
  const auto docs = render_docs(conditioned_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& r = docs->results_md;
  EXPECT_TRUE(
      has(r,
          "### Runs\n\n| run | files | first started (UTC) | last started (UTC) | "
          "conditions |\n|---|---|---|---|---|\n| the quiet run | 1 | 2026-01-02T03:04:06Z "
          "| 2026-01-02T03:04:06Z | two other long-running processes of mine on the machine "
          "were suspended, and a daemon was held stopped |\n"))
      << r;
  EXPECT_TRUE(has(r, "| file | claim | commit | started (UTC) | run | OS | CPU | pinning |")) << r;
  EXPECT_TRUE(has(r, "| 2026-01-02T03:04:06Z | the quiet run | Linux, synthetic |")) << r;
  EXPECT_TRUE(has(r,
                  "| `w tape/price` | [a.txt](results/linux-zen1/a.txt) | the quiet run: two other "
                  "long-running processes of mine on the machine were suspended, and a daemon was "
                  "held stopped | a note, with a comma |\n"))
      << r;
  EXPECT_TRUE(has(r, "| the test `MathInverseNormal.ProductionMatchesTheTable` | - | the test |\n"))
      << r;  // a test has no run
  EXPECT_FALSE(has(docs->headline, "run_conditions.csv")) << docs->headline;
  for (const std::string& page : {r}) {
    EXPECT_TRUE(has(page,
                    " Each row's run and its conditions, from "
                    "[`results/run_conditions.csv`](results/run_conditions.csv): the quiet run on "
                    "`linux-zen1` (two other long-running processes of mine on the machine were "
                    "suspended, and a daemon was held stopped) for AAD-1, AAD-5, MC-1 and MEM-4. "
                    "Each row's commit"))
        << page;
  }
}

TEST(RunConditions, AFileInNoRowSaysItsConditionsAreNotRecorded) {
  const auto docs = render_docs(conditioned_inputs(""));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  " No row of [`results/run_conditions.csv`](results/run_conditions.csv) covers "
                  "the runs of AAD-1, AAD-5, MC-1 and MEM-4: what ran beside each is only what its "
                  "file's header records. Each row's commit"))
      << docs->results_md;
  const std::string& r = docs->results_md;
  EXPECT_TRUE(has(r, "| 2026-01-02T03:04:06Z | - | Linux, synthetic |")) << r;
  EXPECT_TRUE(has(r, "| [a.txt](results/linux-zen1/a.txt) | not recorded for a.txt | a note,"))
      << r;
  EXPECT_TRUE(has(r, "No row of `results/run_conditions.csv` covers a file of this host")) << r;
}

TEST(RunConditions, RefusesARowWhoseSpanDoesNotHoldItsFiles) {
  const auto empty = render_docs(conditioned_inputs(
      "linux-zen1,2026-01-02T03:05:00Z,2026-01-02T04:00:00Z,1,the late run,quiet\n"));
  ASSERT_FALSE(empty.has_value());
  EXPECT_TRUE(has(empty.error(),
                  "results/run_conditions.csv: the late run on linux-zen1 gives 1 file, and 0 "
                  "results files of linux-zen1 started in its span"))
      << empty.error();
  // A row's end moved before its last file: the count no longer holds.
  DocsInputs in = conditioned_inputs(
      "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T03:04:07Z,2,the quiet run,quiet\n");
  in.files.push_back({.host_dir = "linux-zen1",
                      .name = "b.txt",
                      .text = results_text("linux-zen1", section(), "2026-01-02T03:04:08Z")});
  const auto short_end = render_docs(in);
  ASSERT_FALSE(short_end.has_value());
  EXPECT_TRUE(has(short_end.error(),
                  "the quiet run on linux-zen1 gives 2 files, and 1 results file of linux-zen1 "
                  "started in its span"))
      << short_end.error();
  in.run_conditions.replace(in.run_conditions.find("03:04:07Z"), 9, "04:00:00Z");
  recite(in, "a.txt", "b.txt");
  EXPECT_TRUE(render_docs(in).has_value());
}

TEST(RunConditions, RefusesWhatIsNotARunConditionsFile) {
  const std::string ok = "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,a,b\n";
  ASSERT_TRUE(render_docs(conditioned_inputs(ok)).has_value());
  for (const std::string_view bad : {
           "linux,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,a,b",         // not a host
           "any,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,a,b",           // not a host either
           "linux-zen1,2026-01-02 03:00:00,2026-01-02T04:00:00Z,1,a,b",     // not UTC
           "linux-zen1,2026-01-02T04:00:00Z,2026-01-02T03:00:00Z,1,a,b",    // ends before it starts
           "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,one,a,b",  // not a count
           "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,,b",     // no run name
           "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,a,",     // no conditions
           "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1,a,b | c",
           "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T04:00:00Z,1",
       }) {
    const auto refused = render_docs(conditioned_inputs(std::string(bad) + "\n"));
    EXPECT_FALSE(refused.has_value()) << bad;
    if (!refused) {
      EXPECT_TRUE(has(refused.error(), "run_conditions.csv: line 3")) << refused.error();
    }
  }
  DocsInputs header = conditioned_inputs();
  header.run_conditions = "host,from,to,run\n" + ok;
  EXPECT_FALSE(render_docs(header).has_value());
  // Two rows of one host whose spans meet, and two of one name.
  const auto overlap = render_docs(
      conditioned_inputs(ok + "linux-zen1,2026-01-02T04:00:00Z,2026-01-02T05:00:00Z,1,c,d\n"));
  ASSERT_FALSE(overlap.has_value());
  EXPECT_TRUE(has(overlap.error(), "c on linux-zen1 overlaps a on linux-zen1")) << overlap.error();
  const auto named = render_docs(
      conditioned_inputs(ok + "linux-zen1,2026-01-03T00:00:00Z,2026-01-03T01:00:00Z,1,a,d\n"));
  ASSERT_FALSE(named.has_value());
  EXPECT_TRUE(has(named.error(), "a second row named a on linux-zen1")) << named.error();
  // Another host's span may meet this one's; it is held to its own host's files.
  const auto other = render_docs(
      conditioned_inputs(ok + "mac-m4max,2026-01-02T03:30:00Z,2026-01-02T05:00:00Z,1,c,d\n"));
  ASSERT_FALSE(other.has_value());  // mac-m4max has no file in its span
  EXPECT_TRUE(has(other.error(), "c on mac-m4max gives 1 file, and 0 results files of mac-m4max"))
      << other.error();
}

TEST(Verdicts, MeasuredLinesGiveTheTargetHostsVerdictsAndAnchor) {
  const std::string text =
      "## 1. Cost\n\n### AAD-1: barrier, tape: multiple below 3.0\n\n"
      "- Source: a paper that met no one.\n"
      "- Measured on `linux-zen1`: 2.18. Met; the scalar tape misses.\n"
      "- Measured on `mac-m4max` and `linux-zen1`, by a test of the parameters.\n"
      "- Measured: met, by a test.\n"
      "## 14. Code-quality bar\n\n**Benchmarks**\n"
      "- B34. One adversarial workload.\n"
      "  - Measured on `linux-zen1`: published.\n"
      "- B35. Benchmarks in CI.\n"
      "**Other**\n"
      "- Measured on `linux-zen1`: met, outside any target.\n"
      "### MC-3: threads\n"
      "- Measured on `linux-zen1`: withdrawn run met, rerun missed; Not Counted.\n"
      "- Waiting on `mac-m4max`: withdrawn; it met once, not counted.\n"
      "- Wait on `mac-m4max`: no such line.\n";
  const std::vector<MeasuredLine> lines = measured_lines(text);
  ASSERT_EQ(lines.size(), 6U);
  EXPECT_TRUE(lines[5].waiting);  // its words state no verdict
  EXPECT_FALSE(lines[5].met || lines[5].missed || lines[5].not_counted);
  EXPECT_EQ(lines[5].hosts, std::vector<std::string>{"mac-m4max"});
  EXPECT_FALSE(lines[4].waiting);
  EXPECT_TRUE(lines[4].not_counted);
  EXPECT_FALSE(lines[4].met);  // the outcomes of its runs, not verdicts
  EXPECT_FALSE(lines[4].missed);
  EXPECT_FALSE(lines[0].not_counted);
  EXPECT_EQ(lines[0].line, 6U);
  EXPECT_EQ(lines[0].target, "AAD-1");
  EXPECT_EQ(lines[0].anchor, "aad-1-barrier-tape-multiple-below-30");
  EXPECT_EQ(lines[0].hosts, std::vector<std::string>{"linux-zen1"});
  EXPECT_TRUE(lines[0].met);
  EXPECT_TRUE(lines[0].missed);
  EXPECT_EQ(lines[1].hosts, (std::vector<std::string>{"linux-zen1", "mac-m4max"}));
  EXPECT_FALSE(lines[1].met);  // "parameters" holds "met" inside a word
  EXPECT_FALSE(lines[1].missed);
  EXPECT_TRUE(lines[2].hosts.empty());
  EXPECT_TRUE(lines[2].met);
  EXPECT_EQ(lines[3].target, "B34");
  EXPECT_EQ(lines[3].anchor, "14-code-quality-bar");
  EXPECT_FALSE(lines[3].met);
}

// The "Measured" lines are read from the sections the figures' coverage reads: a line under a
// deeper heading of a target's section is the target's, with its anchor; a line beginning "#"
// that is no heading ends nothing; a line in a code fence, closed only by a run indented at most
// three spaces, is no "Measured" line.
TEST(Verdicts, MeasuredLinesFollowTheSectionsAndSkipFencedLines) {
  const std::vector<MeasuredLine> lines = measured_lines(
      "### AAD-1: barrier\n\n#### Per kernel\n\n- Measured on `linux-zen1`: 2.18, met.\n\n"
      "```\n- Measured on `mac-m4max`: 3.0, missed.\n```\n\n#2 is below.\n"
      "- Measured on `mac-m4max`: 1.5, met.\n\n### AAD-2: tape\n\n~~~~\n"
      "- Measured on `linux-zen1`: 1.0, missed.\n    ~~~~\n"
      "- Measured on `linux-zen1`: 1.1, missed.\n~~~~\n");
  ASSERT_EQ(lines.size(), 2U);
  EXPECT_EQ(lines[0].line, 5U);
  EXPECT_EQ(lines[0].target, "AAD-1");
  EXPECT_EQ(lines[0].anchor, "aad-1-barrier");
  EXPECT_EQ(lines[1].line, 12U);
  EXPECT_EQ(lines[1].target, "AAD-1");
  EXPECT_EQ(lines[1].anchor, "aad-1-barrier");
  EXPECT_EQ(lines[1].hosts, std::vector<std::string>{"mac-m4max"});
}

// "not met" states the other outcome, or none, and the word reader takes the word after "not";
// so a verdict word just after "not" or "never" is refused, and the line must say met or missed.
TEST(Verdicts, RefusesANegatedVerdictWord) {
  for (const std::string_view words :
       {"not met", "Not met", "never met", "not missed", "never missing", "not, met", "NOT MEETING",
        "not. Met", "not. 2 met", "not; - met"}) {
    DocsInputs in = judged_inputs();
    state(in.benchmarks, "MEM-4", "on `linux-zen1`: 1.05, " + std::string(words) + ".");
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << words;
    EXPECT_TRUE(has(docs.error(), "a verdict word just after \"not\" or \"never\""))
        << docs.error();
  }
  // A word that only ends in "not" negates nothing, and a negation before another word is left.
  for (const std::string_view words : {"met; knot met", "met, not by much", "met, never twice"}) {
    DocsInputs in = judged_inputs();
    state(in.benchmarks, "MEM-4", "on `linux-zen1`: 1.05, " + std::string(words) + ".");
    const auto docs = render_docs(in);
    EXPECT_TRUE(docs.has_value()) << words << ": " << docs.error();
  }
}

// A line that speaks of a target's outcome in other words than its verdict words, "unmet", "short
// of" or a fail form before the target, or that negates a verdict word earlier in its clause, is
// refused: the reader would take it as no verdict, or as the verdict it negates. The end of a
// clause or a sentence between the other words does not part them; each clause end parts a
// verdict word from a negation further back in the clause before. A fail form that speaks of a
// check, a line with no verdict word, and a met or a missed line read as before.
TEST(Verdicts, RefusesOtherWordsForATargetsOutcome) {
  for (const std::string_view words :
       {"unmet", "Unmet", "met; the stretch unmet", "short of the bar", "met, SHORT OF the stretch",
        "fails the target", "failed its target", "failing a target", "FAIL the target",
        "fail, the target", "met. The first run failed. The target is met",
        "met; short. Of the stretch", "met; short-of the stretch", "met; short 2 of the stretch",
        "fails-the-target", "fails 2 the target", "failed its-target", "failing a 2 target"}) {
    DocsInputs in = judged_inputs();
    state(in.benchmarks, "MEM-4", "on `linux-zen1`: 1.05, " + std::string(words) + ".");
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << words;
    EXPECT_TRUE(has(docs.error(), "words for a target's outcome that are no verdict word"))
        << words << ": " << docs.error();
  }
  for (const std::string_view words :
       {"not yet met", "never once met", "Not by much met", "met; not quite missing",
        "met, not by much and never met", "done: not yet met", "done. Not yet met",
        "done! Not yet met", "done? Not yet met", "done (not yet met)", "(done) not yet met",
        "done \xE2\x80\x94 not yet met"}) {
    DocsInputs in = judged_inputs();
    state(in.benchmarks, "MEM-4", "on `linux-zen1`: 1.05, " + std::string(words) + ".");
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << words;
    EXPECT_TRUE(has(docs.error(), "or after one earlier in its clause"))
        << words << ": " << docs.error();
  }
  // A negation in an earlier clause, or a fail form of a check, is left.
  for (const std::string_view words :
       {"not by much, but met", "never twice; met", "not at once (met)",
        "met. The first run failed; the slice fails the wing check",
        "met. That file fails the rule on the bump term alone", "met; some pass, two FAIL",
        "met, a short run", "met; it fails the targets' own check", "not by much: met",
        "not by much. It is met", "not by much! It is met", "not by much? It is met",
        "(not by much) met", "not by much \xE2\x80\x94 met", "met, the stretch unmetered",
        "met, shortly offered", "met; it failed the targeted run", "met; unfailing a target"}) {
    DocsInputs in = judged_inputs();
    state(in.benchmarks, "MEM-4", "on `linux-zen1`: 1.05, " + std::string(words) + ".");
    const auto docs = render_docs(in);
    EXPECT_TRUE(docs.has_value()) << words << ": " << docs.error();
  }
  const auto read = [](std::string_view words) {
    const std::vector<MeasuredLine> lines =
        measured_lines("### T-1: x\n- Measured on `linux-zen1`: " + std::string(words) + "\n");
    EXPECT_EQ(lines.size(), 1U) << words;
    return lines.empty()
               ? std::array{true, true, true, true}
               : std::array{lines[0].met, lines[0].missed, lines[0].negated, lines[0].other_words};
  };
  EXPECT_EQ(read("1.4, below the bar."), (std::array{false, false, false, false}));
  EXPECT_EQ(read("FAIL, so the registered check is missed."),
            (std::array{false, true, false, false}));
  EXPECT_EQ(read("2.18, met."), (std::array{true, false, false, false}));
  EXPECT_EQ(read("3.0, missed."), (std::array{false, true, false, false}));
  EXPECT_EQ(read("1.4, unmet."), (std::array{false, false, false, true}));
  EXPECT_EQ(read("1.4, not yet met."), (std::array{true, false, true, false}));
  // A decimal point ends a clause, "un-met" is "un" and then met, and only the line that begins
  // the item is read.
  EXPECT_EQ(read("not by 1.05 met."), (std::array{true, false, false, false}));
  EXPECT_EQ(read("1.4, un-met."), (std::array{true, false, false, false}));
  EXPECT_EQ(read("1.05, not\n  met."), (std::array{false, false, false, false}));
}

// A line that holds the text "not counted", one space between the words, in any letter case and
// inside a longer word too, is read for no verdict words; "not-counted", two spaces or a tab
// between are not that text, and such a line is read.
TEST(Verdicts, NotCountedIsTheTextWithOneSpaceInAnyCase) {
  const auto read = [](std::string_view words) {
    const std::vector<MeasuredLine> lines = measured_lines(
        "### T-1: x\n- Measured on `linux-zen1`: 1.4, unmet, " + std::string(words) + ".\n");
    EXPECT_EQ(lines.size(), 1U) << words;
    return lines.empty() ? std::pair{false, false}
                         : std::pair{lines[0].not_counted, lines[0].other_words};
  };
  for (const std::string_view words :
       {"not counted", "NoT CoUnTeD", "NOT COUNTED", "knot counted", "not countedly"}) {
    EXPECT_EQ(read(words), std::pair(true, false)) << words;
  }
  for (const std::string_view words : {"not-counted", "not  counted", "not\tcounted"}) {
    EXPECT_EQ(read(words), std::pair(false, true)) << words;
  }
}

// The pages check catches a weakened word reader only through the words the pages use today; this
// holds both readers in ctest, the layer a developer runs first (docs/NOTES.md, "The verdict
// readers and the fault runner's tests in ctest").
TEST(Verdicts, AVerdictWordIsOneOfItsFormsAndNoWordThatBeginsWithIt) {
  const auto read = [](std::string_view word) {
    const std::vector<MeasuredLine> lines = measured_lines(
        "### AAD-1: x\n- Measured on `linux-zen1`: 2.18, " + std::string(word) + ".\n");
    EXPECT_EQ(lines.size(), 1U) << word;
    return lines.empty() ? std::pair{false, false} : std::pair{lines[0].met, lines[0].missed};
  };
  for (const std::string_view word : {"met", "Met", "MET", "meets", "meeting"}) {
    EXPECT_EQ(read(word), std::pair(true, false)) << word;
  }
  for (const std::string_view word : {"missed", "Missed", "misses", "missing"}) {
    EXPECT_EQ(read(word), std::pair(false, true)) << word;
  }
  for (const std::string_view word :
       {"metal", "method", "metric", "metre", "mets", "meted", "metadata", "meet", "unmet", "miss",
        "mission", "missile", "missive", "dismissed", "missedx", "metx"}) {
    EXPECT_EQ(read(word), std::pair(false, false)) << word;
  }

  // A row's verdict is one of its six words exactly.
  const std::string header = std::string(kVerdictsHeader) + "\n";
  const auto row = [&](std::string_view verdict, std::string_view rest) {
    return header + "RNG-4,mac-m4max,," + std::string(verdict) + "," + std::string(rest) + "\n";
  };
  constexpr std::string_view kFiles = "files,results/mac-m4max/a.txt,,,,";
  EXPECT_TRUE(parse_verdicts(row("met", kFiles)).has_value());
  EXPECT_TRUE(parse_verdicts(row("missed", kFiles)).has_value());
  EXPECT_TRUE(parse_verdicts(row("none", kFiles)).has_value());
  EXPECT_TRUE(parse_verdicts(row("waiting", "pending,,,,,")).has_value());
  EXPECT_TRUE(parse_verdicts(row("split", "files,results/mac-m4max/a.txt,,met 1.9,missed 2.2,"))
                  .has_value());
  EXPECT_TRUE(
      parse_verdicts(row("marked", "files,results/mac-m4max/a.txt,,,missed 2.2,")).has_value());
  for (const std::string_view bad :
       {"met in part",    "Met",     "MET",    "mets",       "metal",   "meets",
        "missed in part", "Missed",  "miss",   "misses",     "missing", "none stated",
        "None",           "nothing", "wait",   "waited",     "Waiting", "splits",
        "Split",          "mark",    "Marked", "met missed", ""}) {
    EXPECT_FALSE(parse_verdicts(row(bad, kFiles)).has_value()) << bad;
  }
  for (const std::string_view bad : {"waiting for a run", "waitingx"}) {
    EXPECT_FALSE(parse_verdicts(row(bad, "pending,,,,,")).has_value()) << bad;
  }
}

// --- the note on the rows of a binary measured again (results/remeasure-notes.csv) ---

// A stamped file of linux-zen1 with the benchmark names given and `keys` of the three header keys
// that make a file aadp_bench_simd's.
DocsFile simd_file(std::string_view name, std::initializer_list<std::string_view> names,
                   std::size_t keys = 3, std::string_view label = "linux-zen1",
                   const std::function<void(ResultsFile&)>& more = {}) {
  ResultsFile raw = testing::raw_file();
  testing::set_field(raw, "claim", "result");
  testing::set_field(raw, "host_label", label);
  testing::set_field(raw, "os", label == "mac-m4max" ? "macOS 27.2" : "Linux, synthetic");
  testing::set_field(raw, "run_started_at", "2026-01-02T03:04:07Z");
  testing::set_field(raw, "simd_cmake_target", "baseline");
  testing::set_field(raw, "simd_target", "SSE2");
  for (std::size_t i = 0; i < keys; ++i) {
    testing::set_field(raw,
                       std::array<std::string_view, 3>{"simd_lane_widths_timed",
                                                       "simd_lane_ceiling", "simd_check"}[i],
                       "1");
  }
  raw.sections.clear();
  std::string entries;
  for (const std::string_view n : names) {
    entries +=
        std::string(entries.empty() ? "" : ", ") + R"({"run_name": ")" + std::string(n) +
        R"(/manual_time", "aggregate_name": "mean", "time_unit": "ns", "real_time": 100}, )" +
        R"({"run_name": ")" + std::string(n) +
        R"(/manual_time", "aggregate_name": "cv", "time_unit": "ns", "real_time": 0.01})";
  }
  raw.sections.push_back({.name = std::string(kBenchmarkSection),
                          .body = "{\n  \"context\": {\"date\": \"2026-01-02T03:04:06+00:00\"},\n"
                                  "  \"benchmarks\": [" +
                                  entries + "]\n}\n"});
  for (const std::string_view n : names) {
    raw.sections.push_back({.name = "histogram_" + std::string(n),
                            .body = "unit ns\nbatches 60000\ngate_ns 200.0\np50 100\np99 120\n"
                                    "max 900\n"});
  }
  if (more) {
    more(raw);
  }
  testing::StampCase test_case;
  test_case.raw = testing::text_of(raw);
  test_case.request.current_host_label = std::string(label);
  const auto stamped = test_case.run();
  EXPECT_TRUE(stamped.has_value()) << stamped.error().detail;
  return {.host_dir = std::string(label), .name = std::string(name), .text = stamped.value_or("")};
}

constexpr std::string_view kCallSummary =
    "aadp-results 1\nsummary: simd_call_verdict 2\nregistration: docs/REGISTERED-RUNS.md, 1, with "
    "its additions\n\n"
    "@section report_simd_call_kernels\ntype table\ntitle Per kernel\ntargets none\ntiming no\n"
    "uses_chain no\ncolumn c_indirect real cycles/value\n"
    "column c_scalar_inline real cycles/value\ncolumn delta real none\ncolumn spread real none\n"
    "column bound_by text none\ncolumn within text none\n"
    "row exp 44.6125 42.2849 0.05 0.009 indirect-range no\n"
    "row log 62.8 52.03 0.17 0.003 indirect-range no\n"
    "row inverse-normal 56.3 50.78 0.098 0.03 indirect-range no\n"
    "row normal-cdf 126.98 123.68 0.026 0.0233 indirect-range yes\n";

std::string record_text(std::string_view vectorised, std::string_view width,
                        std::string_view label = "linux-zen1") {
  return "aadp-results 1\nsummary: simd_vectorisation 1\n"
         "registration: docs/REGISTERED-RUNS.md, 5\ncommit: " +
         std::string(testing::kCommit) + "\nhost_label: " + std::string(label) +
         "\n\n@section report_simd_vectorisation\ntype table\ntitle Loops\ntargets none\n"
         "timing no\nuses_chain no\ncolumn vectorised text -\ncolumn width integer lanes\n"
         "row philox-scalar " +
         std::string(vectorised) + " " + std::string(width) + "\n";
}

// judged_inputs() with s.txt, a file of aadp_bench_simd at the measured commit, cited by AAD-8's
// row, the three rules of linux-zen1 and what they read; the source is measured again, and
// linux-zen1 waits for it.
DocsInputs remeasured_inputs() {
  DocsInputs in = citing({"s.txt"});
  in.files.push_back(simd_file(
      "s.txt", {"simd-math.exp-scalar", "simd-math.exp-lanes-1", "simd-math.philox-scalar"}));
  in.registered_runs = "# Registered runs\n\n## 1. One\n\n## 5. Again\n";
  in.measured_sources =
      "# a comment\npath,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,remeasure-pending," +
      std::string(testing::kCommit) + ",fedcba9,c,1,0,registered run 5; waits for: linux-zen1\n";
  in.remeasure_notes =
      "host,form,source,names,reads,registration\n"
      "linux-zen1,call,bench/simd_bench.cpp,simd-math.exp-scalar,results/s.txt,5. Again\n"
      "linux-zen1,vectorised,bench/simd_bench.cpp,simd-math.philox-scalar,results/r.txt,5. "
      "Again\n"
      "linux-zen1,other,bench/simd_bench.cpp,*,-,5. Again\n";
  in.note_files["results/s.txt"] = std::string(kCallSummary);
  in.note_files["results/r.txt"] = record_text("yes", "4");
  return in;
}

// Every printed row of the binary's file at the measured commit carries its form's mark and no
// other row does; each form's words stand once under the table and once with the verdicts, read
// from the summary and the record; the verdict row citing the file carries every mark of it, and
// its target leaves the met, missed and in-part counts for a line of its own.
TEST(Remeasure, MarksEveryRowOfTheBinaryAndCountsItsVerdictsApart) {
  const auto docs = render_docs(remeasured_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, "| simd-math.exp-scalar (R5a) |")) << page;
  EXPECT_TRUE(has(page, "| simd-math.exp-lanes-1 (R5b) |")) << page;
  EXPECT_TRUE(has(page, "| simd-math.philox-scalar (R5c) |")) << page;
  EXPECT_TRUE(has(page, "\n(R5a): timed through a function pointer, one call a value")) << page;
  EXPECT_TRUE(has(page,
                  "Registered run [1. One](docs/REGISTERED-RUNS.md#1-one), a diagnosis in a "
                  "binary of its own, not a published result, timed each kernel"))
      << page;
  EXPECT_TRUE(has(page, "exp 44.61 against 42.28, log 62.80 against 52.03")) << page;
  EXPECT_TRUE(has(page,
                  "; by the registered rule exp, log and the inverse normal moved by more "
                  "than twice the spread; the normal CDF moved by 2.60%, within twice its "
                  "spread of 2.33% by the rule's letter, a spread set by the range of its "
                  "runs with the call ([the summary](results/s.txt))"))
      << page;
  EXPECT_TRUE(has(page,
                  "\n(R5c): The row named `simd-math.philox-scalar` timed a loop that the "
                  "compiler vectorised 4 values wide"))
      << page;
  EXPECT_TRUE(has(page,
                  "([its record](results/r.txt), made under no registration: "
                  "[docs/NOTES.md](docs/NOTES.md), \"Stage 5c\", explains the registration line of "
                  "its header), "
                  "so it is not a scalar row."))
      << page;
  EXPECT_TRUE(has(page, "\n(R5b): not timed through a per-value call")) << page;
  EXPECT_TRUE(has(page, "registered run [5. Again](docs/REGISTERED-RUNS.md#5-again)")) << page;
  EXPECT_TRUE(has(page, "| (R5a, R5b, R5c) |")) << page;
  EXPECT_TRUE(has(page, "\n(R5c) on `linux-zen1`: The row named")) << page;
  EXPECT_TRUE(has(page,
                  "- `linux-zen1`, being measured again, in none of the counts above until "
                  "the new rows are in, each with the word its earlier rows read: "))
      << page;
  EXPECT_TRUE(has(docs->counts,
                  ", 1 being measured again (their earlier rows read: 1 with no verdict stated);"))
      << docs->counts;
  EXPECT_FALSE(has(page, "| simd-math.exp-scalar |")) << page;

  // A waiting host's file of another commit than the measured one is refused.
  DocsInputs other = remeasured_inputs();
  other.measured_sources =
      "path,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,remeasure-pending,abc,fedcba9,c,1,0,registered run 5; waits for: "
      "linux-zen1\n";
  const auto unmarked = render_docs(other);
  ASSERT_FALSE(unmarked.has_value());
  EXPECT_TRUE(has(unmarked.error(),
                  "a waiting host's files of that binary are of the measured "
                  "commit abc"))
      << unmarked.error();

  // A record that says the loop was not vectorised says so.
  DocsInputs plain = remeasured_inputs();
  plain.note_files["results/r.txt"] = record_text("no", "1");
  const auto scalar = render_docs(plain);
  ASSERT_TRUE(scalar.has_value()) << scalar.error();
  EXPECT_TRUE(has(scalar->results_md,
                  "timed a loop that the compiler did not vectorise in this "
                  "host's build"))
      << scalar->results_md;
  EXPECT_TRUE(has(scalar->results_md,
                  "([its record](results/r.txt), made under no registration: "
                  "[docs/NOTES.md](docs/NOTES.md), \"Stage 5c\", explains the registration line of "
                  "its header). "
                  "It is measured again"))
      << scalar->results_md;
}

// The note's words speak of the registration line of the record's header: a record with no such
// line, or with an empty one, is refused by its name.
TEST(Remeasure, RefusesARecordWithNoRegistrationLine) {
  const std::string line = "registration: docs/REGISTERED-RUNS.md, 5\n";
  for (const std::string_view left : {"", "registration: \n"}) {
    DocsInputs in = remeasured_inputs();
    in.note_files["results/r.txt"] = swapped(in.note_files["results/r.txt"], line, left);
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << left;
    EXPECT_TRUE(has(docs.error(),
                    "results/r.txt has no registration line in its header, which the note on "
                    "linux-zen1's rows says it has and docs/NOTES.md explains"))
        << docs.error();
  }
}

// A file is the binary's by the three header keys together; one or two of them are refused.
TEST(Remeasure, RefusesAFileWithSomeButNotAllOfTheBinarysKeys) {
  DocsInputs in = remeasured_inputs();
  in.files.push_back(simd_file("t.txt", {"simd-math.log-lanes-1"}, 2));
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "results/linux-zen1/t.txt has 2 of the three header keys of an "
                  "aadp_bench_simd file"))
      << docs.error();
}

// The summary and the record are read by the path the list names: a missing one, or one whose
// header is not the summary or the host's record at the measured commit, is refused.
TEST(Remeasure, RefusesASummaryOrRecordMissingOrNotTheOneNamed) {
  DocsInputs in = remeasured_inputs();
  in.note_files.erase("results/r.txt");
  const auto missing = render_docs(in);
  ASSERT_FALSE(missing.has_value());
  EXPECT_TRUE(
      has(missing.error(), "results/remeasure-notes.csv: line 3: results/r.txt is not in the tree"))
      << missing.error();
  in = remeasured_inputs();
  in.note_files["results/r.txt"] = record_text("yes", "4", "mac-m4max");
  const auto foreign = render_docs(in);
  ASSERT_FALSE(foreign.has_value());
  EXPECT_TRUE(has(foreign.error(),
                  "results/r.txt is not the simd_vectorisation 1 file the note "
                  "reads for linux-zen1 at 0123456"))
      << foreign.error();
  in = remeasured_inputs();
  in.note_files["results/s.txt"] = record_text("yes", "4");
  const auto summary = render_docs(in);
  ASSERT_FALSE(summary.has_value());
  EXPECT_TRUE(has(summary.error(),
                  "results/s.txt is not the simd_call_verdict 2 file the note "
                  "reads"))
      << summary.error();
  // A kernel within the bound whose spread is set by an unknown way is refused.
  in = remeasured_inputs();
  std::string text(kCallSummary);
  text.replace(text.find("indirect-range yes"), 18, "elsewhere yes");
  in.note_files["results/s.txt"] = text;
  const auto unknown = render_docs(in);
  ASSERT_FALSE(unknown.has_value());
  EXPECT_TRUE(has(unknown.error(),
                  "bound_by elsewhere of normal-cdf is neither indirect-range nor "
                  "published-cv"))
      << unknown.error();
}

// A source measured again (class remeasure-pending) needs a note rule; a host that waits has
// every row of the binary marked; a host that does not wait has a file of the new commit.
TEST(Remeasure, APendingSourceNeedsItsNoteItsMarksAndTheNewFilesOfAHostNotWaiting) {
  const std::string head = "path,class,measured,pinned,rule,lines,sha256,why\n";
  const std::string measured(testing::kCommit);
  DocsInputs in = remeasured_inputs();
  in.measured_sources = head + "bench/simd_bench.cpp,remeasure-pending," + measured +
                        ",fedcba9,c,1,0,registered run 5; waits for: linux-zen1\n";
  const auto waiting = render_docs(in);
  EXPECT_TRUE(waiting.has_value()) << waiting.error();

  DocsInputs no_rule = in;
  no_rule.remeasure_notes = "host,form,source,names,reads,registration\n";
  const auto unruled = render_docs(no_rule);
  ASSERT_FALSE(unruled.has_value());
  EXPECT_TRUE(has(unruled.error(),
                  "scripts/measured_sources.csv: bench/simd_bench.cpp waits for "
                  "registered run 5: results/remeasure-notes.csv has no note "
                  "for it"))
      << unruled.error();

  DocsInputs some = in;
  some.remeasure_notes =
      "host,form,source,names,reads,registration\n"
      "linux-zen1,call,bench/simd_bench.cpp,simd-math.exp-scalar,results/s.txt,5. Again\n";
  const auto unmarked = render_docs(some);
  ASSERT_FALSE(unmarked.has_value());
  EXPECT_TRUE(has(unmarked.error(), "linux-zen1 waits, and a row of s.txt carries no note"))
      << unmarked.error();

  DocsInputs done = in;
  done.measured_sources = head + "bench/simd_bench.cpp,remeasure-pending," + measured +
                          ",fedcba9,c,1,0,registered run 5; waits for: mac-m4max\n";
  done.remeasure_notes =
      "host,form,source,names,reads,registration\n"
      "linux-zen1,replaced,bench/simd_bench.cpp,*,-,5. Again\n";
  const auto measured_here = render_docs(done);
  ASSERT_FALSE(measured_here.has_value());
  EXPECT_TRUE(has(measured_here.error(), "linux-zen1 does not wait, and has no file of fedcba9"))
      << measured_here.error();
}

// Under the verdicts' notes, once: the commit they name that has a row of scripts/commit_ids.csv,
// with the commit of this history that the row gives. A row the notes do not use, or a note's
// commit with no row, prints nothing; a map not of its header is refused.
TEST(Remeasure, NamesTheCommitOfThisHistoryForANotesCommitWithARow) {
  const std::string head = "# a comment\ncited_id,commit,tree\n";
  const std::string tree(40, 'e');
  DocsInputs in = remeasured_inputs();
  in.commit_ids = head + std::string(testing::kCommit) +
                  ",fedcba9876543210fedcba9876543210fedcba98," + tree + "\n";
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string sentence =
      "\nThe commit `0123456` in these notes is the one the results files carry, of this "
      "repository's history before I rewrote it (the rewritten history was published on "
      "2026-12-05); [`scripts/commit_ids.csv`](scripts/commit_ids.csv) gives the commit of this "
      "history with the same tree, `fedcba9`.\n";
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, sentence)) << page;
  EXPECT_EQ(page.find(sentence), page.rfind(sentence)) << page;
  EXPECT_TRUE(has(page, "is judged again on the new rows.\n" + sentence)) << page;

  const std::string unused =
      head + std::string(40, 'a') + ",fedcba9876543210fedcba9876543210fedcba98," + tree + "\n";
  for (const std::string& ids : {std::string(), head, unused}) {
    DocsInputs none = remeasured_inputs();
    none.commit_ids = ids;
    const auto plain = render_docs(none);
    ASSERT_TRUE(plain.has_value()) << plain.error();
    EXPECT_FALSE(has(plain->results_md, "in these notes")) << plain->results_md;
  }

  DocsInputs bad = remeasured_inputs();
  bad.commit_ids = "recorded,commit,tree\n";
  const auto refused = render_docs(bad);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(
      has(refused.error(), "scripts/commit_ids.csv: the header is not cited_id,commit,tree"))
      << refused.error();
}

// Several commits with a row: each named once, in the order the notes name them, each with its
// commit of this history; a commit with no row is left out.
TEST(Remeasure, NamesEachPairWhenSeveralNotesCommitsHaveRows) {
  const std::string a(testing::kCommit);
  const std::string b = "abcdef0123456789abcdef0123456789abcdef01";
  const std::string tree(40, 'e');
  const std::string ids = "cited_id,commit,tree\n" + a + "," + std::string(40, '1') + "," + tree +
                          "\n" + b + "," + std::string(40, '2') + "," + tree + "\n";
  const auto two = cited_commits_sentence({b, std::string(40, 'c'), a, b}, ids);
  ASSERT_TRUE(two.has_value()) << two.error();
  EXPECT_EQ(*two,
            "The commits `abcdef0` and `0123456` in these notes are the ones the results files "
            "carry, of this repository's history before I rewrote it (the rewritten history was "
            "published on 2026-12-05); [`scripts/commit_ids.csv`](scripts/commit_ids.csv) gives "
            "the commits of this history with the same trees: `2222222` for `abcdef0` and "
            "`1111111` for `0123456`.");
  const auto none = cited_commits_sentence({std::string(40, 'c')}, ids);
  ASSERT_TRUE(none.has_value()) << none.error();
  EXPECT_EQ(*none, "");
  EXPECT_FALSE(cited_commits_sentence({a}, "cited_id,commit,tree\n" + a + ",1\n").has_value());
}

// A host that waits has its files of the binary at the measured commit: one of a third commit is
// refused.
TEST(Remeasure, AWaitingHostsFilesOfTheBinaryAreOfTheMeasuredCommit) {
  DocsInputs in = remeasured_inputs();
  in.measured_sources =
      "path,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,remeasure-pending," +
      std::string(testing::kCommit) + ",fedcba9,c,1,0,registered run 5; waits for: linux-zen1\n";
  const auto waiting = render_docs(in);
  ASSERT_TRUE(waiting.has_value()) << waiting.error();
  in.files.push_back(
      simd_file("t.txt", {"simd-math.log-novec"}, 3, "linux-zen1",
                [](ResultsFile& raw) { testing::set_field(raw, "commit", std::string(40, 'b')); }));
  const auto third = render_docs(in);
  ASSERT_FALSE(third.has_value());
  EXPECT_TRUE(has(third.error(),
                  "results/linux-zen1/t.txt is a file of bench/simd_bench.cpp at bbbbbbb, and "
                  "linux-zen1 waits for registered run 5: a waiting host's files of that binary "
                  "are of the measured commit 0123456"))
      << third.error();
}

constexpr std::string_view kRunCommit = "5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e";

std::string placed_sources(std::string_view pinned, std::string_view waits) {
  return "path,class,measured,pinned,rule,lines,sha256,why\nbench/"
         "simd_bench.cpp,remeasure-pending," +
         std::string(testing::kCommit) + "," + std::string(pinned) +
         ",c,1,0,registered run 5; waits for: " + std::string(waits) + "\n";
}

constexpr std::string_view kReplacedStart = "2026-01-02T03:04:05Z";

// placed_inputs()' run of its replaced file alone, giving `files` files; no run for 0.
std::string placed_run(std::size_t files) {
  return "host,from,to,files,run,conditions\n" +
         (files == 0 ? std::string()
                     : "linux-zen1,2026-01-02T03:00:00Z,2026-01-02T03:04:05Z," +
                           std::to_string(files) + ",the earlier run,nothing stopped\n");
}

// remeasured_inputs() with linux-zen1 placed: its file of the measured commit, s.txt, in
// replaced/, started at a time of its own in a run of its own, a file of the run's commit, n.txt,
// cited in its place, and its one replaced row; the source waits for mac-m4max alone.
DocsInputs placed_inputs() {
  DocsInputs in = remeasured_inputs();
  in.measured_sources = placed_sources(kRunCommit, "mac-m4max");
  const auto s = std::ranges::find(in.files, std::string("s.txt"), &DocsFile::name);
  in.files.erase(s);
  in.replaced.push_back(simd_file(
      "s.txt", {"simd-math.exp-scalar", "simd-math.exp-lanes-1", "simd-math.philox-scalar"}, 3,
      "linux-zen1",
      [](ResultsFile& raw) { testing::set_field(raw, "run_started_at", kReplacedStart); }));
  in.run_conditions = placed_run(1);
  in.files.push_back(
      simd_file("n.txt", {"simd-math.exp-novec"}, 3, "linux-zen1",
                [](ResultsFile& raw) { testing::set_field(raw, "commit", kRunCommit); }));
  in.verdicts = swapped(in.verdicts, "results/linux-zen1/s.txt", "results/linux-zen1/n.txt");
  in.folders.push_back({.host_dir = "linux-zen1", .name = "replaced", .files = 1});
  in.remeasure_notes =
      "host,form,source,names,reads,registration\n"
      "linux-zen1,replaced,bench/simd_bench.cpp,*,-,5. Again\n";
  return in;
}

// A host placed has a file of the new commit, none of the binary at the measured commit among its
// results, those in replaced/, which holds nothing else, and one replaced row, whose sentence its
// page gives once; a host that waits has no replaced row and no replaced/ folder.
TEST(Remeasure, APlacedHostsEarlierFilesAreInReplacedAndItsPageSaysSo) {
  const auto docs = render_docs(placed_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page,
                  "\nThe rows of `bench/simd_bench.cpp` at `0123456` on this host were measured "
                  "again under registered run [5. Again](docs/REGISTERED-RUNS.md#5-again), because "
                  "the bench at the earlier commit timed each math kernel's scalar side through a "
                  "function pointer, one call a value, and registered run 1 of the same page, on "
                  "`linux-zen1`, found that removing the call moves `exp`, `log` and the inverse "
                  "normal by more than twice their spread. "
                  "This host's files of `5e5e5e5` stand in their place in the tables here. The 1 "
                  "earlier file is in [`results/linux-zen1/replaced/`](results/linux-zen1/"
                  "replaced/). The table of runs counts it in its run as replaced and takes that "
                  "run's first and last start from it with this host's other files, and the "
                  "earlier commit named above is its own. No other table the generator writes "
                  "and no figure or verdict row it checks reads it, though a line written by hand "
                  "may cite it or quote a figure from it.\n"))
      << page;
  EXPECT_FALSE(has(page, "s.txt")) << page;
  DocsInputs two = placed_inputs();
  two.replaced.push_back(simd_file(
      "t.txt", {"simd-math.log-scalar"}, 3, "linux-zen1",
      [](ResultsFile& raw) { testing::set_field(raw, "run_started_at", kReplacedStart); }));
  two.folders.back().files = 2;
  two.run_conditions = placed_run(2);
  const auto both = render_docs(two);
  ASSERT_TRUE(both.has_value()) << both.error();
  EXPECT_TRUE(has(both->results_md,
                  "The 2 earlier files are in [`results/linux-zen1/replaced/`](results/linux-zen1/"
                  "replaced/). The table of runs counts them in their runs as replaced and takes "
                  "each run's first and last start from them with this host's other files, and "
                  "the earlier commit named above is theirs. No other table the generator writes "
                  "and no figure or verdict row it checks reads them, though a line written by "
                  "hand may cite them or quote a figure from them.\n"))
      << both->results_md;
  EXPECT_FALSE(has(page, "(R5")) << page;

  const auto refused = [](const DocsInputs& in, std::string_view why) {
    const auto rendered = render_docs(in);
    ASSERT_FALSE(rendered.has_value()) << why;
    EXPECT_TRUE(has(rendered.error(), why)) << rendered.error();
  };
  DocsInputs left = placed_inputs();
  left.files.push_back(left.replaced.front());
  left.run_conditions = placed_run(2);
  refused(left,
          "results/linux-zen1/s.txt is a file of bench/simd_bench.cpp at 0123456, whose rows "
          "registered run 5 measured again on linux-zen1, which does not wait: it belongs in "
          "results/linux-zen1/replaced/");
  DocsInputs unrowed = placed_inputs();
  unrowed.remeasure_notes =
      "host,form,source,names,reads,registration\n"
      "mac-m4max,other,bench/simd_bench.cpp,*,-,5. Again\n";
  refused(unrowed,
          "linux-zen1 does not wait, and results/remeasure-notes.csv has no replaced row of it");
  DocsInputs empty = placed_inputs();
  empty.replaced.clear();
  empty.run_conditions = placed_run(0);
  refused(empty,
          "results/remeasure-notes.csv: line 2: linux-zen1's replaced row: "
          "results/linux-zen1/replaced/ holds no file");
  const auto at = [](std::string_view name, std::string_view commit) {
    return simd_file(name, {"simd-math.exp-novec"}, 3, "linux-zen1",
                     [commit](ResultsFile& raw) { testing::set_field(raw, "commit", commit); });
  };
  DocsInputs other = placed_inputs();
  other.replaced.push_back(at("x.txt", kRunCommit));
  refused(other,
          "results/linux-zen1/replaced/x.txt is not a file of bench/simd_bench.cpp at 0123456: "
          "replaced/ holds only the binary's files of one commit");
  DocsInputs stale = placed_inputs();
  stale.replaced = {at("x.txt", std::string(40, 'a'))};
  stale.run_conditions = placed_run(0);
  refused(stale,
          "results/linux-zen1/replaced/ holds files of aaaaaaa, and bench/simd_bench.cpp was "
          "measured at 0123456");
  // When no host waits, the row is timed at the run's commit, and the replaced row still holds.
  const std::string timed =
      "path,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,timed," +
      std::string(kRunCommit) + "," + std::string(kRunCommit) + ",c,1,0,in the measured folders\n";
  DocsInputs done = placed_inputs();
  done.measured_sources = timed;
  const auto all_placed = render_docs(done);
  ASSERT_TRUE(all_placed.has_value()) << all_placed.error();
  EXPECT_TRUE(has(all_placed->results_md,
                  "\nThe rows of `bench/simd_bench.cpp` at `0123456` on this host were measured "
                  "again under registered run [5. Again]"))
      << all_placed->results_md;
  DocsInputs done_left = done;
  done_left.files.push_back(done_left.replaced.front());
  done_left.run_conditions = placed_run(2);
  refused(done_left,
          "linux-zen1's replaced row: results/linux-zen1/s.txt is a file of 0123456 among the "
          "results: it belongs in results/linux-zen1/replaced/");
  DocsInputs done_unrun = done;
  done_unrun.measured_sources =
      swapped(timed, std::string(kRunCommit) + ",c", std::string(40, 'f') + ",c");
  refused(done_unrun,
          "linux-zen1's replaced row: linux-zen1 has no file of fffffff to stand in the replaced "
          "rows' place");
  DocsInputs unrowed_folder = remeasured_inputs();
  unrowed_folder.measured_sources = timed;
  unrowed_folder.remeasure_notes = "host,form,source,names,reads,registration\n";
  unrowed_folder.folders.push_back({.host_dir = "linux-zen1", .name = "replaced", .files = 1});
  refused(unrowed_folder,
          "results/linux-zen1/replaced/ is a folder of a host with no replaced row in "
          "results/remeasure-notes.csv");
  DocsInputs early = placed_inputs();
  early.measured_sources = placed_sources(kRunCommit, "linux-zen1 mac-m4max");
  refused(early,
          "results/remeasure-notes.csv: line 2: linux-zen1 waits for registered run 5, and a "
          "replaced row is the row of a host whose new files are placed");
  DocsInputs folder = remeasured_inputs();
  folder.measured_sources = placed_sources("fedcba9", "linux-zen1");
  folder.folders.push_back({.host_dir = "linux-zen1", .name = "replaced", .files = 1});
  refused(folder,
          "results/linux-zen1/replaced/ is a folder of linux-zen1, which waits for registered "
          "run 5");
  DocsInputs lined = placed_inputs();
  lined.folders_table += "replaced,the earlier files,docs/REGISTERED-RUNS.md\n";
  refused(lined,
          "replaced/ is a host's by its replaced row of results/remeasure-notes.csv, and its "
          "sentence is generated");
  DocsInputs named = placed_inputs();
  named.remeasure_notes +=
      "mac-m4max,replaced,bench/simd_bench.cpp,simd-math.exp-scalar,-,5. Again\n";
  refused(named, "a replaced row names \"*\" and reads nothing");
}

// A row of results/remeasure-notes.csv that reads a file under a replaced/ folder is refused, with
// its row named: no note is read from a file there.
TEST(Remeasure, ANoteRowReadingAReplacedFileIsRefused) {
  DocsInputs in = remeasured_inputs();
  const std::string moved = "results/linux-zen1/replaced/r.txt";
  in.remeasure_notes = swapped(in.remeasure_notes, "results/r.txt", moved);
  in.note_files[moved] = in.note_files.at("results/r.txt");
  in.note_files.erase("results/r.txt");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(), "results/remeasure-notes.csv: line "));
  EXPECT_TRUE(has(docs.error(), ": " + moved +
                                    " lies under a replaced/ folder, and no note reads a file "
                                    "there"))
      << docs.error();
}

// On a host that does not wait, every file of the binary among its results is of the pin, while
// the source waits and once it is timed again: a file of a third commit is refused.
TEST(Remeasure, EveryFileOfTheBinaryOnAHostThatDoesNotWaitIsOfThePin) {
  DocsInputs third = placed_inputs();
  third.files.push_back(
      simd_file("t.txt", {"simd-math.log-novec"}, 3, "linux-zen1",
                [](ResultsFile& raw) { testing::set_field(raw, "commit", std::string(40, 'b')); }));
  const std::string why =
      "results/linux-zen1/t.txt is a file of bench/simd_bench.cpp at bbbbbbb, and linux-zen1 does "
      "not wait: every file of that binary among its results is of the pin 5e5e5e5";
  const auto pending = render_docs(third);
  ASSERT_FALSE(pending.has_value());
  EXPECT_TRUE(has(pending.error(), why)) << pending.error();
  third.measured_sources =
      "path,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,timed," +
      std::string(kRunCommit) + "," + std::string(kRunCommit) + ",c,1,0,in the measured folders\n";
  const auto timed = render_docs(third);
  ASSERT_FALSE(timed.has_value());
  EXPECT_TRUE(has(timed.error(), why)) << timed.error();
}

// A host that does not wait with no file of the pinned commit is refused with the commit its run's
// files carry, when they all carry one.
// A file moved to replaced/ is counted in the run whose span it started in, and the table of runs
// shows how many of a run's files are replaced and takes the run's first and last start from them
// with the host's other files; a count that leaves them out is refused, and so is a replaced file
// that started in no run.
TEST(Remeasure, AReplacedFileIsCountedInItsRunAsReplaced) {
  const auto with = [](std::string_view count) {
    DocsInputs in = placed_inputs();
    in.run_conditions =
        "host,from,to,files,run,conditions\nlinux-zen1,2026-01-02T03:00:00Z,"
        "2026-01-02T04:00:00Z," +
        std::string(count) + ",the quiet run,nothing stopped\n";
    return in;
  };
  const auto docs = render_docs(with("3"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| the quiet run | 3 (1 replaced) | 2026-01-02T03:04:05Z | "
                  "2026-01-02T03:04:07Z | nothing stopped |"))
      << docs->results_md;
  const auto alone = render_docs(placed_inputs());
  ASSERT_TRUE(alone.has_value()) << alone.error();
  EXPECT_TRUE(has(alone->results_md,
                  "| the earlier run | 1 (1 replaced) | 2026-01-02T03:04:05Z | "
                  "2026-01-02T03:04:05Z | nothing stopped |"))
      << alone->results_md;
  DocsInputs unrun = placed_inputs();
  unrun.run_conditions = placed_run(0);
  const auto outside = render_docs(unrun);
  ASSERT_FALSE(outside.has_value());
  EXPECT_TRUE(has(outside.error(),
                  "results/linux-zen1/replaced/s.txt started at 2026-01-02T03:04:05Z, in no run "
                  "of results/run_conditions.csv: a file moved to replaced/ is counted in the "
                  "run it started in"))
      << outside.error();
  const auto short_count = render_docs(with("2"));
  ASSERT_FALSE(short_count.has_value());
  EXPECT_TRUE(has(short_count.error(),
                  "results/run_conditions.csv: the quiet run on linux-zen1 gives 2 files, and 3 "
                  "results files of linux-zen1 started in its span (1 of them in replaced/)"))
      << short_count.error();
}

TEST(Remeasure, APlacedHostWithNoFileOfThePinNamesTheCommitItsFilesAreOf) {
  DocsInputs in = placed_inputs();
  in.measured_sources = placed_sources("fedcba9876543210fedcba9876543210fedcba98", "mac-m4max");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "linux-zen1 does not wait, and has no file of fedcba9; the run's files are of "
                  "5e5e5e5"))
      << docs.error();
}

// A host folder's sentence names each file of it that the pages read, with what reads it, and
// says that nothing the generator writes or checks reads the others, though a line written by
// hand may cite them or quote a figure from them; a file the tool has but takes nothing from is not
// named, and a folder counted with fewer files than the pages read of it is refused.
TEST(Remeasure, AFoldersSentenceNamesTheFilesThePagesReadFromIt) {
  const auto with = [](std::size_t files) {
    DocsInputs in = remeasured_inputs();
    in.remeasure_notes =
        swapped(in.remeasure_notes, "results/r.txt", "results/linux-zen1/records/r.txt");
    in.note_files["results/linux-zen1/records/r.txt"] = in.note_files.at("results/r.txt");
    in.note_files.erase("results/r.txt");
    in.folders_table = "folder,what,explained\nrecords,the compiler's records,docs/R.md\n";
    in.folders.push_back({.host_dir = "linux-zen1", .name = "records", .files = files});
    return in;
  };
  const auto docs = render_docs(with(2));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md,
          "\n`results/linux-zen1/records/` holds 2 files: the compiler's records. The pages "
          "read 1 of them: [r.txt](results/linux-zen1/records/r.txt), for the note (R5c). "
          "No table the generator writes and no figure or verdict row it checks reads the "
          "other 1, though a line written by hand may cite it or quote a figure from it, and "
          "no time in it is a published timing; [docs/R.md](docs/R.md) explains them.\n"))
      << docs->results_md;
  const auto one = render_docs(with(1));
  ASSERT_TRUE(one.has_value()) << one.error();
  EXPECT_TRUE(has(one->results_md,
                  "\n`results/linux-zen1/records/` holds 1 file: the compiler's records. The pages "
                  "read it: [r.txt](results/linux-zen1/records/r.txt), for the note (R5c). "
                  "[docs/R.md](docs/R.md) explains them.\n"))
      << one->results_md;

  // A folder counted with fewer files than the pages read of it is refused.
  const auto fewer = render_docs(with(0));
  ASSERT_FALSE(fewer.has_value());
  EXPECT_TRUE(has(fewer.error(),
                  "results/linux-zen1/records/: the pages read 1 file of it, and it holds 0"))
      << fewer.error();

  // The source's published rows of another commit on a waiting host are refused.
  DocsInputs unread = with(2);
  unread.measured_sources = swapped(unread.measured_sources, testing::kCommit, "abc");
  const auto none = render_docs(unread);
  ASSERT_FALSE(none.has_value());
  EXPECT_TRUE(has(none.error(),
                  "a waiting host's files of that binary are of the measured "
                  "commit abc"))
      << none.error();
}

// A host folder's line names each file of it that a row of results/writeup-figures.csv reads, with
// the rows that read it counted by the page they are seen on (those of the missed tables on
// WRITEUP.md); a row pointed at another file of the folder changes the line.
TEST(FolderLines, AFoldersLineNamesTheFilesTheWriteupsFiguresRead) {
  const std::string at = "results/linux-zen1/counters/";
  const auto with = [&at](std::string_view readme_file) {
    DocsInputs in = inputs();
    in.folders_table += "counters,the counter runs,docs/R.md\n";
    in.folders = {{.host_dir = "linux-zen1", .name = "counters", .files = 3}};
    in.writeup_figures =
        "page,line,text,kind,file,cells\n"
        "WRITEUP.md,3,2.0,cell," +
        at +
        "s.txt,t;r;c\n"
        "WRITEUP.md,4,1.5,cv," +
        at +
        "s.txt,w.price\n"
        "results/missed-why.csv,2,3,cell," +
        at +
        "s.txt,t;r;c\n"
        "README.md,25,4,field," +
        at + std::string(readme_file) +
        ",k\n"
        "WRITEUP.md,5,6,literal,,the sum of two cells of " +
        at +
        "u.txt\n"
        "WRITEUP.md,6,3.0,heading,BENCHMARKS.md,AAD-1\n";
    return in;
  };
  const auto docs = render_docs(with("t.txt"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "\n`" + at +
                      "` holds 3 files: the counter runs. The pages read 2 of them: "
                      "[s.txt](" +
                      at +
                      "s.txt), for 3 figures of [WRITEUP.md](WRITEUP.md); "
                      "[t.txt](" +
                      at +
                      "t.txt), for 1 figure of [README.md](README.md). No table the generator "
                      "writes and no figure or verdict row it checks reads the other 1, though a "
                      "line written by hand may cite it or quote a figure from it, and no time in "
                      "it is a published timing; [docs/R.md](docs/R.md) explains them.\n"))
      << docs->results_md;
  const auto repointed = render_docs(with("s.txt"));
  ASSERT_TRUE(repointed.has_value()) << repointed.error();
  EXPECT_TRUE(has(repointed->results_md,
                  "The pages read 1 of them: [s.txt](" + at +
                      "s.txt), for 1 figure of "
                      "[README.md](README.md), and 3 figures of [WRITEUP.md](WRITEUP.md). No table "
                      "the generator writes and no figure or verdict row it checks reads the other "
                      "2, though a line written by hand may cite them or quote a figure from "
                      "them, and no time in them is a published timing;"))
      << repointed->results_md;

  DocsInputs none = with("t.txt");
  none.writeup_figures.reset();
  const auto unread = render_docs(none);
  ASSERT_TRUE(unread.has_value()) << unread.error();
  EXPECT_TRUE(has(unread->results_md,
                  "the counter runs. No table the generator writes and no figure or verdict "
                  "row it checks reads them, though a line written by hand may cite them or "
                  "quote a figure from them, and no time in them is a published timing;"))
      << unread->results_md;
  none.writeup_figures = "page,line,text\n";
  const auto refused = render_docs(none);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(has(refused.error(), "results/writeup-figures.csv: line 1 is not the header"))
      << refused.error();
}

// A note row (call, other or vectorised) stands only while its host waits: one of a placed host,
// or of a source no longer measured again, is refused; one of a host that still waits stands.
TEST(Remeasure, ANoteRowOfAHostThatDoesNotWaitIsRefused) {
  const std::string mac_other = "mac-m4max,other,bench/simd_bench.cpp,*,-,5. Again\n";
  DocsInputs waiting = placed_inputs();
  waiting.remeasure_notes += mac_other;
  const auto docs = render_docs(waiting);
  EXPECT_TRUE(docs.has_value()) << docs.error();

  for (const auto& [form, rest] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{
           {"call", "simd-math.exp-scalar,-"},
           {"other", "*,-"},
           {"vectorised", "simd-math.philox-scalar,results/r.txt"}}) {
    DocsInputs left = placed_inputs();
    left.remeasure_notes += "linux-zen1," + std::string(form) + ",bench/simd_bench.cpp," +
                            std::string(rest) + ",5. Again\n";
    const auto refused = render_docs(left);
    ASSERT_FALSE(refused.has_value()) << form;
    EXPECT_TRUE(has(refused.error(),
                    "results/remeasure-notes.csv: line 3: linux-zen1's note row (" +
                        std::string(form) +
                        ") on bench/simd_bench.cpp: scripts/measured_sources.csv does not name "
                        "linux-zen1 as waiting for the run that measures it again; a note row "
                        "stands only while its host waits, and a host whose new files are placed "
                        "has its replaced row alone"))
        << refused.error();
  }

  DocsInputs timed = placed_inputs();
  timed.measured_sources =
      "path,class,measured,pinned,rule,lines,sha256,why\n"
      "bench/simd_bench.cpp,timed," +
      std::string(kRunCommit) + "," + std::string(kRunCommit) + ",c,1,0,in the measured folders\n";
  timed.remeasure_notes += mac_other;
  const auto refused = render_docs(timed);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(has(refused.error(),
                  "results/remeasure-notes.csv: line 3: mac-m4max's note row (other) on "
                  "bench/simd_bench.cpp: scripts/measured_sources.csv does not name mac-m4max"))
      << refused.error();
}

// --- registered run 5's two builds of the corrected SIMD bench, told apart by cxx_flags ---

constexpr std::string_view kFirstFlags = "-O3 -DNDEBUG";
constexpr std::string_view kSecondFlags = "-O3 -DNDEBUG -fno-vectorize -fno-slp-vectorize";
constexpr std::string_view kSecondBinary =
    "be00000000000000000000000000000000000000000000000000000000000000";

// The cv of row `name` in a file simd_file() is making, in place of its 0.01.
void set_cv(ResultsFile& raw, std::string_view name, std::string_view cv) {
  const std::string from =
      R"({"run_name": ")" + std::string(name) +
      R"(/manual_time", "aggregate_name": "cv", "time_unit": "ns", "real_time": 0.01})";
  for (ResultsSection& section : raw.sections) {
    if (const std::size_t at = section.body.find(from); at != std::string::npos) {
      section.body.replace(at, from.size(),
                           R"({"run_name": ")" + std::string(name) +
                               R"(/manual_time", "aggregate_name": "cv", "time_unit": "ns", )" +
                               R"("real_time": )" + std::string(cv) + "}");
    }
  }
}

// A file of the corrected SIMD bench (simd_scalar_forms beside the binary's three keys) of
// linux-zen1, with its cxx_flags and start, the cv of the rows named and any other change.
DocsFile corrected_file(
    std::string_view name, std::string_view started, std::initializer_list<std::string_view> names,
    std::string_view flags = kFirstFlags,
    std::initializer_list<std::pair<std::string_view, std::string_view>> cv = {},
    const std::function<void(ResultsFile&)>& more = {}) {
  return simd_file(name, names, 3, "linux-zen1", [&](ResultsFile& raw) {
    for (const auto& [row, value] : cv) {
      set_cv(raw, row, value);
    }
    if (more) {
      more(raw);
    }
    testing::set_field(raw, "simd_scalar_forms", "novec, plain and indirect");
    testing::set_field(raw, "simd_lane_ceiling",
                       "4 double lanes on AVX2: no SIMD speedup over one lane can exceed 4");
    testing::set_field(raw, "cxx_flags", flags);
    testing::set_field(raw, "run_started_at", started);
  });
}

// A summary's rerun_rows table: by default one withdrawn step's row, which names no file.
constexpr std::string_view kRerunRowsColumns =
    "column file text none\ncolumn mean text ns/call\ncolumn cv text none\n"
    "column unsteady text none\ncolumn cycles text none\ncolumn cycles_unit text none\n"
    "column record_line text none\ncolumn published text none\ncolumn reason text none\n";
constexpr std::string_view kNoFileRow =
    "row simd-math-xoshiro256pp-scalar none none none none none none none withdrawn cpu5-busy\n";

std::string record_table(std::string_view name, std::string_view columns, std::string_view rows) {
  return "@section report_" + std::string(name) +
         "\ntype table\ntitle A table\ntargets none\ntiming no\nuses_chain no\n" +
         std::string(columns) + std::string(rows);
}

constexpr std::string_view kRunBinary =
    "ab00000000000000000000000000000000000000000000000000000000000000";
constexpr std::string_view kSummary = "results/linux-zen1/records/simd-rerun-summary.txt";

std::string step_record_text(std::string_view second = kSecondBinary) {
  return "aadp-results 1\nrecord: simd-rerun-steps 1\nhost_label: linux-zen1\ncommit: " +
         std::string(testing::kCommit) + "\nbinary_sha256_before: " + std::string(kRunBinary) +
         "\nsecond_binary_sha256_before: " + std::string(second) + "\n\n" +
         record_table("simd_rerun_steps", "column status text none\n", "row s ran\n");
}

constexpr std::string_view kWaitingRng1 = "RNG-1,linux-zen1,,waiting,pending,,,,,\n";

// linux-zen1's summary of its run beside step_record_text(), which does not judge RNG-1 (its novec
// step withdrawn), with RNG-1's waiting row: a host with files of the corrected bench has its
// summary. RNG-1 has no stretch, so the run needs no lanes file.
void add_summary(DocsInputs& in) {
  in.benchmarks += "\n### RNG-1: philox\n\n- Waiting on `linux-zen1` for the verdict.\n";
  in.verdicts += kWaitingRng1;
  in.benchmarks_figures = "page,line,text,kind,file,cells\n";
  in.run_records[std::string(kSummary)] =
      "aadp-results 1\nsummary: simd_rerun_verdict 1\nhost_label: linux-zen1\nrun_commit: " +
      std::string(testing::kCommit) + "\nbinary_sha256: " + std::string(kRunBinary) + "\n\n" +
      record_table("rerun_verdicts",
                   "column unit text none\ncolumn novec text none\ncolumn plain text none\n"
                   "column plain_vectorised text none\ncolumn verdict text none\n",
                   "row RNG-1 cycles/byte 3.1 1.2 yes not-judged-withdrawn\n") +
      record_table("rerun_rows", kRerunRowsColumns, kNoFileRow);
}

// The record of the second build's pricer unit: rows of loops "row loop-1 f draws.hpp:39 4\n" and
// of straight-line sites "row site.1 f common.hpp:40\n", or none of either.
std::string unit_record_text(std::string_view loops = "row none none none 0\n",
                             std::string_view sites = "row site.0 none none\n",
                             std::string_view binary = kSecondBinary) {
  return "aadp-results 1\nsummary: unit_vectorisation 1\ncommit: " + std::string(testing::kCommit) +
         "\nhost_label: linux-zen1\nbinary_sha256: " + std::string(binary) + "\n\n" +
         record_table("unit_vectorised_loops",
                      "column function text -\ncolumn source_line text -\n"
                      "column width integer lanes\n",
                      loops) +
         record_table("unit_slp", "column function text -\ncolumn source_line text -\n", sites);
}

constexpr std::string_view kStepRecord = "results/linux-zen1/records/simd-rerun-steps-1.txt";
constexpr std::string_view kUnitRecord =
    "results/linux-zen1/records/unit-vectorisation-pricer-1.txt";

constexpr std::string_view kOffRow =
    "AAD-8,linux-zen1,the scalar pricer vectorisers off,none,files,results/linux-zen1/a.txt "
    "results/linux-zen1/p2.txt,";

// judged_inputs() with the first build's file of a pricing workload, p1.txt, the second build's,
// p2.txt, cited by AAD-8's row, which states no verdict and whose condition says "vectorisers
// off", and the step record and the clean record of the second build.
DocsInputs two_build_inputs() {
  DocsInputs in = citing({"p2.txt"});
  in.verdicts = swapped(in.verdicts,
                        "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt "
                        "results/linux-zen1/p2.txt,",
                        kOffRow);
  in.files.push_back(
      corrected_file("p1.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1"}));
  in.files.push_back(corrected_file("p2.txt", kNew, {"simd-european.scalar"}, kSecondFlags));
  in.run_records[std::string(kStepRecord)] = step_record_text();
  in.run_records[std::string(kUnitRecord)] = unit_record_text();
  add_summary(in);
  return in;
}

// Each pricing workload's scalar row is named by its build, from its file's cxx_flags, and the
// second build's rows stand with the record's line when the record of its pricer unit is clean.
TEST(TwoBuilds, EachScalarPricingRowIsNamedByItsBuildAndTheSecondStandsOnItsRecord) {
  const auto docs = render_docs(two_build_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, "| simd-european.scalar, as built | ")) << page;
  EXPECT_TRUE(has(page,
                  "| simd-european.scalar, vectorisers off; [unit-vectorisation-pricer-1.txt]"
                  "(results/linux-zen1/records/unit-vectorisation-pricer-1.txt): no vectorised "
                  "loop and no straight-line packing in the pricer's unit | "))
      << page;
  EXPECT_TRUE(has(page, "| simd-european.lanes-1 | ")) << page;
  EXPECT_FALSE(has(page, "| simd-european.scalar | ")) << page;
  EXPECT_TRUE(has(page,
                  "\nRows named `simd-european.scalar, as built` are of the first build of the "
                  "corrected SIMD bench. Rows named `simd-european.scalar, vectorisers off` are of "
                  "a second build of the same commit and preset with the compiler's two "
                  "vectorisers switched off: their file's `cxx_flags` is the first build's "
                  "followed by `-fno-vectorize -fno-slp-vectorize`."))
      << page;
  EXPECT_TRUE(has(page,
                  "The compiler's record of the second build's pricer unit "
                  "([unit-vectorisation-pricer-1.txt](results/linux-zen1/records/"
                  "unit-vectorisation-pricer-1.txt)) shows no vectorised loop and no straight-line "
                  "packing. No verdict rests on them.\n"))
      << page;
  // A file of the bench before its correction names no build.
  DocsInputs old = citing({"s.txt"});
  old.files.push_back(simd_file("s.txt", {"simd-european.scalar"}));
  const auto before = render_docs(old);
  ASSERT_TRUE(before.has_value()) << before.error();
  EXPECT_TRUE(has(before->results_md, "| simd-european.scalar | ")) << before->results_md;
  EXPECT_FALSE(has(before->results_md, "as built")) << before->results_md;
}

// The second build's rows are absent, with the reason under the table, when the record of its
// pricer unit shows a vectorised loop or straight-line packing, or there is no such record of
// the step record's second binary, or no file of the second build. A host with no step record
// of its run is refused as its summary's check refuses it.
TEST(TwoBuilds, TheSecondBuildsRowsAreAbsentWithTheReasonUnlessItsRecordIsClean) {
  const auto absent = [](const DocsInputs& in, std::string_view why) {
    const auto docs = render_docs(in);
    ASSERT_TRUE(docs.has_value()) << docs.error();
    const std::string& page = docs->results_md;
    EXPECT_FALSE(has(page, "| simd-european.scalar, vectorisers off")) << page;
    EXPECT_TRUE(has(page, "| simd-european.scalar, as built | ")) << page;
    EXPECT_TRUE(has(page,
                    "The second build's rows, `simd-european.scalar, vectorisers off`, are not "
                    "published: " +
                        std::string(why) +
                        ". No figure of them is on these pages, and no verdict rests on them.\n"))
        << page;
  };
  const std::string link =
      "the compiler's record of its pricer unit ([unit-vectorisation-pricer-1.txt](results/"
      "linux-zen1/records/unit-vectorisation-pricer-1.txt)) shows ";
  // No verdict row cites a file whose rows are not published.
  const auto uncited = [] {
    DocsInputs in = two_build_inputs();
    in.verdicts = citing({}).verdicts + std::string(kWaitingRng1);
    return in;
  };
  DocsInputs in = uncited();
  in.run_records[std::string(kUnitRecord)] =
      unit_record_text("row loop-1 aadp::pricer::RunBatches draws.hpp:39 4\n");
  absent(in, link +
                 "a vectorised loop: `aadp::pricer::RunBatches` at draws.hpp:39, 4 lanes; no "
                 "straight-line packing");
  in.run_records[std::string(kUnitRecord)] = unit_record_text(
      "row none none none 0\n", "row site.1 aadp::pricer::NormalCdf common.hpp:40\n");
  absent(in, link +
                 "no vectorised loop; straight-line packing: `aadp::pricer::NormalCdf` at "
                 "common.hpp:40");
  in.run_records[std::string(kUnitRecord)] =
      unit_record_text("row none none none 0\n", "row site.0 none none\n", std::string(64, 'c'));
  absent(in, "no record of its pricer unit, of its binary in the step record, is in the tree");
  in.run_records.erase(std::string(kUnitRecord));
  absent(in, "no record of its pricer unit, of its binary in the step record, is in the tree");
  in = uncited();
  in.run_records.erase(std::string(kStepRecord));
  const auto unstepped = render_docs(in);
  ASSERT_FALSE(unstepped.has_value());
  EXPECT_EQ(unstepped.error(), std::string(kSummary) + ": the step record of its run (commit " +
                                   std::string(testing::kCommit).substr(0, 7) +
                                   ", its binary_sha256) is not in results/linux-zen1/records/");
  in.run_records.erase(std::string(kSummary));
  const auto unrecorded = render_docs(in);
  ASSERT_FALSE(unrecorded.has_value());
  EXPECT_TRUE(has(unrecorded.error(), std::string(kSummary) + " is missing")) << unrecorded.error();
  in = uncited();
  in.files.pop_back();
  absent(in, "no file of it is in the tree");
  // Two records of the second build's pricer unit are refused.
  in = two_build_inputs();
  in.run_records["results/linux-zen1/records/unit-vectorisation-pricer-2.txt"] = unit_record_text();
  const auto two = render_docs(in);
  ASSERT_FALSE(two.has_value());
  EXPECT_TRUE(has(two.error(), "are both the record of linux-zen1's second build")) << two.error();
}

// A host with a file of the second build whose records/ holds a step record of another commit,
// or of another host, and none of its run, is refused with the second build's own words.
TEST(TwoBuilds, AStepRecordOfAnotherCommitOrHostIsRefusedWithTheSecondBuildsWords) {
  const std::string refusal = std::string(kSummary) + ": the step record of its run (commit " +
                              std::string(testing::kCommit.substr(0, 7)) +
                              ", its binary_sha256) is not in results/linux-zen1/records/";
  const std::string other_commit = "\ncommit: " + std::string(40, 'e');
  const std::string this_commit = "\ncommit: " + std::string(testing::kCommit);
  for (const auto& [from, to] : {std::pair<std::string, std::string>{this_commit, other_commit},
                                 {"host_label: linux-zen1", "host_label: mac-m4max"}}) {
    DocsInputs in = two_build_inputs();
    in.verdicts = citing({}).verdicts + std::string(kWaitingRng1);
    in.run_records[std::string(kStepRecord)] = swapped(step_record_text(), from, to);
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << to;
    EXPECT_EQ(docs.error(), refusal) << to;
  }
}

// A file of the second build is never a later run of a file of the first, nor the reverse: the
// build is the file's simd_cmake_target and its cxx_flags.
TEST(TwoBuilds, ASecondBuildFileIsNeverALaterRunOfAFirstBuildFileNorTheReverse) {
  // The second build's file, later, holds every name of an earlier first-build file cited.
  DocsInputs in = citing({"p1.txt"});
  in.files.push_back(corrected_file("p1.txt", kOld, {"simd-european.scalar"}));
  in.files.push_back(corrected_file("p2.txt", kNew, {"simd-european.scalar"}, kSecondFlags));
  in.run_records[std::string(kStepRecord)] = step_record_text();
  in.run_records[std::string(kUnitRecord)] = unit_record_text();
  add_summary(in);
  const auto later_second = render_docs(in);
  EXPECT_TRUE(later_second.has_value()) << later_second.error();
  // A first-build file, later, holds every name of an earlier second-build file cited.
  in = citing({"p2.txt"});
  in.verdicts = swapped(in.verdicts, "AAD-8,linux-zen1,,", "AAD-8,linux-zen1,vectorisers off,");
  in.files.push_back(corrected_file("p1.txt", kNew, {"simd-european.scalar"}));
  in.files.push_back(corrected_file("p2.txt", kOld, {"simd-european.scalar"}, kSecondFlags));
  in.run_records[std::string(kStepRecord)] = step_record_text();
  in.run_records[std::string(kUnitRecord)] = unit_record_text();
  add_summary(in);
  const auto later_first = render_docs(in);
  EXPECT_TRUE(later_first.has_value()) << later_first.error();
  // Of one build, the later file replaces the earlier as before.
  in = citing({"p1.txt"});
  in.files.push_back(corrected_file("p1.txt", kOld, {"simd-european.scalar"}));
  in.files.push_back(corrected_file("p3.txt", kNew, {"simd-european.scalar"}));
  const auto same = render_docs(in);
  ASSERT_FALSE(same.has_value());
  EXPECT_TRUE(has(same.error(), "cites p1.txt, and p3.txt is a later run of every benchmark"))
      << same.error();
}

// A file of the corrected bench whose cxx_flags is neither the first build's nor the second's is
// refused, and so is a second build with no first beside it.
TEST(TwoBuilds, RefusesAFileWhoseCxxFlagsIsNeitherBuilds) {
  const auto refused = [](const DocsFile& extra, std::string_view words) {
    DocsInputs in = two_build_inputs();
    in.files.push_back(extra);
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value());
    EXPECT_TRUE(has(docs.error(), words)) << docs.error();
  };
  const std::string neither =
      "cxx_flags `-O2` is neither build's of the corrected SIMD bench in build baseline: the "
      "first build's is `-O3 -DNDEBUG`, the second's that followed by `-fno-vectorize "
      "-fno-slp-vectorize`";
  refused(corrected_file("p3.txt", kNew, {"simd-math.exp-novec"}, "-O2"),
          "results/linux-zen1/p3.txt: " + neither);
  refused(corrected_file("p3.txt", kNew, {"simd-math.exp-novec"}, "-O3 -DNDEBUG -fno-vectorize"),
          "results/linux-zen1/p3.txt: cxx_flags `-O3 -DNDEBUG -fno-vectorize` is neither build's");
  refused(corrected_file("p3.txt", kNew, {"simd-math.exp-novec"}, "-O3 -fno-slp-vectorize"),
          "is neither build's");
  DocsInputs alone = citing({"p2.txt"});
  alone.files.push_back(corrected_file("p2.txt", kNew, {"simd-european.scalar"}, kSecondFlags));
  const auto docs = render_docs(alone);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "results/linux-zen1/p2.txt: a file of the second build of the corrected SIMD "
                  "bench, and no file of the first build beside it"))
      << docs.error();
}

// No verdict rests on the second build's rows: a row with a verdict citing its file is refused;
// a row that states none may cite it.
TEST(TwoBuilds, RefusesAVerdictRowCitingASecondBuildFile) {
  DocsInputs in = two_build_inputs();
  in.verdicts = swapped(in.verdicts, "AAD-5,linux-zen1,,missed,files,results/linux-zen1/a.txt,",
                        "AAD-5,linux-zen1,,missed,files,results/linux-zen1/a.txt "
                        "results/linux-zen1/p2.txt,");
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value());
  EXPECT_TRUE(has(docs.error(),
                  "results/verdicts.csv: AAD-5 on linux-zen1 cites results/linux-zen1/p2.txt, a "
                  "file of the second build (its cxx_flags ends in `-fno-vectorize "
                  "-fno-slp-vectorize`): no verdict rests on its rows"))
      << docs.error();
}

// A row that states no verdict may cite a file of the second build: the verdicts table follows
// that file's link with "vectorisers off" and the row's note opens with the words that no
// verdict rests on it, and the counts give the row's condition, which says "vectorisers off".
// Without those words in its condition, or citing a file whose rows are not published, the row is
// refused.
TEST(TwoBuilds, ARowStatingNoVerdictCitesTheSecondBuildOnlyWithItsWords) {
  const auto docs = render_docs(two_build_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, "[p2.txt](results/linux-zen1/p2.txt) (vectorisers off) | ")) << page;
  EXPECT_TRUE(has(page, "| no verdict rests on the second build's rows (vectorisers off)")) << page;
  EXPECT_TRUE(has(page, "Measured with no verdict stated: [AAD-8](BENCHMARKS.md#") &&
              has(page, ") (the scalar pricer vectorisers off)"))
      << page;

  DocsInputs unsaid = two_build_inputs();
  unsaid.verdicts =
      swapped(unsaid.verdicts, kOffRow,
              "AAD-8,linux-zen1,the scalar pricer,none,files,results/linux-zen1/a.txt "
              "results/linux-zen1/p2.txt,");
  const auto refused = render_docs(unsaid);
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(has(refused.error(),
                  "results/verdicts.csv: AAD-8 on linux-zen1 cites results/linux-zen1/p2.txt, a "
                  "file of the second build (its cxx_flags ends in `-fno-vectorize "
                  "-fno-slp-vectorize`): its condition does not say \"vectorisers off\""))
      << refused.error();

  DocsInputs withheld = two_build_inputs();
  withheld.run_records[std::string(kUnitRecord)] =
      unit_record_text("row loop-1 f draws.hpp:39 4\n");
  const auto hidden = render_docs(withheld);
  ASSERT_FALSE(hidden.has_value());
  EXPECT_TRUE(has(hidden.error(),
                  "cites results/linux-zen1/p2.txt, a file of the second build (its cxx_flags "
                  "ends in `-fno-vectorize -fno-slp-vectorize`), whose rows are not published"))
      << hidden.error();
}

// --- registered run 5's step records and summary ---

constexpr std::string_view kNovec = "simd-math-inverse-normal-novec-20260102T030407Z.txt";
constexpr std::string_view kPlain = "simd-math-inverse-normal-plain-20260102T030408Z.txt";
constexpr std::string_view kLanes = "simd-math-inverse-normal-lanes-4-20260102T030409Z.txt";
constexpr std::string_view kLanes1 = "simd-math-inverse-normal-lanes-1-20260102T030410Z.txt";
constexpr std::string_view kPhiloxNovec = "simd-math-philox-novec-20260102T030411Z.txt";
constexpr std::string_view kPhiloxPlain = "simd-math-philox-plain-20260102T030412Z.txt";

std::string run_step_record(std::string_view rows) {
  return "aadp-results 1\nrecord: simd-rerun-steps 1\nhost_label: linux-zen1\ncommit: " +
         std::string(testing::kCommit) + "\nbinary_sha256_before: " + std::string(kRunBinary) +
         "\nsecond_binary_sha256_before: " + std::string(kSecondBinary) + "\n\n" +
         record_table("simd_rerun_steps", "column status text none\ncolumn reason text none\n",
                      rows);
}

constexpr std::string_view kLoopRecord = "results/linux-zen1/records/simd-vectorisation-1.txt";

// The compiler's record of the run's binary on linux-zen1 (its header, and one loop).
std::string loop_record_text(std::string_view binary = kRunBinary) {
  return "aadp-results 1\nsummary: simd_vectorisation 1\ncommit: " + std::string(testing::kCommit) +
         "\nhost_label: linux-zen1\nbinary_sha256: " + std::string(binary) + "\n\n" +
         record_table("simd_vectorisation", "column vectorised text -\n", "row philox-novec no\n");
}

// The lines of the inverse normal's and philox's loops in that record, as a summary copies them:
// each loop's line (rerun_record) and its straight-line sites (rerun_record_slp).
constexpr std::string_view kLoopLines =
    "row inverse-normal-novec no 1 no aadp::math::inverse_normal_detail::SelectForm\n"
    "row inverse-normal-plain yes 4 no aadp::math::inverse_normal_detail::SelectForm+g\n"
    "row philox-novec no 1 yes none\nrow philox-plain yes 4 yes none\n";
constexpr std::string_view kLoopSites =
    "row inverse-normal-novec.0 none none\nrow inverse-normal-plain.1 f inverse_normal.hpp:40\n"
    "row inverse-normal-plain.2 g inverse_normal.hpp:52\nrow philox-novec.1 h philox.hpp:7\n"
    "row philox-plain.0 none none\n";

constexpr std::string_view kPricerLines =
    "row as-built.loop-1 f draws.hpp:39 4\nrow as-built.loop-2 g runner.hpp:103 4\n"
    "row vectorisers-off.none none none 0\n";

std::string loop_tables(std::string_view lines = kLoopLines, std::string_view sites = kLoopSites,
                        std::string_view pricer = kPricerLines) {
  return record_table("rerun_record_status", "column file text none\ncolumn status text none\n",
                      "row record simd-vectorisation-1.txt used\n") +
         record_table("rerun_record",
                      "column vectorised text none\ncolumn width text none\n"
                      "column inlined text none\ncolumn out_of_line text none\n",
                      lines) +
         record_table("rerun_record_slp",
                      "column function text none\ncolumn source_line text none\n", sites) +
         record_table("rerun_record_pricer",
                      "column function text none\ncolumn source_line text none\n"
                      "column width text none\n",
                      pricer);
}

std::string summary_text(std::string_view verdict, std::string_view label = "linux-zen1",
                         std::string_view commit = testing::kCommit, std::string_view more = "",
                         std::string_view rng1 = "", std::string_view plain = "48.3",
                         const std::string& loops = loop_tables()) {
  return "aadp-results 1\nsummary: simd_rerun_verdict 1\nhost_label: " + std::string(label) +
         "\nrun_commit: " + std::string(commit) + "\nbinary_sha256: " + std::string(kRunBinary) +
         "\n\n" +
         record_table(
             "rerun_verdicts",
             "column unit text none\ncolumn novec text none\ncolumn plain text none\n"
             "column plain_vectorised text none\ncolumn verdict text none\n",
             "row RNG-4 cycles 52.1 " + std::string(plain) + " yes " + std::string(verdict) + "\n" +
                 (rng1.empty() ? std::string()
                               : "row RNG-1 cycles/byte 3.1 1.2 yes " + std::string(rng1) + "\n")) +
         loops + std::string(more) +
         (more.contains("report_rerun_rows\n")
              ? std::string()
              : record_table("rerun_rows", kRerunRowsColumns, kNoFileRow));
}

// SIMD-1's two tables of a summary: exp's ratios, log's withdrawn, and one pricing workload whose
// second build is not published.
constexpr std::string_view kSimd1Tables =
    "@section report_rerun_simd1\ntype table\ntitle A table\ntargets none\ntiming no\n"
    "uses_chain no\ncolumn over_novec text none\ncolumn over_plain text none\n"
    "column over_lanes_1 text none\ncolumn file text none\n"
    "row exp 2.1 not-vectorised 1.2 simd-math-1.txt\n"
    "row log not-judged-withdrawn not-judged-withdrawn not-judged-withdrawn cpu5-busy\n"
    "@section report_rerun_simd1_pricing\ntype table\ntitle A table\ntargets none\n"
    "timing no\nuses_chain no\ncolumn over_scalar_as_built text none\n"
    "column over_scalar_vectorisers_off text none\ncolumn over_lanes_1 text none\n"
    "column reason text none\nrow simd-european 2.39 not-judged 1.1 unit-loop\n";

// judged_inputs() with a host's run: the inverse normal's novec, plain and widest lanes files, the
// step record and the summary, RNG-4's 47-scalar row (`scalar`) and its stretch row (lanes only).
DocsInputs summary_inputs(std::string_view verdict, std::string_view scalar,
                          std::string_view word = "missed") {
  DocsInputs in = judged_inputs();
  in.benchmarks += "\n### RNG-4: inverse normal\n";
  state(in.benchmarks, "RNG-4",
        "on `linux-zen1`: 47 scalar, " + std::string(word) + "; the stretch, missed.");
  if (word == "waiting") {
    in.benchmarks += "- Waiting on `linux-zen1` for the 47-scalar verdict.\n";
  }
  in.files.push_back(corrected_file(kNovec, kOld, {"simd-math.inverse-normal-novec"}));
  in.files.push_back(corrected_file(kPlain, kOld, {"simd-math.inverse-normal-plain"}));
  in.files.push_back(corrected_file(kLanes, kOld, {"simd-math.inverse-normal-lanes-4"}));
  // A row the summary does not judge waits (basis pending, no files).
  const std::string basis =
      word == "waiting" ? std::string("pending,") : "files," + std::string(scalar);
  in.verdicts += "RNG-4,linux-zen1,47 scalar," + std::string(word) + "," + basis +
                 ",,,,\nRNG-4,linux-zen1,stretch,missed,files,results/" + "linux-zen1/" +
                 std::string(kLanes) + ",,,,\n";
  if (word != "waiting") {
    quote(in, "RNG-4,linux-zen1,47 scalar", "47 scalar, " + std::string(word));
  }
  quote(in, "RNG-4,linux-zen1,stretch", "the stretch, missed");
  in.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
      "row simd-math-inverse-normal-novec ran none\nrow simd-math-inverse-normal-plain ran none\n"
      "row simd-math-inverse-normal-lanes-4 ran none\n");
  in.run_records[std::string(kSummary)] = summary_text(verdict);
  in.run_records[std::string(kLoopRecord)] = loop_record_text();
  literal_figures(in, "47 scalar, " + std::string(word), {"47"});
  if (word == "waiting") {
    literal_figures(in, "for the 47-scalar verdict", {"47"});
  }
  return in;
}

std::string run_files(std::initializer_list<std::string_view> names) {
  std::string out;
  for (const std::string_view name : names) {
    out += (out.empty() ? "" : " ") + std::string("results/linux-zen1/") + std::string(name);
  }
  return out;
}

void expect_refused(const DocsInputs& in, std::string_view why) {
  const auto docs = render_docs(in);
  ASSERT_FALSE(docs.has_value()) << why;
  EXPECT_TRUE(has(docs.error(), why)) << docs.error();
}

// The summary judges RNG-4: one row other than the widest lanes' carries its word, citing the
// run's novec and plain files; the widest lanes' row is judged as before; the step record's steps
// are printed once, and the folder's sentence names the two records.
TEST(RunSummary, TheSummarysRowFollowsItsVerdictAndTheWidestLanesRowIsJudgedAsBefore) {
  const std::string both = run_files({kNovec, kPlain});
  const auto docs = render_docs(summary_inputs("missed", both));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "registered run 5's summary ([simd-rerun-summary.txt](" + std::string(kSummary) +
                      ")) and the compiler's record ([simd-vectorisation-1.txt](" +
                      std::string(kLoopRecord) +
                      ")): novec 52.1 cycles (its loop not vectorised, the kernel not wholly "
                      "inlined: `aadp::math::inverse_normal_detail::SelectForm` called out of "
                      "line, no straight-line site), plain 48.3 cycles (its loop vectorised 4 "
                      "wide, the kernel not wholly inlined: "
                      "`aadp::math::inverse_normal_detail::SelectForm`, `g` called out of line, "
                      "its straight-line sites: `f` at `inverse_normal.hpp:40`, `g` at "
                      "`inverse_normal.hpp:52`) |\n"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "\nThe step record of the run at `0123456` on this host "
                  "([simd-rerun-steps-1.txt](results/linux-zen1/records/simd-rerun-steps-1.txt)) "
                  "names 3 steps, none withdrawn.\n"))
      << docs->results_md;

  const std::string at = "results/verdicts.csv: RNG-4 on linux-zen1: ";
  expect_refused(summary_inputs("met", both),
                 at + "the row says missed, and the summary ([simd-rerun-summary.txt](" +
                     std::string(kSummary) + ")) says met");
  expect_refused(summary_inputs("missed", run_files({kLanes})),
                 at + "the row does not cite the run's file of simd-math-inverse-normal-novec");
  DocsInputs two = summary_inputs("missed", both);
  two.verdicts = swapped(two.verdicts, "stretch,missed,files,results/linux-zen1/",
                         "stretch,missed,files," + run_files({kNovec}) + " results/linux-zen1/");
  expect_refused(two, at + "the row (stretch) says missed: a met or missed row of a target the "
                           "summary judges is the row of the condition it judges, or RNG-4's "
                           "stretch on the widest lanes' file alone "
                           "(simd-math-inverse-normal-lanes-4)");
  expect_refused(summary_inputs("missed", run_files({kPlain})),
                 at + "the row does not cite the run's file of simd-math-inverse-normal-novec");
  expect_refused(summary_inputs("missed", run_files({kNovec})),
                 at + "the row does not cite the run's file of simd-math-inverse-normal-plain");
}

// The summary does not judge RNG-4 (its novec step withdrawn): no row but the widest lanes' says
// met or missed, a row with neither word says why from the summary, and the withdrawn step is
// printed with its reason and has no file.
TEST(RunSummary, ATargetTheSummaryDoesNotJudgeHasNoVerdictWordAndSaysWhy) {
  const auto withdrawn = [](std::string_view scalar, std::string_view word) {
    DocsInputs in = summary_inputs("not-judged-withdrawn", scalar, word);
    in.files.erase(std::ranges::find(in.files, std::string(kNovec), &DocsFile::name));
    in.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
        "row simd-math-inverse-normal-novec withdrawn cpu5-busy\n"
        "row simd-math-inverse-normal-plain ran none\nrow simd-math-inverse-normal-lanes-4 ran "
        "none\n");
    return in;
  };
  const std::string plain = run_files({kPlain});
  const auto docs = render_docs(withdrawn(plain, "waiting"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->results_md, "not judged by registered run 5's summary ([simd-rerun-summary.txt](" +
                                std::string(kSummary) +
                                ")): the step `simd-math-inverse-normal-novec` was withdrawn"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "names 3 steps, 1 of them withdrawn: `simd-math-inverse-normal-novec` "
                  "(cpu5-busy; no later record gives it as ran). A withdrawn step that no later "
                  "record gives as ran has no file; its rows are absent from these pages, and no "
                  "row of the earlier commit stands in their place.\n"))
      << docs->results_md;

  const std::string at = "results/verdicts.csv: RNG-4 on linux-zen1: ";
  expect_refused(withdrawn(plain, "missed"),
                 at + "the summary does not judge it (not-judged-withdrawn), and its row says "
                      "missed");
  // A context row, as RNG-4's on mac-m4max: no why beside it, and it is not the judged row.
  DocsInputs context = withdrawn(plain, "waiting");
  context.verdicts += "RNG-4,linux-zen1,context: one lane,waiting,pending,,,,,\n";
  const auto with_context = render_docs(context);
  ASSERT_TRUE(with_context.has_value()) << with_context.error();
  const std::string& page = with_context->results_md;
  const std::string why = "not judged by registered run 5's summary";
  EXPECT_EQ(page.find(why), page.rfind(why)) << page;
  const std::size_t row_at = page.find("| context: one lane |");
  ASSERT_NE(row_at, std::string::npos) << page;
  EXPECT_FALSE(page.substr(row_at, page.find('\n', row_at) - row_at).contains(why)) << page;
  DocsInputs twice = withdrawn(plain, "waiting");
  twice.verdicts += "RNG-4,linux-zen1,47 scalar,waiting,pending,,,,,\n";
  expect_refused(twice, "RNG-4 on linux-zen1 has two rows of one condition");
  context.verdicts = swapped(context.verdicts, "47 scalar,waiting", "47 scalar bar,waiting");
  expect_refused(context, at + "no row of the condition \"47 scalar\", which the summary judges");
  DocsInputs filed = withdrawn(plain, "waiting");
  filed.files.push_back(corrected_file(kNovec, kOld, {"simd-math.inverse-normal-novec"}));
  expect_refused(filed, "results/linux-zen1/" + std::string(kNovec) +
                            " is a file of step simd-math-inverse-normal-novec, which "
                            "results/linux-zen1/records/simd-rerun-steps-1.txt says was withdrawn");
}

// Only RNG-4's stretch, on the widest lanes' file of the run alone, is judged as before; any other
// met or missed row of a target the summary judges is refused.
TEST(RunSummary, OnlyTheStretchOnTheWidestLanesFileIsJudgedAsBefore) {
  const std::string both = run_files({kNovec, kPlain});
  const std::string at = "results/verdicts.csv: RNG-4 on linux-zen1: ";
  const std::string rule =
      " a met or missed row of a target the summary judges is the row of the condition it "
      "judges, or RNG-4's stretch on the widest lanes' file alone "
      "(simd-math-inverse-normal-lanes-4)";
  const auto with_one_lane = [&both] {
    DocsInputs in = summary_inputs("missed", both);
    in.files.push_back(corrected_file(kLanes1, kOld, {"simd-math.inverse-normal-lanes-1"}));
    return in;
  };
  // A met row at one lane beside the summary's missed row.
  DocsInputs one = with_one_lane();
  one.benchmarks =
      swapped(one.benchmarks, "the stretch, missed.", "the stretch, missed; 47 at one lane, met.");
  one.verdicts += "RNG-4,linux-zen1,47 at one lane,met,files," + run_files({kLanes1}) + ",,,,\n";
  quote(one, "RNG-4,linux-zen1,47 at one lane", "47 at one lane, met");
  expect_refused(one, at + "the row (47 at one lane) says met:" + rule);
  // The stretch on a narrower lane count than the run's widest.
  DocsInputs narrow = with_one_lane();
  narrow.verdicts = swapped(narrow.verdicts, "stretch,missed,files," + run_files({kLanes}),
                            "stretch,missed,files," + run_files({kLanes1}));
  expect_refused(narrow, at + "the row (stretch) says missed:" + rule);
  // The widest lanes' file under a condition that is not the stretch's.
  DocsInputs named = summary_inputs("missed", both);
  named.verdicts =
      swapped(named.verdicts, "RNG-4,linux-zen1,stretch,", "RNG-4,linux-zen1,the stretch,");
  quote(named, "RNG-4,linux-zen1,stretch", "");
  quote(named, "RNG-4,linux-zen1,the stretch", "the stretch, missed");
  expect_refused(named, at + "the row (the stretch) says missed:" + rule);
  // Two stretch rows.
  DocsInputs two = summary_inputs("missed", both);
  two.verdicts += "RNG-4,linux-zen1,stretch missed,missed,files," + run_files({kLanes}) + ",,,,\n";
  quote(two, "RNG-4,linux-zen1,stretch missed", "the stretch, missed");
  expect_refused(
      two, at + "two stretch rows on the widest lanes' file simd-math-inverse-normal-lanes-4");
}

// A split or marked row of a target the summary judges prints met or missed in its runs: refused.
TEST(RunSummary, ASplitOrMarkedRowOfATargetTheSummaryJudgesIsRefused) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  state(in.benchmarks, "RNG-4", "on `linux-zen1`: 40.0 cycles, met, marked; not counted.");
  // It cites no file of the run: one that did would be refused for its runs cells first.
  in.verdicts +=
      "RNG-4,linux-zen1,plain,marked,files," + run_files({"a.txt"}) + ",,,met 40.0,twice\n";
  expect_refused(in,
                 "results/verdicts.csv: RNG-4 on linux-zen1: the row (plain) is marked, whose "
                 "runs print met or missed");
}

// RNG-1 (the philox kernel, no condition) is held as RNG-4 is: each summary state.
DocsInputs rng1_inputs(std::string_view summary, std::string_view word) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks += "\n### RNG-1: philox\n";
  if (word != "waiting") {
    state(in.benchmarks, "RNG-1", "on `linux-zen1`: " + std::string(word) + ".");
  }
  in.files.push_back(corrected_file(kPhiloxNovec, kOld, {"simd-math.philox-novec"}));
  in.files.push_back(corrected_file(kPhiloxPlain, kOld, {"simd-math.philox-plain"}));
  if (word == "waiting") {
    in.benchmarks += "- Waiting on `linux-zen1` for RNG-1.\n";
    in.verdicts += "RNG-1,linux-zen1,,waiting,pending,,,,,\n";
  } else {
    in.verdicts += "RNG-1,linux-zen1,," + std::string(word) + ",files," +
                   run_files({kPhiloxNovec, kPhiloxPlain}) + ",,,,\n";
    quote(in, "RNG-1,linux-zen1,", word);
  }
  in.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", testing::kCommit, "", summary);
  return in;
}

TEST(RunSummary, RngOneIsHeldToTheSummaryAsRngFourIs) {
  for (const std::string_view word : {"met", "missed"}) {
    const auto docs = render_docs(rng1_inputs(word, word));
    ASSERT_TRUE(docs.has_value()) << docs.error();
    EXPECT_TRUE(has(docs->results_md,
                    "novec 3.1 cycles/byte (its loop not vectorised, the generator inlined into "
                    "it, its straight-line sites: `h` at `philox.hpp:7`), plain 1.2 cycles/byte "
                    "(its loop vectorised 4 wide, the generator inlined into it, no straight-line "
                    "site)"))
        << docs->results_md;
  }
  const std::string at = "results/verdicts.csv: RNG-1 on linux-zen1: ";
  expect_refused(rng1_inputs("missed", "met"), at + "the row says met, and the summary");
  const std::string why = "not judged by registered run 5's summary ([simd-rerun-summary.txt](" +
                          std::string(kSummary) + ")): ";
  const auto withdrawn = render_docs(rng1_inputs("not-judged-withdrawn", "waiting"));
  ASSERT_TRUE(withdrawn.has_value()) << withdrawn.error();
  EXPECT_TRUE(has(withdrawn->results_md, why + "the step `simd-math-philox-novec` was withdrawn"))
      << withdrawn->results_md;
  const auto unrecorded = render_docs(rng1_inputs("not-judged-no-record", "waiting"));
  ASSERT_TRUE(unrecorded.has_value()) << unrecorded.error();
  EXPECT_TRUE(has(unrecorded->results_md,
                  why + "the host has no vectorisation record of its measured build"))
      << unrecorded->results_md;
  expect_refused(rng1_inputs("not-judged-no-record", "met"),
                 at + "the summary does not judge it (not-judged-no-record), and its row says met");
}

// The judged row's figures give each loop's line of the compiler's record in words, from the
// summary's copy, beside a link to the record the summary names, which the records' folder
// sentence counts as read; that record is in the host's records/ and of its binary, and a summary
// that judges without its loops' lines is refused.
TEST(RunSummary, TheJudgedRowGivesItsLoopsLinesOfTheLinkedRecord) {
  const std::string both = run_files({kNovec, kPlain});
  const auto with_loops = [&both](const std::string& loops) {
    DocsInputs in = summary_inputs("missed", both);
    in.run_records[std::string(kSummary)] =
        summary_text("missed", "linux-zen1", testing::kCommit, "", "", "48.3", loops);
    return in;
  };
  DocsInputs read = with_loops(loop_tables());
  read.folders_table += "records,the run's records,docs/R.md\n";
  read.folders.push_back({.host_dir = "linux-zen1", .name = "records", .files = 3});
  const auto docs = render_docs(read);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  // The summary's figures are counted on a row of their own, as copied, and the page says that
  // the tool takes them as written.
  const std::string& page = docs->results_md;
  const std::size_t from = page.find("registered run 5's summary ([");
  ASSERT_NE(from, std::string::npos) << page;
  const auto copied = std::ranges::find(
      docs->inventory, "registered run 5's figures, copied from each host's summary",
      &InventoryRow::kind);
  ASSERT_NE(copied, docs->inventory.end());
  // Beside them, the loops' lines after the rows' names in the table.
  std::size_t in_table = 0;
  for (const std::string_view row : {"novec, ", "plain, "}) {
    const std::string name = "| simd-math.inverse-normal-" + std::string(row);
    ASSERT_TRUE(has(page, name)) << page;
    const std::size_t at = page.find(name) + name.size();
    in_table += count_numbers(page.substr(at, page.find(" |", at) - at));
  }
  EXPECT_EQ(copied->numbers,
            count_numbers(page.substr(from, page.find(" |\n", from) - from)) + in_table);
  EXPECT_TRUE(copied->by.contains("this tool recomputes none of them")) << copied->by;
  EXPECT_TRUE(has(page,
                  "the figures and verdicts of a host's summary of registered run 5, which it "
                  "takes as written"))
      << page;
  EXPECT_TRUE(has(docs->results_md, "[simd-vectorisation-1.txt](" + std::string(kLoopRecord) +
                                        "), for the lines of the timed loops and of the scalar "
                                        "pricer beside the run's rows, as the summary copies "
                                        "them"))
      << docs->results_md;
  const auto part = render_docs(
      with_loops(loop_tables(swapped(std::string(kLoopLines), "inverse-normal-plain yes 4 no",
                                     "inverse-normal-plain in_part 4 none"))));
  ASSERT_TRUE(part.has_value()) << part.error();
  EXPECT_TRUE(has(part->results_md,
                  "plain 48.3 cycles (its loop vectorised in part, up to 4 wide, the kernel called "
                  "through a pointer, its straight-line sites"))
      << part->results_md;

  const std::string at = "results/linux-zen1/records/simd-rerun-summary.txt: ";
  expect_refused(with_loops(loop_tables(swapped(std::string(kLoopLines), "inverse-normal-novec no",
                                                "inverse-normal-novec maybe"))),
                 at + "rerun_record, inverse-normal-novec: vectorised is maybe");
  expect_refused(
      with_loops(loop_tables(swapped(std::string(kLoopLines), "inverse-normal-novec no 1 no",
                                     "inverse-normal-novec no 1 half"))),
      at + "rerun_record, inverse-normal-novec: inlined is half");
  expect_refused(with_loops(loop_tables(
                     swapped(std::string(kLoopLines), "row inverse-normal-novec", "row other"))),
                 at + "no cell vectorised of row inverse-normal-novec in rerun_record");
  expect_refused(
      with_loops(loop_tables(kLoopLines, swapped(std::string(kLoopSites),
                                                 "row inverse-normal-novec.0", "row other.0"))),
      at + "no row inverse-normal-novec.<n> in rerun_record_slp");
  expect_refused(with_loops(""), at + "no cell file of row record in rerun_record_status");
  DocsInputs absent = with_loops(loop_tables());
  absent.run_records.erase(std::string(kLoopRecord));
  expect_refused(absent, at + "it names the compiler's record simd-vectorisation-1.txt, which is "
                              "not in results/linux-zen1/records/");
  DocsInputs other = with_loops(loop_tables());
  other.run_records[std::string(kLoopRecord)] = loop_record_text(kSecondBinary);
  expect_refused(other, std::string(kLoopRecord) +
                            " is not the compiler's record of linux-zen1's measured binary");

  // The plain step withdrawn: "plain withdrawn" with the step record's reason, not judged, no
  // figure of plain, and plain's loop line from the compiler's record, which is of the build and
  // made whether or not the step ran; no time of that build was measured.
  DocsInputs withdrawn = summary_inputs("missed", run_files({kNovec}));
  withdrawn.files.erase(std::ranges::find(withdrawn.files, std::string(kPlain), &DocsFile::name));
  withdrawn.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
      "row simd-math-inverse-normal-novec ran none\n"
      "row simd-math-inverse-normal-plain withdrawn cpu5-busy\n"
      "row simd-math-inverse-normal-lanes-4 ran none\n");
  withdrawn.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", testing::kCommit, "", "", "none");
  const auto alone = render_docs(withdrawn);
  ASSERT_TRUE(alone.has_value()) << alone.error();
  EXPECT_TRUE(
      has(alone->results_md,
          "no straight-line site), plain withdrawn (cpu5-busy), not judged: no time of "
          "that build was measured on this host; the compiler's record of the build, "
          "made whether or not the step ran, gives its line: its loop vectorised 4 wide, "
          "the kernel not wholly inlined: `aadp::math::inverse_normal_detail::SelectForm`, "
          "`g` called out of line, its straight-line sites: `f` at `inverse_normal.hpp:40`, "
          "`g` at `inverse_normal.hpp:52` |\n"))
      << alone->results_md;
  EXPECT_FALSE(has(alone->results_md, "48.3")) << alone->results_md;
  EXPECT_TRUE(has(alone->results_md,
                  "Where a judged row's plain step was withdrawn, the row gives the step record's "
                  "reason and \"not judged\", says that no time of the plain build was measured "
                  "on the host, and gives plain's loop line from the compiler's record of the "
                  "plain build, which is made whether or not the step ran; a summary whose copy "
                  "of that record holds no line for that loop is refused. "))
      << alone->results_md;
  // With no line for plain's loop in the summary's copy of the record: refused, not printed
  // without it.
  DocsInputs unlined = withdrawn;
  unlined.run_records[std::string(kSummary)] = summary_text(
      "missed", "linux-zen1", testing::kCommit, "", "", "none",
      loop_tables(swapped(std::string(kLoopLines), "row inverse-normal-plain", "row other")));
  expect_refused(unlined,
                 "results/linux-zen1/records/simd-rerun-summary.txt: no cell vectorised "
                 "of row inverse-normal-plain in rerun_record");
  // Plain given no figure while the step record does not name its step withdrawn: refused.
  DocsInputs unnamed = withdrawn;
  unnamed.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
      "row simd-math-inverse-normal-novec ran none\n"
      "row simd-math-inverse-normal-plain ran none\n"
      "row simd-math-inverse-normal-lanes-4 ran none\n");
  expect_refused(unnamed,
                 "results/linux-zen1/records/simd-rerun-summary.txt: rerun_verdicts, "
                 "RNG-4: plain gives no figure, and no step record of the host names "
                 "the step simd-math-inverse-normal-plain withdrawn");
}

// A row citing a file of the run holds words only in its note; the figures beside it are the
// summary's.
TEST(RunSummary, ANoteOnARowCitingTheRunHoldsNoFigure) {
  const std::string both = run_files({kNovec, kPlain});
  const std::string lanes = "linux-zen1/" + std::string(kLanes) + ",,,,";
  DocsInputs figure = summary_inputs("missed", both);
  figure.verdicts = swapped(figure.verdicts, lanes, lanes + "missed by 50 cycles");
  expect_refused(figure,
                 "results/verdicts.csv: RNG-4 on linux-zen1 (stretch): its note holds a "
                 "figure, and it cites " +
                     std::string(kLanes) + ", a file of registered run 5");
  DocsInputs words = summary_inputs("missed", both);
  words.verdicts = swapped(words.verdicts, lanes, lanes + "in double against single precision");
  // A row citing no file of the run may hold figures in its note.
  const std::string other = "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,,,,";
  words.verdicts = swapped(words.verdicts, other, other + "at 2 seeds");
  const auto docs = render_docs(words);
  EXPECT_TRUE(docs.has_value()) << docs.error();
}

// No figure of the run by hand: a row citing a file of the run has empty withdrawn and rerun cells,
// and on a host with its summary the judged row's note holds no number while it waits too.
TEST(RunSummary, NoFigureOfTheRunReachesARowByHand) {
  const std::string both = run_files({kNovec, kPlain});
  const std::string at = "results/verdicts.csv: RNG-4 on linux-zen1 (47 scalar): ";
  // A figure in the runs cells of the judged row, which cites the run's files.
  DocsInputs runs = summary_inputs("missed", both);
  const std::string judged = "47 scalar,missed,files," + both + ",,,,";
  runs.verdicts = swapped(runs.verdicts, judged,
                          "47 scalar,missed,files," + both + ",,missed 55.0,missed 55.0,");
  expect_refused(runs, at + "it cites " + std::string(kNovec) +
                           ", a file of registered run 5, and its withdrawn or rerun cell is not "
                           "empty");
  // The judged row waiting, citing no file, with a figure in its note.
  DocsInputs waiting = summary_inputs("not-judged-withdrawn", run_files({kPlain}), "waiting");
  waiting.files.erase(std::ranges::find(waiting.files, std::string(kNovec), &DocsFile::name));
  waiting.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
      "row simd-math-inverse-normal-novec withdrawn cpu5-busy\n"
      "row simd-math-inverse-normal-plain ran none\nrow simd-math-inverse-normal-lanes-4 ran "
      "none\n");
  const auto in_words = render_docs(waiting);
  ASSERT_TRUE(in_words.has_value()) << in_words.error();
  waiting.verdicts = swapped(waiting.verdicts, "47 scalar,waiting,pending,,,,,\n",
                             "47 scalar,waiting,pending,,,,,plain 50.1 cycles\n");
  expect_refused(waiting, at + "its note holds a figure, and it is the row registered run 5's "
                               "summary judges on a host with its summary");
}

// SIMD-1's row citing a file of the run carries the summary's ratios, a kernel's the summary
// does not judge with its mark and reason, and the pricing ratio as built alone where the
// second build's rows are not published; a summary without SIMD-1's tables is refused.
TEST(RunSummary, SimdOnesRowCitingTheRunCarriesTheSummarysRatios) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks += "\n### SIMD-1: lanes\n";
  state(in.benchmarks, "SIMD-1", "on `linux-zen1`: no efficiency claimed.");
  in.verdicts +=
      "SIMD-1,linux-zen1,no efficiency claimed,none,files," + run_files({kNovec}) + ",,,,\n";
  // The workload's first build, and no file of its second.
  in.files.push_back(
      corrected_file("p1.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1"}));
  in.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", testing::kCommit, kSimd1Tables);
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "registered run 5's summary ([simd-rerun-summary.txt](" + std::string(kSummary) +
                      ")), each over the widest lanes: exp: novec 2.1, plain not given (the plain "
                      "loop is not vectorised), one lane 1.2; log: novec not judged "
                      "(not-judged-withdrawn: cpu5-busy), plain not judged (not-judged-withdrawn: "
                      "cpu5-busy), one lane not judged (not-judged-withdrawn: cpu5-busy); "
                      "simd-european: the scalar as built 2.39 alone (the second build's rows "
                      "are not published: no file of it is in the tree), one lane 1.1 |\n"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "not-judged: ")) << docs->results_md;
  in.run_records[std::string(kSummary)] = summary_text("missed");
  expect_refused(in, std::string(kSummary) + ": no table rerun_simd1 and rerun_simd1_pricing");
}

// SIMD-1's pricing ratio as built stands alone with the page's own why where the page does not
// publish the second build's rows; where it publishes them, the ratio over the scalar with the
// vectorisers off is given, or said not given when that workload's step was withdrawn. A summary
// that gives that ratio over rows the page does not publish, or does not judge it for its unit
// record's reason over rows the page publishes, is refused.
TEST(RunSummary, SimdOnesPricingRatioFollowsWhetherThePagePublishesTheSecondBuild) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks += "\n### SIMD-1: lanes\n";
  state(in.benchmarks, "SIMD-1", "on `linux-zen1`: no efficiency claimed.");
  in.verdicts +=
      "SIMD-1,linux-zen1,no efficiency claimed,none,files," + run_files({kNovec}) + ",,,,\n";
  in.files.push_back(
      corrected_file("p1.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1"}));
  in.files.push_back(corrected_file("p2.txt", kNew, {"simd-european.scalar"}, kSecondFlags));
  in.run_records[std::string(kUnitRecord)] =
      unit_record_text("row loop-1 aadp::pricer::RunBatches draws.hpp:39 4\n");
  const std::string summary = summary_text("missed", "linux-zen1", testing::kCommit, kSimd1Tables);
  const auto pricing = [&summary](std::string_view row) {
    return swapped(summary, "row simd-european 2.39 not-judged 1.1 unit-loop\n", row);
  };
  const auto expect_part = [](const DocsInputs& inputs, std::string_view part) {
    const auto docs = render_docs(inputs);
    ASSERT_TRUE(docs.has_value()) << docs.error();
    EXPECT_TRUE(has(docs->results_md, "; simd-european: " + std::string(part) + " |\n"))
        << docs->results_md;
  };
  const std::string at = std::string(kSummary) + ": rerun_simd1_pricing, simd-european: ";
  const std::string why =
      "the compiler's record of its pricer unit ([unit-vectorisation-pricer-1.txt](results/"
      "linux-zen1/records/unit-vectorisation-pricer-1.txt)) shows a vectorised loop: "
      "`aadp::pricer::RunBatches` at draws.hpp:39, 4 lanes; no straight-line packing";
  in.run_records[std::string(kSummary)] =
      pricing("row simd-european 2.39 not-judged 1.1 record-shows-a-vectorised-loop\n");
  expect_part(in, "the scalar as built 2.39 alone (the second build's rows are not published: " +
                      why + "), one lane 1.1");
  // A workload withdrawn in the first build: over withheld rows, a number in the ratio over the
  // scalar with the vectorisers off is refused, and a mark keeps its words.
  in.run_records[std::string(kSummary)] =
      pricing("row simd-european not-judged-withdrawn 2.6 not-judged-withdrawn cpu5-busy\n");
  expect_refused(in, at +
                         "the ratio over the scalar with the vectorisers off is 2.6, a figure of "
                         "the second build's rows, which are not published: " +
                         why);
  in.run_records[std::string(kSummary)] = pricing(
      "row simd-european not-judged-withdrawn not-judged-withdrawn not-judged-withdrawn "
      "cpu5-busy\n");
  expect_part(in,
              "the scalar as built not judged (not-judged-withdrawn: cpu5-busy), the scalar "
              "with the vectorisers off (two binaries of one commit) not judged "
              "(not-judged-withdrawn: cpu5-busy), one lane not judged (not-judged-withdrawn: "
              "cpu5-busy)");
  in.run_records[std::string(kSummary)] =
      pricing("row simd-european 2.39 not-judged 1.1 record-shows-a-vectorised-loop\n");
  // The page says what the check holds of it, and that it does not read the summary's reason.
  const auto words = render_docs(in);
  ASSERT_TRUE(words.has_value()) << words.error();
  EXPECT_TRUE(
      has(words->results_md,
          "there the ratio over the first build's scalar stands alone with the page's why, "
          "and the summary does "
          "not give that ratio as a number, nor, where the page publishes those rows, leave "
          "it unjudged for the record of the second build's pricer unit"))
      << words->results_md;
  EXPECT_TRUE(has(words->results_md,
                  "and the summary's reason for not judging the ratio over the second build's rows "
                  "where the page gives its own why"))
      << words->results_md;
  in.run_records[std::string(kSummary)] = pricing("row simd-european 2.39 2.6 1.1 none\n");
  expect_refused(in, at +
                         "the ratio over the scalar with the vectorisers off is 2.6, a figure of "
                         "the second build's rows, which are not published: " +
                         why);
  in.run_records[std::string(kUnitRecord)] = unit_record_text();
  expect_part(in,
              "the scalar as built 2.39, the scalar with the vectorisers off (two binaries of "
              "one commit) 2.6, one lane 1.1");
  in.run_records[std::string(kSummary)] =
      pricing("row simd-european 2.39 not-judged 1.1 withdrawn\n");
  expect_part(in,
              "the scalar as built 2.39, the scalar with the vectorisers off not given (its "
              "step was withdrawn), one lane 1.1");
  in.run_records[std::string(kSummary)] =
      pricing("row simd-european 2.39 not-judged 1.1 record-shows-a-vectorised-loop\n");
  expect_refused(in, at + "the ratio over the scalar with the vectorisers off is not judged "
                          "(record-shows-a-vectorised-loop), and the second build's rows are "
                          "published");
}

// The number of the first line of `text` that holds `part`, from 1.
std::size_t line_number(std::string_view text, std::string_view part) {
  return static_cast<std::size_t>(std::ranges::count(text.substr(0, text.find(part)), '\n')) + 1;
}

// A summary's tables of the unchanged rows and of the margins: the widest lanes' cycles outside
// their band, or not, and its stretch against 9.
std::string margin_tables(std::string_view result = "outside", std::string_view side = "missed") {
  return record_table("rerun_unchanged",
                      "column figure text none\ncolumn difference text none\n"
                      "column band text none\ncolumn result text none\n",
                      "row simd-math-inverse-normal-lanes-4.cycles cycles -0.0512 0.03 " +
                          std::string(result) + "\n") +
         record_table("rerun_margins",
                      "column unit text none\ncolumn measured text none\ncolumn bar text none\n"
                      "column side text none\ncolumn gap text none\ncolumn times text none\n"
                      "column row text none\ncolumn file text none\n",
                      "row RNG-4.stretch cycles/value 59.2 9 " + std::string(side) +
                          " 50.2 6.58 simd-math-inverse-normal-lanes-4.cycles " +
                          std::string(kLanes) + "\n");
}

constexpr std::string_view kStretchSaid =
    "the stretch, missed by 6.58 times, 59.2 cycles against 9";
constexpr std::string_view kBandSaid =
    ", its cycles a fraction 0.0512 below those published before, outside the band of 0.03";

// summary_inputs() with margin_tables(), RNG-4's stretch stated as `said` and quoted as `quoted`,
// 59.2 read from the margins, and `rows` more of results/benchmarks-figures.csv.
DocsInputs margin_inputs(std::string_view said, std::string_view quoted, std::string_view rows,
                         const std::string& tables = margin_tables()) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks = swapped(in.benchmarks, "the stretch, missed", said);
  quote(in, "RNG-4,linux-zen1,stretch", quoted);
  in.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", testing::kCommit, tables);
  in.figure_files[std::string(kSummary)] = in.run_records[std::string(kSummary)];
  literal_figures(in, "47 scalar, missed", {"6.58", "9", "0.0512", "0.03", "0.58"});
  const std::string csv = in.benchmarks_figures.value_or("");
  // A literal of a number the line does not give is refused: keep those it gives.
  std::string kept;
  for (std::size_t at = 0; at < csv.size();) {
    const std::size_t end = csv.find('\n', at) + 1;
    const std::string row = csv.substr(at, end - at);
    const bool unsaid = (row.contains(",0.0512,literal") && !said.contains("0.0512")) ||
                        (row.contains(",0.03,literal") && !said.contains("0.03")) ||
                        (row.contains(",0.58,literal") && !said.contains(" 0.58")) ||
                        (row.contains(",9,literal") && !said.contains("against 9"));
    kept += unsaid ? "" : row;
    at = end;
  }
  const std::string line = std::to_string(line_number(in.benchmarks, "47 scalar, missed"));
  kept += "BENCHMARKS.md," + line + ",59.2,cell," + std::string(kSummary) +
          ",rerun_margins;RNG-4.stretch;measured\n";
  std::string more(rows);
  for (std::size_t at = more.find("<line>"); at != std::string::npos; at = more.find("<line>")) {
    more.replace(at, 6, line);
  }
  in.benchmarks_figures = kept + more;
  return in;
}

const std::string kBandRow = "BENCHMARKS.md,<line>,0.0512,cell," + std::string(kSummary) +
                             ",rerun_unchanged;simd-math-inverse-normal-lanes-4.cycles;"
                             "difference\n";

// A row of the summary's margins stands beside the verdict row of its target and condition, its
// figure and bar in one unit with the size; the row's quotes give all three, and its word is the
// margin's side.
TEST(RunSummary, AMarginStandsBesideItsRowAndItsQuotesGiveTheFigureTheBarAndTheSize) {
  const std::string said = std::string(kStretchSaid) + std::string(kBandSaid);
  const auto docs = render_docs(margin_inputs(said, kStretchSaid, kBandRow));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "registered run 5's summary ([simd-rerun-summary.txt](" + std::string(kSummary) +
                      ")): 59.2 cycles/value against the bar's 9, missed by 50.2, 6.58 times "
                      "(simd-math-inverse-normal-lanes-4 outside its band: its cycles a fraction "
                      "0.0512 below those published before, the band 0.03) |\n"))
      << docs->results_md;
  // A quote that leaves the size out, though its sentence gives it.
  const std::string_view unsized_quote = "the stretch, missed by 6.58 times";
  expect_refused(margin_inputs(said, unsized_quote, kBandRow),
                 "rerun_margins, RNG-4.stretch: its measured, 59.2, is in no quote of the row in "
                 "results/stated.csv");
  expect_refused(margin_inputs(said, kStretchSaid, kBandRow, margin_tables("outside", "met")),
                 "rerun_margins, RNG-4.stretch: its side is met, and its row says missed");
}

// A row whose code did not change and whose figure fell outside its band says so after its name
// and on the line of BENCHMARKS.md that reads it, with the difference, its direction and the band,
// whichever way it fell; a row inside its band says nothing.
TEST(RunSummary, AFigureOutsideItsBandIsMarkedWhereItIsRead) {
  const std::string said = std::string(kStretchSaid) + std::string(kBandSaid);
  const auto docs = render_docs(margin_inputs(said, kStretchSaid, kBandRow));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "| simd-math.inverse-normal-lanes-4, outside its band: its cycles a fraction "
                  "0.0512 below those published before, the band 0.03 |"))
      << docs->results_md;
  const std::string why =
      "59.2 reads simd-math-inverse-normal-lanes-4.cycles, which is 0.0512 below the figure "
      "published before, outside its band of 0.03, and line ";
  expect_refused(margin_inputs(kStretchSaid, kStretchSaid, ""), why);
  // Said the wrong way round, or as a literal that no check reads.
  const std::string above = swapped(said, "0.0512 below", "0.0512 above");
  expect_refused(margin_inputs(above, kStretchSaid, kBandRow), why);
  expect_refused(margin_inputs(said, kStretchSaid, ""), why);
  const auto inside =
      render_docs(margin_inputs(kStretchSaid, kStretchSaid, "", margin_tables("inside")));
  ASSERT_TRUE(inside.has_value()) << inside.error();
  EXPECT_FALSE(has(inside->results_md, "outside its band: its")) << inside->results_md;
}

// A per-kernel row's time outside its band stands with its clocks and its cycles, which give it; a
// summary whose clocks do not give the difference it states is refused.
TEST(RunSummary, ATimeOutsideItsBandStandsWithTheClockAndTheCyclesThatGiveIt) {
  const std::string said = std::string(kStretchSaid) + std::string(kBandSaid);
  const auto with_time = [&said](const std::string& difference) {
    std::string tables = margin_tables();
    const std::string cycles = "row simd-math-inverse-normal-lanes-4.cycles ";
    tables.insert(tables.find(cycles), "row simd-math-inverse-normal-lanes-4.time time " +
                                           difference + " 0.03 outside\n");
    tables += record_table("rerun_clocks", "column published text GHz\ncolumn new text GHz\n",
                           "row simd-math-inverse-normal-lanes-4 1.6 3.583\n");
    return margin_inputs(said, kStretchSaid, kBandRow, tables);
  };
  const auto docs = render_docs(with_time("-0.5763"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "its time a fraction 0.5763 below the one published before, the band 0.03, which "
                  "its clock (3.583 against 1.6 GHz) and its cycles together give: 0.9488 x 1.6 / "
                  "3.583 = 0.424 of the time before"))
      << docs->results_md;
  expect_refused(with_time("-0.5299"),
                 "rerun_clocks, simd-math-inverse-normal-lanes-4: its clocks and its cycles do not "
                 "give its time's difference, -0.5299");
}

// Each row named by a scalar form stands with its loop's line of the compiler's record, and a
// pricing row as built with the pricer's; a summary that names a record without such a line is
// refused.
TEST(RunSummary, EveryScalarFormRowStandsWithItsLineOfTheRecord) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.files.push_back(
      corrected_file("p1.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1"}));
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(
      has(page,
          "| simd-math.inverse-normal-novec, its loop not vectorised, the kernel not wholly "
          "inlined: `aadp::math::inverse_normal_detail::SelectForm` called out of line, no "
          "straight-line site |"))
      << page;
  EXPECT_TRUE(has(page,
                  "| simd-european.scalar, as built; the pricer's unit has loops vectorised: `f` "
                  "at `draws.hpp:39` 4 wide, `g` at `runner.hpp:103` 4 wide |"))
      << page;
  EXPECT_TRUE(has(page, "| simd-european.lanes-1 |")) << page;
  EXPECT_TRUE(has(page,
                  "stands with its loop's line of the compiler's record of the first build "
                  "([simd-vectorisation-1.txt](" +
                      std::string(kLoopRecord) + "))"))
      << page;
  const auto with_pricer = [&in](std::string_view pricer) {
    DocsInputs other = in;
    other.run_records[std::string(kSummary)] =
        summary_text("missed", "linux-zen1", testing::kCommit, "", "", "48.3",
                     loop_tables(kLoopLines, kLoopSites, pricer));
    return other;
  };
  const auto none = render_docs(with_pricer("row as-built.none none none 0\n"));
  ASSERT_TRUE(none.has_value()) << none.error();
  EXPECT_TRUE(has(none->results_md,
                  "| simd-european.scalar, as built; the pricer's unit has no vectorised loop |"))
      << none->results_md;
  expect_refused(with_pricer("row vectorisers-off.none none none 0\n"),
                 std::string(kSummary) +
                     ": p1.txt, row simd-european.scalar: no row as-built.<loop> in "
                     "rerun_record_pricer");
  DocsInputs unlined = in;
  unlined.files.push_back(
      corrected_file("simd-math-exp-novec-20260102T030407Z.txt", kOld, {"simd-math.exp-novec"}));
  expect_refused(unlined, "row simd-math.exp-novec: ");
}

// A target judged on one condition of a host and waiting on another stands under both counts, and
// both the README's line and the page's say so.
TEST(RunSummary, ATargetCountedAndWaitingIsSaidToBeUnderBoth) {
  DocsInputs in = summary_inputs("not-judged-withdrawn", run_files({kPlain}), "waiting");
  in.files.erase(std::ranges::find(in.files, std::string(kNovec), &DocsFile::name));
  in.run_records["results/linux-zen1/records/simd-rerun-steps-1.txt"] = run_step_record(
      "row simd-math-inverse-normal-novec withdrawn cpu5-busy\n"
      "row simd-math-inverse-normal-plain ran none\nrow simd-math-inverse-normal-lanes-4 ran "
      "none\n");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(
      has(docs->counts, "1 waiting, 1 of which is also counted as missed, on another condition"))
      << docs->counts;
  EXPECT_TRUE(has(docs->results_md, " Also counted above, on another condition: RNG-4 as missed."))
      << docs->results_md;
}

// --- BENCHMARKS.md's figures of registered run 5 (results/benchmarks-figures.csv) ---

// summary_inputs() with a figure of the run on RNG-4's line, the summary among the files a figure
// may read, and `rows` (each "<line>" the line's number) as results/benchmarks-figures.csv.
DocsInputs figure_inputs(std::string_view rows) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks =
      swapped(in.benchmarks, "47 scalar, missed;", "47 scalar, missed at 52.1 cycles a value;");
  in.figure_files[std::string(kSummary)] = in.run_records[std::string(kSummary)];
  const std::string line = std::to_string(line_number(in.benchmarks, "at 52.1 cycles"));
  std::string csv = "page,line,text,kind,file,cells\n" + std::string(rows);
  for (std::size_t at = csv.find("<line>"); at != std::string::npos; at = csv.find("<line>")) {
    csv.replace(at, 6, line);
  }
  in.benchmarks_figures = csv;
  return in;
}

constexpr std::string_view kBarRow = "BENCHMARKS.md,<line>,47,literal,,the target's bar\n";

std::size_t inventory_numbers(const std::vector<InventoryRow>& rows, std::string_view kind) {
  const auto row = std::ranges::find(rows, kind, &InventoryRow::kind);
  return row == rows.end() ? 0 : row->numbers;
}

// Each number of a line stating a row that cites the run is in a row of the table: read as written
// from the file it names, or a literal with its reason, counted as held by none, apart from the
// generated pages' numbers.
TEST(BenchmarksFigures, EveryFigureOfTheRunOnItsLinesIsReadOrALiteral) {
  const std::string summary(kSummary);
  const auto docs =
      render_docs(figure_inputs(std::string(kBarRow) + "BENCHMARKS.md,<line>,52.1,cell," + summary +
                                ",rerun_verdicts;RNG-4;novec\n"));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_EQ(
      inventory_numbers(docs->hand_inventory,
                        "BENCHMARKS.md's figures of registered run 5, read from results files"),
      1U);
  EXPECT_EQ(inventory_numbers(docs->hand_inventory,
                              "BENCHMARKS.md's figures of registered run 5, given as literals"),
            1U);
  // The generated pages' rows and totals count the generated pages only.
  std::size_t all = 0;
  std::size_t held = 0;
  for (const InventoryRow& row : docs->inventory) {
    EXPECT_FALSE(row.kind.starts_with("BENCHMARKS.md")) << row.kind;
    all += row.numbers;
    held += row.held ? row.numbers : 0;
  }
  EXPECT_EQ(all, count_numbers(docs->headline) + count_numbers(docs->fault_count) +
                     count_numbers(docs->results_md));
  EXPECT_TRUE(has(docs->results_md, "Held by a check: " + std::to_string(held) +
                                        "; held by none: " + std::to_string(all - held) + ".\n"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "\nOn BENCHMARKS.md's covered lines, read from a file: 1; given as literals, "
                  "held by none: 1.\n"))
      << docs->results_md;
  // What the table and the note rule do not hold, the page's list of what it does not read says.
  for (const std::string_view unread :
       {"so neither a line of a covered section that names no host, nor a paragraph line or a "
        "table row there that names one, nor any text outside those sections; ",
        "the reason a `literal` row of that table gives, which it does not judge",
        "whether the file a read row of that table names is the file its sentence is about",
        "a figure of registered run 5 written in words, since the check counts numbers in digits",
        "a figure of the run in the note of a row that cites no file of the run, but for the row "
        "a summary judges on a host with its summary; "}) {
    EXPECT_TRUE(has(docs->results_md, unread)) << unread;
  }

  const DocsInputs in = figure_inputs(kBarRow);
  const std::string line = std::to_string(line_number(in.benchmarks, "at 52.1 cycles"));
  expect_refused(in, "BENCHMARKS.md: line " + line +
                         ": 52.1 is in no row of results/benchmarks-figures.csv for that line");
  expect_refused(
      figure_inputs(std::string(kBarRow) + "BENCHMARKS.md,<line>,52.1,cell," + summary +
                    ",rerun_verdicts;RNG-4;plain\n"),
      "results/benchmarks-figures.csv: line 3: 52.1 is written, and " + summary + " gives 48.3");
  expect_refused(
      figure_inputs(std::string(kBarRow) + "BENCHMARKS.md,<line>,52.1,cell," + summary +
                    ",rerun_verdicts;RNG-4;novec\nBENCHMARKS.md,<line>,99.9,literal,,a\n"),
      "results/benchmarks-figures.csv: line 4: \"99.9\" is not on line " + line +
          " of BENCHMARKS.md");
  DocsInputs absent = figure_inputs(kBarRow);
  absent.benchmarks_figures.reset();
  expect_refused(absent,
                 "results/benchmarks-figures.csv is missing, and RNG-4 on linux-zen1 "
                 "cites a file of registered run 5");
}

// A host folder's line names a file that a row of results/benchmarks-figures.csv reads, with the
// rows that read it, after what else reads it.
TEST(FolderLines, AFoldersLineNamesTheFilesBenchmarksFiguresRead) {
  DocsInputs in = figure_inputs(std::string(kBarRow) + "BENCHMARKS.md,<line>,52.1,cell," +
                                std::string(kSummary) + ",rerun_verdicts;RNG-4;novec\n");
  in.folders_table += "records,the run's records,docs/R.md\n";
  in.folders.push_back({.host_dir = "linux-zen1", .name = "records", .files = 4});
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::size_t from =
      docs->results_md.find("[simd-rerun-summary.txt](" + std::string(kSummary) + "), for ");
  ASSERT_NE(from, std::string::npos) << docs->results_md;
  const std::string read = docs->results_md.substr(from, docs->results_md.find('\n', from) - from);
  EXPECT_TRUE(has(read, ", and 1 figure of [BENCHMARKS.md](BENCHMARKS.md); ")) << read;
}

// A row of results/benchmarks-figures.csv that names a file under a replaced/ folder is refused,
// though the file is among those a figure may read: no figure is read from a file there.
TEST(BenchmarksFigures, ARowReadingAReplacedFileIsRefused) {
  const std::string moved = "results/linux-zen1/replaced/simd-rerun-summary.txt";
  DocsInputs in = figure_inputs(std::string(kBarRow) + "BENCHMARKS.md,<line>,52.1,cell," + moved +
                                ",rerun_verdicts;RNG-4;novec\n");
  in.figure_files[moved] = in.figure_files[std::string(kSummary)];
  expect_refused(in, moved +
                         " lies under a replaced/ folder, and no figure is read from a file "
                         "there");
}

// On a host with its summary the sections of RNG-4 and RNG-1 are covered whether or not a row
// cites a file of the run: every bullet there that names the host, whatever its first word, is
// one line and has every number in a row of the table. A bullet naming no host is not covered.
void expect_rendered(const DocsInputs& in) {
  const auto docs = render_docs(in);
  EXPECT_TRUE(docs.has_value()) << docs.error();
}

TEST(BenchmarksFigures, EveryBulletOfASummaryTargetNamingTheHostIsCoveredAndOneLine) {
  const std::string waiting = "- Waiting on `linux-zen1` for RNG-1.\n";
  // RNG-1 not judged, its row waiting with no file, a figure on its line.
  DocsInputs unjudged = rng1_inputs("not-judged-withdrawn", "waiting");
  expect_rendered(unjudged);
  unjudged.benchmarks = swapped(unjudged.benchmarks, waiting,
                                "- Waiting on `linux-zen1` for RNG-1: philox-plain gave 1.2 "
                                "cycles a byte.\n");
  expect_refused(unjudged,
                 "BENCHMARKS.md: line " +
                     std::to_string(line_number(unjudged.benchmarks, "philox-plain gave")) +
                     ": 1.2 is in no row of results/benchmarks-figures.csv for that line");

  // A bullet of RNG-4's section, the page's last, that names the host, whatever its first word.
  const auto on = [](std::string_view bullet) {
    DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
    in.benchmarks += bullet;
    return in;
  };
  DocsInputs named = on("- On `linux-zen1`, novec 41.2 cycles a value.\n");
  expect_refused(named, "BENCHMARKS.md: line " +
                            std::to_string(line_number(named.benchmarks, "novec 41.2")) +
                            ": 41.2 is in no row of results/benchmarks-figures.csv for that line");
  literal_figures(named, "novec 41.2", {"41.2"});
  expect_rendered(named);
  expect_rendered(on("- On every host, novec 41.2 cycles a value.\n"));

  // A covered bullet is one physical line: an indented or a lazy line under it is refused.
  for (const std::string_view next : {"  41.2 cycles a value.\n", "41.2 cycles a value.\n"}) {
    const DocsInputs continued = on("- On `linux-zen1`, novec in words\n" + std::string(next));
    const std::size_t at = line_number(continued.benchmarks, "novec in words");
    expect_refused(continued, "BENCHMARKS.md: line " + std::to_string(at + 1) +
                                  " continues the bullet of line " + std::to_string(at) +
                                  ", whose figures results/benchmarks-figures.csv covers: a "
                                  "covered bullet is one line");
  }
  // A list item of its own under it is not a continuation.
  const DocsInputs nested = on("- On `linux-zen1`, novec in words\n  - and nothing more\n");
  expect_rendered(nested);
}

// Every list item of a covered section that names the host is read or refused: an item marked
// "* ", "+ " or "1. " is covered as a "- " item is; the host's label outside backticks in an
// item there is refused, and rendered in a section that is not covered; an indented line after
// a covered bullet and blank lines is refused as a continuation, and a first-column paragraph
// after the blank line is prose.
TEST(BenchmarksFigures, EveryListItemOfACoveredSectionNamingTheHostIsReadOrRefused) {
  const auto on = [](std::string_view item) {
    DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
    in.benchmarks += item;
    return in;
  };
  for (const std::string_view marker : {"* ", "+ ", "1. "}) {
    DocsInputs item = on(std::string(marker) + "On `linux-zen1`, novec 41.2 cycles a value.\n");
    expect_refused(item, "BENCHMARKS.md: line " +
                             std::to_string(line_number(item.benchmarks, "novec 41.2")) +
                             ": 41.2 is in no row of results/benchmarks-figures.csv for that line");
    literal_figures(item, "novec 41.2", {"41.2"});
    expect_rendered(item);
  }

  const std::string bare = "- On linux-zen1, novec 41.2 cycles a value.\n";
  const DocsInputs unquoted = on(bare);
  expect_refused(unquoted, "BENCHMARKS.md: line " +
                               std::to_string(line_number(unquoted.benchmarks, "novec 41.2")) +
                               " names linux-zen1 outside backticks, in the section of RNG-4, "
                               "whose figures on linux-zen1 results/benchmarks-figures.csv "
                               "covers: a host is written in backticks");
  DocsInputs uncovered = summary_inputs("missed", run_files({kNovec, kPlain}));
  uncovered.benchmarks =
      swapped(uncovered.benchmarks, "### RNG-3: accuracy\n", "### RNG-3: accuracy\n" + bare);
  // The line pushes RNG-4's covered lines down: their literal row follows.
  uncovered.benchmarks_figures.reset();
  literal_figures(uncovered, "47 scalar, missed", {"47"});
  expect_rendered(uncovered);
  const auto docs = render_docs(uncovered);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "A list item of such a section that writes that host's label outside "
                  "backticks is refused, a host being named in backticks of its own or in a path "
                  "under the host's `results/` folder, and so is one with an odd number of "
                  "backticks. "))
      << docs->results_md;

  for (const std::string_view blanks : {"\n", "\n\n"}) {
    const DocsInputs after = on("- On `linux-zen1`, novec in words\n" + std::string(blanks) +
                                "  41.2 cycles a value.\n");
    expect_refused(after, "BENCHMARKS.md: line " +
                              std::to_string(line_number(after.benchmarks, "41.2 cycles")) +
                              " continues the bullet of line " +
                              std::to_string(line_number(after.benchmarks, "novec in words")) +
                              ", whose figures results/benchmarks-figures.csv covers: a "
                              "covered bullet is one line");
  }
  expect_rendered(on("- On `linux-zen1`, novec in words\n\n41.2 cycles a value.\n"));
}

// The refusal of the line of `in`'s BENCHMARKS.md that holds `part`, which names linux-zen1 in
// RNG-4's section (`how`), by the rule it breaks.
std::string refusal_of(const DocsInputs& in, std::string_view part, std::string_view how,
                       std::string_view rule) {
  return "BENCHMARKS.md: line " + std::to_string(line_number(in.benchmarks, part)) +
         " names linux-zen1" + std::string(how) +
         ", in the section of RNG-4, whose figures on linux-zen1 "
         "results/benchmarks-figures.csv covers: " +
         std::string(rule);
}

constexpr std::string_view kUnreadLine =
    "a line there that names a covered host is a list item (\"- \", \"* \", \"+ \" or \"N. \"), "
    "a paragraph line (a letter, a backtick or '[' in the first column, under a blank line, a "
    "heading or a paragraph line) or a table row ('|' in the first column, under a blank line, a "
    "heading, a paragraph line or a table row)";

// Every line of a covered section that names the host, in any dress, is read, not read or
// refused. The section runs to the next heading of level 1 to 3, a heading being one to six "#"
// and then a space, a tab or the line's end. A list item of one line naming the host in backticks
// of its own is read; a paragraph line or a table row (in the first column, under a blank line, a
// heading, a paragraph line or a table row) is not; any other line naming it is refused: one
// under a list item that names no host, lazy, indented or after a blank line, an item with a
// marker the tool does not know, a line in a code fence or a quote, a heading, a line beginning
// "#" that is no heading. On a read item the label in another dress is refused, beside "/" too,
// but in a path under the host's folder, and so is an odd number of backticks. A link's
// destination with no space is not read for the label, as it is not for numbers, but for a link
// in a code span or after an escaped "[".
TEST(BenchmarksFigures, EveryLineOfACoveredSectionNamingTheHostIsReadNotReadOrRefused) {
  const auto on = [](std::string_view lines) {
    DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
    in.benchmarks += lines;
    return in;
  };
  const std::string line = "On `linux-zen1`, novec 41.2 cycles a value.\n";
  const auto unread = [&](const std::string& lines) {
    const DocsInputs in = on(lines);
    expect_refused(in, refusal_of(in, "novec 41.2", "", kUnreadLine));
  };
  // Under a list item that names no host: lazy, indented, or indented after a blank line.
  for (const std::string_view under : {"", "  ", "\n  "}) {
    unread("- Measured by `aadp_bench_simd`,\n" + std::string(under) +
           "on `linux-zen1`, novec 41.2 cycles a value.\n");
  }
  // A "|" line is a table row only in the first column under a blank line, a heading, a paragraph
  // line or a table row: directly under a list item, or indented after blank lines, it is not.
  for (const std::string_view under : {"", "\n  ", "\n\n  "}) {
    unread("- Measured by `aadp_bench_simd`,\n" + std::string(under) +
           "| on `linux-zen1`, novec 41.2 |\n");
  }
  expect_rendered(
      on("\nThe kernels ran twice.\n| `linux-zen1` | plain |\n| `linux-zen1` | "
         "novec 41.2 |\n"));
  // A marker the tool does not know, a quote, a code fence, a heading, and a line beginning "#"
  // that is no heading ("#" and no space, seven "#").
  for (const std::string_view marker : {"1) ", "-\t", "\t- ", "> ", "#### ", "#", "####### "}) {
    unread("\n" + std::string(marker) + line);
  }
  unread("\n```\n" + line + "```\n");
  // A fence closes only on a run indented at most three spaces: a deeper run is a line of it.
  unread("\n```\n    ```\n\n" + line + "```\n");

  // A "####" heading does not end the section; a "###" heading does.
  DocsInputs deeper = on("\n#### Per kernel\n\n- " + line);
  expect_refused(deeper, "BENCHMARKS.md: line " +
                             std::to_string(line_number(deeper.benchmarks, "novec 41.2")) +
                             ": 41.2 is in no row of results/benchmarks-figures.csv for that line");
  literal_figures(deeper, "novec 41.2", {"41.2"});
  expect_rendered(deeper);
  expect_rendered(on("\n### Per kernel\n\n- " + line));
  expect_rendered(on("\n###\tPer kernel\n\n- " + line));
  // "#2 is below." is no heading: the item under it is read, and its figure held.
  DocsInputs numbered = on("\n#2 is below.\n- " + line);
  const std::string numbered_at =
      "BENCHMARKS.md: line " + std::to_string(line_number(numbered.benchmarks, "novec 41.2"));
  expect_refused(
      numbered,
      numbered_at + ": 41.2 is in no row of results/benchmarks-figures.csv for that line");
  literal_figures(numbered, "novec 41.2", {"41.2"});
  expect_rendered(numbered);
  numbered.benchmarks = swapped(numbered.benchmarks, "novec 41.2", "novec 41.3");
  expect_refused(
      numbered,
      numbered_at + ": 41.3 is in no row of results/benchmarks-figures.csv for that line");

  // A paragraph line, after a blank line or another paragraph line, and a table row: not read.
  expect_rendered(on("\n" + line));
  expect_rendered(on("\nThe kernels ran twice.\n" + line));
  expect_rendered(on("\n| `linux-zen1` | novec 41.2 |\n"));

  // On a list item: "/" is no part of a word, so both hosts are named, outside backticks.
  const DocsInputs slash = on("- On linux-zen1/mac-m4max, novec 41.2 cycles a value.\n");
  expect_refused(slash, refusal_of(slash, "novec 41.2", " outside backticks",
                                   "a host is written in backticks"));
  const DocsInputs mixed = on("- On `linux-zen1 novec`, 41.2 cycles a value.\n");
  expect_refused(mixed, refusal_of(mixed, "41.2 cycles", " in `linux-zen1 novec`",
                                   "a host is written in backticks of its own, or in a path "
                                   "under results/linux-zen1/"));
  DocsInputs path =
      on("- On `linux-zen1`, novec 41.2 cycles a value, in `results/linux-zen1/a.txt`.\n");
  literal_figures(path, "novec 41.2", {"41.2"});
  expect_rendered(path);
  // The page says what is read, what is not and what is refused.
  const auto docs = render_docs(path);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  for (const std::string_view words :
       {"A paragraph line (in the first column, beginning with a letter, a backtick or \"[\", "
        "under a blank line, a heading or another paragraph line) or a table row (\"|\" in the "
        "first column, under a blank line, a heading, a paragraph line or another table row) is "
        "not read. Every other line naming the host there is refused: ",
        "to the next `#`, `##` or `###` heading (a heading is a line that begins with one to six "
        "`#` and then a space, a tab or its end), ",
        "a line in a code fence (from a run of three or more backticks or tildes indented at most "
        "three spaces to a run of the same character at least as long, indented at most three "
        "spaces, with nothing after it) or a quote, ",
        "nor a paragraph line or a table row there that names one, nor any text outside those "
        "sections; a heading written by underlining its text with `=` or `-`, whose text is read "
        "as a paragraph line, ending no section; the destination of a link in those sections, "
        "from \"](\" to the next \")\", which is not read for numbers and, holding no space, not "
        "for a host's name, where the link is outside every code span and its \"[\" is not "
        "escaped; "}) {
    EXPECT_TRUE(has(docs->results_md, words)) << words;
  }
  const DocsInputs only = on("- In `results/linux-zen1/a.txt`, novec 41.2 cycles a value.\n");
  expect_refused(only, refusal_of(only, "novec 41.2", " only in a path",
                                  "a list item there names the host in backticks of its own"));
  // A link's destination, from "](" to the next ")" with no space, is not read for the label, and
  // no destination is read for numbers; the link's text is read as any text is.
  const std::string run = "([the run](docs/REGISTERED-RUNS.md#1-on-linux-zen1)).\n";
  DocsInputs linked = on("- On `linux-zen1`, novec 41.2 cycles a value " + run);
  expect_refused(linked, "BENCHMARKS.md: line " +
                             std::to_string(line_number(linked.benchmarks, "novec 41.2")) +
                             ": 41.2 is in no row of results/benchmarks-figures.csv for that line");
  literal_figures(linked, "novec 41.2", {"41.2"});
  expect_rendered(linked);
  expect_rendered(on("- On every host, novec 41.2 cycles a value " + run));
  for (const std::string_view dress :
       {"([the run](docs/a b#1-on-linux-zen1)).\n", "([the run](docs/a#1-on-linux-zen1.\n",
        "([the late run on linux-zen1](docs/NOTES.md#the-late-run)).\n"}) {
    const DocsInputs not_destination =
        on("- On every host, novec 41.2 cycles a value " + std::string(dress));
    expect_refused(not_destination, refusal_of(not_destination, "novec 41.2", " outside backticks",
                                               "a host is written in backticks"));
  }
  const DocsInputs escaped =
      on("- On every host, novec 41.2 cycles a value \\[run](linux-zen1).\n");
  expect_refused(escaped, refusal_of(escaped, "novec 41.2", " outside backticks",
                                     "a host is written in backticks"));
  const DocsInputs spanned =
      on("- On every host, novec 41.2 cycles a value `[run](linux-zen1)`.\n");
  expect_refused(spanned, refusal_of(spanned, "novec 41.2", " in `[run](linux-zen1)`",
                                     "a host is written in backticks of its own, or in a path "
                                     "under results/linux-zen1/"));
  // A code span opened in a link's text that holds its "](" and the label is a span, judged so.
  const DocsInputs opened =
      on("- On every host, novec 41.2 cycles a value [a `b](linux-zen1)` c.\n");
  expect_refused(opened, refusal_of(opened, "novec 41.2", " in `b](linux-zen1)`",
                                    "a host is written in backticks of its own, or in a path "
                                    "under results/linux-zen1/"));
  // The same for figures: a number after an escaped "\[", or in link-like text in a code span,
  // is read.
  for (const std::string_view shape : {"\\[a](48.3).\n", "`[a](48.3)`.\n"}) {
    DocsInputs shown = on("- On `linux-zen1`, novec 41.2 cycles a value " + std::string(shape));
    literal_figures(shown, "novec 41.2", {"41.2"});
    expect_refused(shown,
                   "BENCHMARKS.md: line " +
                       std::to_string(line_number(shown.benchmarks, "novec 41.2")) +
                       ": 48.3 is in no row of results/benchmarks-figures.csv for that line");
    literal_figures(shown, "novec 41.2", {"48.3"});
    expect_rendered(shown);
  }
  DocsInputs spaced = on("- On `linux-zen1`, novec 41.2 cycles a value ([the run](docs/a b#2)).\n");
  literal_figures(spaced, "novec 41.2", {"41.2"});
  expect_rendered(spaced);  // a destination with a space is not read for numbers either

  // A stray backtick hides no label.
  DocsInputs stray =
      on("- On `linux-zen1`, novec 41.2 cycles a value; ` plain on linux-zen1, 48.3.\n");
  literal_figures(stray, "novec 41.2", {"41.2", "48.3"});
  expect_refused(stray,
                 refusal_of(stray, "novec 41.2", " on a line with an odd number of backticks",
                            "a code span is closed on its line"));
}

// A target's heading and its "- Source:" line are read from the sections every reader of
// BENCHMARKS.md takes: a fenced heading or "- Source:" line is not the target's; "#2 is below." and
// a "####" sub-heading leave the "- Source:" line in the target's section; "###" and a tab is a
// heading.
TEST(Docs, TheTargetsHeadingAndSourceLineFollowTheSections) {
  EXPECT_EQ(target_heading("```\n### MC-1: x\n```\n###\tMC-1: y\n", "MC-1"), "MC-1: y");
  // A fenced heading above the real one: the bar is checked against the real heading.
  const std::string fence = "```\n### AAD-1: barrier: 9 below\n```\n";
  DocsInputs fenced = inputs();
  fenced.benchmarks = fence + fenced.benchmarks;
  expect_rendered(fenced);
  fenced.benchmarks =
      "```\n### AAD-1: barrier: multiple below 3.0\n```\n" +
      swapped(inputs().benchmarks, "AAD-1: barrier: multiple below 3.0", "AAD-1: barrier: 9 below");
  expect_refused(fenced, "the heading of AAD-1 does not say below 3.0");
  // A fenced "- Source:" line is not taken.
  DocsInputs source = inputs();
  source.benchmarks = swapped(source.benchmarks, "- Source: Savine, a book.\n",
                              "```\n- Source: Savine, a book.\n```\n- Source: Hogan, a paper.\n");
  expect_refused(source,
                 "the bar source `Savine` is not in the \"Source:\" line under AAD-1's heading");
  // "#2 is below." and a "####" sub-heading end nothing.
  DocsInputs deeper = inputs();
  deeper.benchmarks = swapped(deeper.benchmarks, "- Source: Savine, a book.\n",
                              "#2 is below.\n\n#### Sources\n\n- Source: Savine, a book.\n");
  expect_rendered(deeper);
  // "###" and a tab.
  DocsInputs tab = inputs();
  tab.benchmarks = swapped(tab.benchmarks, "### AAD-1: barrier", "###\tAAD-1: barrier");
  expect_rendered(tab);
}

// A summary is its host's, of the run whose files the host has, beside its step record.
TEST(RunSummary, RefusesASummaryNotOfTheHostsRun) {
  const std::string both = run_files({kNovec, kPlain});
  DocsInputs other = summary_inputs("missed", both);
  other.run_records[std::string(kSummary)] = summary_text("missed", "mac-m4max");
  expect_refused(other, std::string(kSummary) + " is the summary of mac-m4max, not of linux-zen1");
  DocsInputs commit = summary_inputs("missed", both);
  commit.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", std::string(40, 'f'));
  expect_refused(commit, std::string(kSummary) +
                             ": its run commit fffffff is not the commit of linux-zen1's files of "
                             "the corrected SIMD bench");
  DocsInputs unrecorded = summary_inputs("missed", both);
  unrecorded.run_records.erase("results/linux-zen1/records/simd-rerun-steps-1.txt");
  expect_refused(unrecorded, std::string(kSummary) +
                                 ": the step record of its run (commit 0123456, its "
                                 "binary_sha256) is not in results/linux-zen1/records/");
}

// RNG-4's stretch is judged on the lanes of the run files' lane ceiling (4 here). With that step
// withdrawn by the step record, the stretch row has neither word and the page gives the step and
// the record's reason; with its file absent and the step not withdrawn, the run is refused; with
// the file there, a stretch row with neither word is refused.
TEST(RunSummary, TheStretchIsOnTheLaneCeilingsFileOrItsWithdrawnStepSaysWhy) {
  const std::string both = run_files({kNovec, kPlain});
  const std::string steps = "results/linux-zen1/records/simd-rerun-steps-1.txt";
  const std::string stretch_row =
      "stretch,missed,files,results/linux-zen1/" + std::string(kLanes) + ",";
  const auto without_widest = [&](std::string_view widest_status) {
    DocsInputs in = summary_inputs("missed", both);
    in.files.erase(std::ranges::find(in.files, std::string(kLanes), &DocsFile::name));
    in.run_records[steps] = run_step_record(
        "row simd-math-inverse-normal-novec ran none\nrow simd-math-inverse-normal-plain ran "
        "none\nrow simd-math-inverse-normal-lanes-4 " +
        std::string(widest_status) + "\n");
    return in;
  };
  const std::string at = "results/verdicts.csv: RNG-4 on linux-zen1: ";
  // The widest step withdrawn, the stretch row on the one-lane file.
  DocsInputs narrower = without_widest("withdrawn cpu5-busy");
  narrower.files.push_back(corrected_file(kLanes1, kOld, {"simd-math.inverse-normal-lanes-1"}));
  narrower.verdicts =
      swapped(narrower.verdicts, stretch_row,
              "stretch,missed,files,results/linux-zen1/" + std::string(kLanes1) + ",");
  expect_refused(narrower, at + "the row (stretch) says missed: the stretch is judged on the "
                                "widest lanes' file (simd-math-inverse-normal-lanes-4), whose step "
                                "was withdrawn");
  // Withdrawn, the stretch row waits, with the step and the record's reason beside it.
  DocsInputs waits = without_widest("withdrawn cpu5-busy");
  waits.verdicts = swapped(waits.verdicts, stretch_row, "stretch,waiting,pending,,");
  quote(waits, "RNG-4,linux-zen1,stretch", "");
  waits.benchmarks = swapped(waits.benchmarks, "; the stretch, missed.", ".");
  waits.benchmarks += "- Waiting on `linux-zen1` for the stretch verdict.\n";
  const auto docs = render_docs(waits);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "not judged under registered run 5 ([simd-rerun-summary.txt](" +
                      std::string(kSummary) +
                      ")): the step `simd-math-inverse-normal-lanes-4`, on whose file the "
                      "stretch is judged, was withdrawn (cpu5-busy)"))
      << docs->results_md;
  // Absent and not withdrawn: a placing error.
  DocsInputs missing = without_widest("ran none");
  missing.verdicts = waits.verdicts;
  missing.stated = waits.stated;
  missing.benchmarks = waits.benchmarks;
  expect_refused(missing, at + "the run has no file of its widest lanes' step "
                               "simd-math-inverse-normal-lanes-4, and no step record of the host "
                               "names that step withdrawn");
  // There: the stretch is judged, and a row with neither word is refused.
  DocsInputs judged = summary_inputs("missed", both);
  judged.verdicts = waits.verdicts;
  judged.stated = waits.stated;
  judged.benchmarks = waits.benchmarks;
  expect_refused(judged, at + "the row (stretch) says waiting: the stretch is judged on the "
                              "widest lanes' file (simd-math-inverse-normal-lanes-4), which the "
                              "run has: the row says met or missed");
}

// A step record is of its host and of the commit of the host's files of the run, and names its
// binary; a summary names its binary.
TEST(RunSummary, AStepRecordAndASummaryAreOfTheHostsRunAndNameTheirBinary) {
  const std::string both = run_files({kNovec, kPlain});
  const std::string steps = "results/linux-zen1/records/simd-rerun-steps-1.txt";
  const auto with_record = [&both, &steps](std::string_view from, std::string_view to) {
    DocsInputs in = summary_inputs("missed", both);
    in.run_records[steps] = swapped(in.run_records[steps], from, to);
    return in;
  };
  expect_refused(with_record("host_label: linux-zen1", "host_label: mac-m4max"),
                 steps + " is a step record of mac-m4max, not of linux-zen1");
  expect_refused(
      with_record("commit: " + std::string(testing::kCommit), "commit: " + std::string(40, 'f')),
      steps +
          ": its commit fffffff is not the commit of linux-zen1's files of the "
          "corrected SIMD bench (0123456)");
  expect_refused(with_record("binary_sha256_before: " + std::string(kRunBinary) + "\n", ""),
                 steps + " has no binary_sha256_before: a step record names its binary");
  DocsInputs unnamed = summary_inputs("missed", both);
  unnamed.run_records[std::string(kSummary)] =
      swapped(summary_text("missed"), "binary_sha256: " + std::string(kRunBinary) + "\n", "");
  expect_refused(unnamed,
                 std::string(kSummary) + " has no binary_sha256: a summary names its binary");
  // Where the sources give the SIMD bench a row, the step record is of the commit it pins.
  DocsInputs pinned = placed_inputs();
  pinned.run_records[steps] = run_step_record("row simd-math-exp-novec ran none\n");
  expect_refused(pinned, steps +
                             ": its commit 0123456 is not the pin of bench/simd_bench.cpp "
                             "(5e5e5e5)");
  pinned.run_records[steps] = swapped(pinned.run_records[steps], testing::kCommit, kRunCommit);
  const auto of_pin = render_docs(pinned);
  EXPECT_TRUE(of_pin.has_value()) << of_pin.error();
}

// A host with files of the corrected bench has its summary, and a host that waits has no file of
// the binary at the pin: files of the run are placed with the summary, when the host no longer
// waits.
TEST(RunSummary, AHostWithFilesOfTheRunHasItsSummaryAndAHostThatWaitsHasNone) {
  const DocsFile run_file =
      simd_file("c.txt", {"simd-math.log-novec"}, 3, "linux-zen1", [](ResultsFile& raw) {
        testing::set_field(raw, "simd_scalar_forms", "novec, plain and indirect");
        testing::set_field(raw, "cxx_flags", kFirstFlags);
        testing::set_field(raw, "run_started_at", kOld);
        testing::set_field(raw, "commit", kRunCommit);
      });
  DocsInputs waits = remeasured_inputs();
  waits.measured_sources = placed_sources(kRunCommit, "linux-zen1");
  waits.files.push_back(run_file);
  expect_refused(waits,
                 "results/linux-zen1/c.txt is a file of bench/simd_bench.cpp at the pin 5e5e5e5, "
                 "and linux-zen1 waits for registered run 5: a host's files of the run are placed "
                 "with its summary, when it no longer waits");
  DocsInputs placed = placed_inputs();
  placed.files.push_back(run_file);
  expect_refused(placed, std::string(kSummary) +
                             " is missing, and linux-zen1 has files of the corrected SIMD bench: "
                             "registered run 5's summary is committed with them");
  DocsInputs summary = summary_inputs("missed", run_files({kNovec, kPlain}));
  summary.run_records.erase(std::string(kSummary));
  expect_refused(summary, std::string(kSummary) + " is missing");
}

// --- unsteady rows: a timing row whose cv is 5% or more, marked wherever its times are read ---

// A row at or above the line is marked after its name in its host's table, with its cv from the
// file; a row below it is not; the count is said once; a verdict row citing the file names it.
TEST(Unsteady, ARowAtOrAboveTheLineIsMarkedInItsHostsTableAndCounted) {
  DocsInputs in = citing({"s.txt"});
  in.files.push_back(
      simd_file("s.txt", {"simd-european.scalar", "simd-european.lanes-1", "simd-european.lanes-4"},
                3, "linux-zen1", [](ResultsFile& raw) {
                  set_cv(raw, "simd-european.scalar", "0.146");
                  set_cv(raw, "simd-european.lanes-1", "0.05");
                  set_cv(raw, "simd-european.lanes-4", "0.0499");
                }));
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, "| simd-european.scalar (unsteady, cv 14.6%) | ")) << page;
  EXPECT_TRUE(has(page, "| simd-european.lanes-1 (unsteady, cv 5.0%) | ")) << page;
  EXPECT_TRUE(has(page, "| simd-european.lanes-4 | ")) << page;
  EXPECT_TRUE(has(page,
                  "Unsteady rows: 2 timing rows of the results files on these pages have a cv of "
                  "5% or more, Google Benchmark's coefficient of variation of the row's real time "
                  "over its repetitions, read from the file."))
      << page;
  EXPECT_TRUE(has(page, "The 5% line was set after these rows were seen.")) << page;
  EXPECT_TRUE(has(page,
                  "a file it cites has an unsteady row: `simd-european.lanes-1` of s.txt "
                  "(unsteady, cv 5.0%); `simd-european.scalar` of s.txt (unsteady, cv 14.6%) |"))
      << page;
}

// a.txt with its price row's cv: 22.8%.
DocsInputs unsteady_price() {
  DocsInputs in = judged_inputs();
  const auto a = std::ranges::find(in.files, std::string("a.txt"), &DocsFile::name);
  a->text = results_text("linux-zen1", section(), "2026-01-02T03:04:06Z", "2e6",
                         {"baseline", "SSE2"}, "0.228");
  return in;
}

constexpr std::string_view kSheetHeader = "target,host,file,row,kind,words\n";

// The sheet's rows for the met and missed rows other than AAD-1's that cite a.txt.
constexpr std::string_view kOtherSheetRows =
    "AAD-5,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,the line reads the tape\n"
    "MC-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,the line gives no figure\n"
    "MEM-4,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,the line reads no time\n";

// An unsteady AAD row is marked beside its variant in both tables, and in the cell of each figure
// of another row that reads its time; the headline cell that reads it carries its mark.
TEST(Unsteady, AnAadRowsMarkStandsBesideEveryFigureThatReadsIt) {
  DocsInputs in = unsteady_price();
  in.unsteady_sentences = std::string(kSheetHeader) +
                          "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,no line "
                          "gives a figure of the primal alone\n" +
                          std::string(kOtherSheetRows);
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, "| price (unsteady, cv 22.8%) | ")) << page;
  EXPECT_TRUE(has(page, "| tape | ")) << page;
  EXPECT_TRUE(has(page, " | 2 (price unsteady, cv 22.8%) | ")) << page;
  EXPECT_TRUE(has(page, "| value | price (unsteady, cv 22.8%) | 5.5 | ")) << page;
  EXPECT_TRUE(has(page, "| delta | tape | 0.5 | ")) << page;
  EXPECT_TRUE(
      has(docs->headline, "| [2](results/linux-zen1/a.txt) (price unsteady, cv 22.8%) | met"))
      << docs->headline;
  EXPECT_TRUE(has(page, "(price unsteady, cv 22.8%) | [linux-zen1]")) << page;
}

// The x fastest primal cells, and the notes of tape (beside tape-record) and price-lanes, read the
// primal's time: each carries the unsteady primal's mark.
TEST(Unsteady, AnAadNoteOrFastestCellReadingTheUnsteadyPrimalCarriesItsMark) {
  DocsInputs in = unsteady_price();
  in.unsteady_sentences = std::string(kSheetHeader) +
                          "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,no line "
                          "gives a figure of the primal alone\n" +
                          std::string(kOtherSheetRows);
  const auto a = std::ranges::find(in.files, std::string("a.txt"), &DocsFile::name);
  a->text = swapped(a->text, "variant hand w.hand\n",
                    "variant hand w.hand\nvariant tape-record w.tape-record\n"
                    "variant price-lanes w.price-lanes\nlane_count 4\nlane_ceiling 4 lanes\n");
  // The stamped file's benchmark JSON, one member a line: two more means before the tape's.
  const auto mean = [](std::string_view name, std::string_view ns) {
    return "    {\n      \"run_name\": \"" + std::string(name) +
           "/iterations:1/repeats:3/manual_time\",\n      \"aggregate_name\": \"mean\",\n"
           "      \"time_unit\": \"ns\",\n      \"real_time\": " +
           std::string(ns) + "\n    },\n";
  };
  const std::string tape = "    {\n      \"run_name\": \"w.tape/";
  ASSERT_TRUE(has(a->text, tape)) << a->text;
  a->text =
      swapped(a->text, tape, mean("w.tape-record", "3e6") + mean("w.price-lanes", "1e6") + tape);
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page, " | 2 (price unsteady, cv 22.8%) | 4 (price unsteady, cv 22.8%) | "))
      << page;
  EXPECT_TRUE(has(page,
                  "reverse sweep (tape - tape-record) 1 ms, 0.5 x primal (price unsteady, "
                  "cv 22.8%) |"))
      << page;
  EXPECT_TRUE(has(page,
                  "price / price-lanes 2 x, lane ceiling: 4 lanes (price unsteady, cv "
                  "22.8%) |"))
      << page;
}

// Each unsteady row of a file a met or missed row cites has its row in
// results/unsteady-sentences.csv: the marked words of a Measured line, or why none reads it,
// printed beside the row. A sheet row of a steady row, of a file no row of its target and host
// cites, or of marked words without the row's mark or on no Measured line, is refused.
TEST(Unsteady, AVerdictRowCitingAFileWithAnUnsteadyRowHasItsSheetRow) {
  expect_refused(unsteady_price(),
                 "results/unsteady-sentences.csv has no row for w.price of "
                 "results/linux-zen1/a.txt (unsteady, cv 22.8%), a file the met row of AAD-1 on "
                 "linux-zen1 cites");
  const auto with = [](std::string_view rows) {
    DocsInputs in = unsteady_price();
    in.unsteady_sentences =
        std::string(kSheetHeader) + std::string(rows) + std::string(kOtherSheetRows);
    return in;
  };
  const std::string row = "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,";
  const auto read = render_docs(with(row + "not-read,no line gives a figure of the primal\n"));
  ASSERT_TRUE(read.has_value()) << read.error();
  EXPECT_TRUE(has(read->results_md,
                  "a file it cites has an unsteady row: `w.price` of a.txt (unsteady, cv "
                  "22.8%), no figure of it on BENCHMARKS.md's line: no line gives a figure of "
                  "the primal |"))
      << read->results_md;
  DocsInputs marked = with(row + "marked,met (unsteady, cv 22.8%)\n");
  marked.benchmarks = swapped(marked.benchmarks, "2 on scalar code, met;",
                              "2 on scalar code, met (unsteady, cv 22.8%);");
  const auto held = render_docs(marked);
  ASSERT_TRUE(held.has_value()) << held.error();
  EXPECT_TRUE(has(held->results_md,
                  "`w.price` of a.txt (unsteady, cv 22.8%), marked where BENCHMARKS.md gives a "
                  "figure of it"))
      << held->results_md;
  const std::string at =
      "results/unsteady-sentences.csv: w.price of results/linux-zen1/a.txt "
      "under AAD-1 on linux-zen1: ";
  expect_refused(with(row + "marked,met (unsteady, cv 22.7%)\n"),
                 at + "the words do not carry the row's mark \"(unsteady, cv 22.8%)\"");
  expect_refused(with(row + "marked,met (unsteady, cv 22.8%)\n"),
                 at + "no Measured line of AAD-1 on linux-zen1 in BENCHMARKS.md holds \"met "
                      "(unsteady, cv 22.8%)\"");
  expect_refused(with(row + "not-read,a\nAAD-1,linux-zen1,results/linux-zen1/a.txt,w.tape,"
                            "not-read,b\n"),
                 "results/unsteady-sentences.csv: w.tape of results/linux-zen1/a.txt under AAD-1 "
                 "on linux-zen1: not an unsteady row of that file");
  expect_refused(with(row + "not-read,a\nRNG-3,linux-zen1,results/linux-zen1/a.txt,w.price,"
                            "not-read,b\n"),
                 "results/unsteady-sentences.csv: w.price of results/linux-zen1/a.txt under RNG-3 "
                 "on linux-zen1: no verdict row of RNG-3 on linux-zen1 cites that file");
  expect_refused(with(row + "not-read,a\n" + row + "not-read,b\n"),
                 "results/unsteady-sentences.csv: line 3: a second row for w.price");
}

// The summary of registered run 5 says unsteady of exactly the rows the tool reads as unsteady in
// the run's files, and the judged row's figure of such a row carries its mark.
TEST(RunSummary, TheSummarysUnsteadyRowsAreTheRunFilesAndTheirFiguresCarryTheMark) {
  const std::string both = run_files({kNovec, kPlain});
  const auto with_rows = [&both](std::string_view rows) {
    DocsInputs in = summary_inputs("missed", both);
    const auto novec = std::ranges::find(in.files, std::string(kNovec), &DocsFile::name);
    *novec = corrected_file(kNovec, kOld, {"simd-math.inverse-normal-novec"}, kFirstFlags,
                            {{"simd-math.inverse-normal-novec", "0.146"}});
    in.unsteady_sentences =
        std::string(kSheetHeader) + "RNG-4,linux-zen1,results/linux-zen1/" + std::string(kNovec) +
        ",simd-math.inverse-normal-novec,not-read,the line gives the summary's figures\n";
    in.run_records[std::string(kSummary)] = summary_text(
        "missed", "linux-zen1", testing::kCommit,
        rows.empty() ? std::string() : record_table("rerun_rows", kRerunRowsColumns, rows));
    return in;
  };
  const std::string novec_row =
      "row simd-math-inverse-normal-novec " + std::string(kNovec) + " 100 0.146 ";
  const std::string plain_row =
      "row simd-math-inverse-normal-plain " + std::string(kPlain) + " 100 0.01 ";
  const std::string tail = " 52.1 cycles none yes none\n";
  const auto docs = render_docs(with_rows(novec_row + "yes" + tail + plain_row + "no" + tail));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "novec 52.1 cycles (simd-math-inverse-normal-novec unsteady, cv 14.6%) (its "
                  "loop not vectorised"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "plain 48.3 cycles (its loop")) << docs->results_md;
  const std::string at = std::string(kSummary) + ": ";
  expect_refused(with_rows(novec_row + "no" + tail),
                 at +
                     "rerun_rows, simd-math-inverse-normal-novec: unsteady no, but the cv of "
                     "simd-math.inverse-normal-novec in " +
                     std::string(kNovec) + " is 14.6% against the line of 5%");
  expect_refused(with_rows(novec_row + "yes" + tail + plain_row + "yes" + tail),
                 at +
                     "rerun_rows, simd-math-inverse-normal-plain: unsteady yes, but the cv of "
                     "simd-math.inverse-normal-plain in " +
                     std::string(kPlain) + " is 1.0% against the line of 5%");
  expect_refused(with_rows(kNoFileRow),
                 at + "rerun_rows does not say that simd-math.inverse-normal-novec of " +
                     std::string(kNovec) + ", a file of the run, is unsteady (cv 14.6%)");
  expect_refused(with_rows(swapped(novec_row, kNovec, "z.txt") + "yes" + tail),
                 at + "rerun_rows, simd-math-inverse-normal-novec: its file z.txt is not among "
                      "the host's results");
  DocsInputs marked = with_rows(novec_row + "yes" + tail + plain_row + "yes" + tail);
  marked.unsteady_sentences += "RNG-4,linux-zen1,results/linux-zen1/" + std::string(kPlain) +
                               ",simd-math.inverse-normal-plain,not-read,the line gives the "
                               "summary's figures\n";
  *std::ranges::find(marked.files, std::string(kPlain), &DocsFile::name) =
      corrected_file(kPlain, kOld, {"simd-math.inverse-normal-plain"}, kFirstFlags,
                     {{"simd-math.inverse-normal-plain", "0.07"}});
  const auto plain_marked = render_docs(marked);
  ASSERT_TRUE(plain_marked.has_value()) << plain_marked.error();
  EXPECT_TRUE(has(plain_marked->results_md,
                  "plain 48.3 cycles (simd-math-inverse-normal-plain unsteady, cv 7.0%) (its loop"))
      << plain_marked->results_md;
  DocsInputs uncv = with_rows(novec_row + "yes" + tail + plain_row + "no" + tail);
  *std::ranges::find(uncv.files, std::string(kPlain), &DocsFile::name) = corrected_file(
      kPlain, kOld, {"simd-math.inverse-normal-plain"}, kFirstFlags, {}, [](ResultsFile& raw) {
        constexpr std::string_view kCv = R"("aggregate_name": "cv")";
        for (ResultsSection& section : raw.sections) {
          if (const std::size_t cv_at = section.body.find(kCv); cv_at != std::string::npos) {
            section.body.replace(cv_at, kCv.size(), R"("aggregate_name": "stddev")");
          }
        }
      });
  expect_refused(uncv, at + "rerun_rows, simd-math-inverse-normal-plain: " + std::string(kPlain) +
                           " has no cv of a row simd-math.inverse-normal-plain");
  DocsInputs bare = with_rows("");
  std::string& text = bare.run_records[std::string(kSummary)];
  text.erase(text.find("@section report_rerun_rows"));
  expect_refused(bare, at + "no table rerun_rows, so its unsteady rows cannot be held");
}

// SIMD-1's ratios carry the mark of each unsteady row they read, the widest lanes' among them.
TEST(RunSummary, SimdOnesRatiosCarryTheMarksOfTheUnsteadyRowsTheyRead) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks += "\n### SIMD-1: lanes\n";
  state(in.benchmarks, "SIMD-1", "on `linux-zen1`: no efficiency claimed.");
  in.verdicts +=
      "SIMD-1,linux-zen1,no efficiency claimed,none,files," + run_files({kNovec}) + ",,,,\n";
  in.files.push_back(corrected_file(
      "p1.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1", "simd-european.lanes-4"},
      kFirstFlags, {{"simd-european.scalar", "0.146"}, {"simd-european.lanes-4", "0.06"}}));
  in.files.push_back(corrected_file("m.txt", kOld,
                                    {"simd-math.exp-novec", "simd-math.exp-plain",
                                     "simd-math.exp-lanes-1", "simd-math.exp-lanes-4"},
                                    kFirstFlags, {{"simd-math.exp-novec", "0.07"}}));
  const std::string rows =
      "row simd-european.scalar p1.txt 1 0.146 yes none none none yes none\n"
      "row simd-european.lanes-1 p1.txt 1 0.01 no none none none yes none\n"
      "row simd-european.lanes-4 p1.txt 1 0.06 yes none none none yes none\n"
      "row simd-math.exp-novec m.txt 1 0.07 yes none none none yes none\n"
      "row simd-math.exp-plain m.txt 1 0.01 no none none none yes none\n"
      "row simd-math.exp-lanes-1 m.txt 1 0.01 no none none none yes none\n"
      "row simd-math.exp-lanes-4 m.txt 1 0.01 no none none none yes none\n";
  in.run_records[std::string(kSummary)] = summary_text(
      "missed", "linux-zen1", testing::kCommit,
      std::string(kSimd1Tables) + record_table("rerun_rows", kRerunRowsColumns, rows), "", "48.3",
      loop_tables(
          std::string(kLoopLines) + "row exp-novec no 1 yes none\nrow exp-plain no 1 yes none\n",
          std::string(kLoopSites) + "row exp-novec.0 none none\nrow exp-plain.0 none none\n"));
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "The 5% line was set after the rows of the earlier runs were seen, 0 of these, "
                  "and before registered run 5, whose entry holds it, measured the other 3. "))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "each over the widest lanes: exp: novec 2.1 (simd-math.exp-novec unsteady, cv "
                  "7.0%), plain not given (the plain loop is not vectorised), one lane 1.2; "))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "simd-european: the scalar as built 2.39 (simd-european.scalar unsteady, cv "
                  "14.6%) (simd-european.lanes-4 unsteady, cv 6.0%) alone (the second build's "
                  "rows are not published: no file of it is in the tree), one lane 1.1 "
                  "(simd-european.lanes-4 unsteady, cv 6.0%) |\n"))
      << docs->results_md;
}

// RNG-1 as RNG-4: with the philox plain step withdrawn, the judged row gives the step record's
// reason, "not judged", the words of the untimed build and plain's loop line, and no figure of
// plain; a summary giving plain no figure while no step record names the step is refused.
TEST(RunSummary, RngOnesWithdrawnPlainStepGivesItsLoopLineUntimed) {
  constexpr std::string_view kSteps = "results/linux-zen1/records/simd-rerun-steps-1.txt";
  const std::string ran =
      "row simd-math-inverse-normal-novec ran none\nrow simd-math-inverse-normal-plain ran none\n"
      "row simd-math-inverse-normal-lanes-4 ran none\nrow simd-math-philox-novec ran none\n";
  DocsInputs in = rng1_inputs("met", "met");
  in.files.erase(std::ranges::find(in.files, std::string(kPhiloxPlain), &DocsFile::name));
  in.verdicts =
      swapped(in.verdicts, run_files({kPhiloxNovec, kPhiloxPlain}), run_files({kPhiloxNovec}));
  in.run_records[std::string(kSteps)] =
      run_step_record(ran + "row simd-math-philox-plain withdrawn cpu5-busy\n");
  in.run_records[std::string(kSummary)] =
      swapped(summary_text("missed", "linux-zen1", testing::kCommit, "", "met"),
              "row RNG-1 cycles/byte 3.1 1.2 yes", "row RNG-1 cycles/byte 3.1 none yes");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "novec 3.1 cycles/byte (its loop not vectorised, the generator inlined into "
                  "it, its straight-line sites: `h` at `philox.hpp:7`), plain withdrawn "
                  "(cpu5-busy), not judged: no time of that build was measured on this host; "
                  "the compiler's record of the build, made whether or not the step ran, gives "
                  "its line: its loop vectorised 4 wide, the generator inlined into it, no "
                  "straight-line site |\n"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "1.2 cycles/byte")) << docs->results_md;
  DocsInputs unnamed = in;
  unnamed.run_records[std::string(kSteps)] =
      run_step_record(ran + "row simd-math-philox-plain ran none\n");
  expect_refused(unnamed, std::string(kSummary) +
                              ": rerun_verdicts, RNG-1: plain gives no figure, and no step "
                              "record of the host names the step simd-math-philox-plain "
                              "withdrawn");
}

// --- registered run 5's later windows ---

constexpr std::string_view kSteps1 = "results/linux-zen1/records/simd-rerun-steps-1.txt";
constexpr std::string_view kSteps2 = "results/linux-zen1/records/simd-rerun-steps-2.txt";
constexpr std::string_view kSteps3 = "results/linux-zen1/records/simd-rerun-steps-3.txt";
constexpr std::string_view kLaterPlain = "simd-math-inverse-normal-plain-20260105T100001Z.txt";
constexpr std::string_view kFirstControl = "simd-math-philox-novec-20260102T030413Z.txt";
constexpr std::string_view kControlFile = "simd-math-philox-novec-20260105T100101Z.txt";
constexpr std::string_view kWithdrawnPlain =
    "row simd-math-philox-novec ran none\n"
    "row simd-math-inverse-normal-novec ran none\n"
    "row simd-math-inverse-normal-plain withdrawn cpu5-busy\n"
    "row simd-math-inverse-normal-lanes-4 ran none\n";
constexpr std::string_view kLaterRan =
    "row simd-math-inverse-normal-plain simd-math-inverse-normal-plain-20260105T100001Z.txt "
    "20260105T100000Z 20260105T100050Z ran none named\n"
    "row simd-math-philox-novec simd-math-philox-novec-20260105T100101Z.txt "
    "20260105T100100Z 20260105T100150Z ran none control\n";
constexpr std::string_view kLaterWithdrawn =
    "row simd-math-inverse-normal-plain none 20260104T100000Z 20260104T100050Z withdrawn exit-1 "
    "named\n"
    "row simd-math-philox-novec none none none withdrawn not-run control\n";
constexpr std::string_view kApart =
    "rows of different windows, of 2026-01-02 and 2026-01-05 (the summary's table of the windows, "
    "`rerun_windows`)";

// The first window's record, with its start and end and those of each of its steps.
std::string first_record(std::string_view rows) {
  std::string timed;
  for (const char c : rows) {
    timed += c == '\n' ? std::string(" 20260102T030001Z 20260102T030059Z\n") : std::string(1, c);
  }
  const std::string reason = "column reason text none\n";
  return swapped(swapped(run_step_record(timed), "\nbinary_sha256_before: ",
                         "\nstarted_at: 2026-01-02T03:00:00Z\nended_at: 2026-01-02T04:00:00Z"
                         "\nbinary_sha256_before: "),
                 reason, reason + "column started text utc\ncolumn ended text utc\n");
}

// A later window's record of `steps` rows, each with its file, start, end, state and role; the
// window ends at half past the hour it started at.
std::string later_record(std::string_view rows, std::string_view started, int steps = 2) {
  std::string out = "aadp-results 1\nrecord: simd-rerun-steps-named 1\nhost_label: linux-zen1\n";
  out += "commit: " + std::string(testing::kCommit) + "\n";
  for (const std::string_view at : {"before", "after"}) {
    out += "binary_sha256_" + std::string(at) + ": " + std::string(kRunBinary) + "\n";
    out += "second_binary_sha256_" + std::string(at) + ": " + std::string(kSecondBinary) + "\n";
  }
  for (const std::string_view line : {"kernel", "libc6", "microcode"}) {
    out += std::string(line) + "_start: made-up-1\n" + std::string(line) + "_end: made-up-1\n";
  }
  out += "started_at: " + std::string(started) +
         "\nended_at: " + swapped(std::string(started), ":00:00Z", ":30:00Z") +
         "\nsteps: " + std::to_string(steps) + "\n\n";
  return out + record_table("simd_rerun_steps",
                            "column file text none\ncolumn started text utc\n"
                            "column ended text utc\ncolumn status text none\n"
                            "column reason text none\ncolumn role text none\n",
                            rows);
}

// A summary's table of the windows, with the columns the pages read and one figure.
std::string windows_table(std::string_view rows) {
  return record_table("rerun_windows",
                      "column role text none\ncolumn first_window text none\n"
                      "column later_window text none\ncolumn later_record text none\n"
                      "column later_state text none\ncolumn later_mean text ns/call\n",
                      rows);
}

constexpr std::string_view kPlainLine =
    "simd-math-inverse-normal-plain step 2026-01-02 2026-01-05 simd-rerun-steps-2.txt ran none";
constexpr std::string_view kControlLine =
    "simd-math-philox-novec.20260105T100000Z control 2026-01-02 2026-01-05 "
    "simd-rerun-steps-2.txt ran 5210.5";

std::string line_rows(std::initializer_list<std::string_view> lines) {
  std::string out;
  for (const std::string_view line : lines) {
    out += "row " + std::string(line) + "\n";
  }
  return out;
}

// `summary` with the column windows of the table whose row `row` is, that row saying `said`.
std::string say_windows(const std::string& summary, std::string_view column, std::string_view row,
                        std::string_view said = "different-windows:2026-01-02+2026-01-05") {
  return swapped(swapped(summary, column, std::string(column) + "column windows text none\n"),
                 std::string(row) + "\n", std::string(row) + " " + std::string(said) + "\n");
}

constexpr std::string_view kColumns =
    "; columns `row role first_window later_window later_record later_state later_mean(ns/call)`)";

// `in` with `words` on its line that holds `part`, their dates given as literals.
void say_on_line(DocsInputs& in, std::string_view part, std::string_view words) {
  const std::string said = std::string(part) + ", " + std::string(words);
  in.benchmarks = swapped(in.benchmarks, part, said);
  literal_figures(in, said, {"2026-01-02", "2026-01-05"});
}

// summary_inputs() whose inverse normal's plain step was withdrawn in the first window and ran in a
// later one, after which that window ran philox-novec again as its control, and whose line on
// BENCHMARKS.md says that its verdict reads both windows.
DocsInputs later_inputs(bool said = true) {
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kLaterPlain}));
  if (said) {
    say_on_line(in, "47 scalar, missed", kApart);
  }
  in.files.push_back(corrected_file(kFirstControl, kOld, {"simd-math.philox-novec"}));
  std::ranges::find(in.files, std::string(kPlain), &DocsFile::name)->name = kLaterPlain;
  in.run_records[std::string(kSteps1)] = first_record(kWithdrawnPlain);
  in.run_records[std::string(kSteps2)] = later_record(kLaterRan, "2026-01-05T10:00:00Z");
  in.run_records[std::string(kSummary)] =
      say_windows(summary_text("missed", "linux-zen1", testing::kCommit,
                               windows_table(line_rows({kPlainLine, kControlLine}))),
                  "column plain_vectorised text none\ncolumn verdict text none\n",
                  "row RNG-4 cycles 52.1 48.3 yes missed");
  return in;
}

// A step a later window ran stands with its file: each record says of each step it withdrew
// whether a later one ran it, the verdict that reads both windows says so with both dates and
// names the summary's table of them, and that table's lines stand as written beside their rows.
TEST(RunWindows, AStepOfALaterWindowStandsAndSaysWhichWindowsItIsReadWith) {
  const auto docs = render_docs(later_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  const std::string& page = docs->results_md;
  EXPECT_TRUE(has(page,
                  "names 4 steps, 1 of them withdrawn: `simd-math-inverse-normal-plain` "
                  "(cpu5-busy; the later record [simd-rerun-steps-2.txt](" +
                      std::string(kSteps2) + "), of 2026-01-05, gives it as ran).\n"))
      << page;
  EXPECT_TRUE(has(page,
                  "\nThe step record of a later window of that run, of 2026-01-05 "
                  "([simd-rerun-steps-2.txt](" +
                      std::string(kSteps2) +
                      ")) names 1 step, none withdrawn. Its control, "
                      "`simd-math-philox-novec`, ran, and that step's row on these pages "
                      "stays the first window's.\n"))
      << page;
  EXPECT_FALSE(has(page, "its rows are absent from these pages")) << page;
  EXPECT_TRUE(has(page, "`g` at `inverse_normal.hpp:52`), " + std::string(kApart) + " |\n"))
      << page;
  // After the row's line of the compiler's record.
  const std::string beside =
      "; in the summary's table of the windows (`rerun_windows`" + std::string(kColumns) + ": `";
  EXPECT_TRUE(has(page, "| simd-math.inverse-normal-plain, its loop vectorised 4 wide, ")) << page;
  EXPECT_TRUE(
      has(page, "`g` at `inverse_normal.hpp:52`" + beside + std::string(kPlainLine) + "` | "))
      << page;
  EXPECT_TRUE(has(page, "| simd-math.philox-novec, its loop not vectorised, ")) << page;
  EXPECT_TRUE(has(page, "`h` at `philox.hpp:7`" + beside + std::string(kControlLine) + "` | "))
      << page;
  EXPECT_FALSE(has(page, "whose rows are not on this page")) << page;
  // The control's figure, 5210.5, is counted with what is copied from the summary.
  DocsInputs shorter = later_inputs();
  std::string& summary = shorter.run_records[std::string(kSummary)];
  summary = swapped(summary, " ran 5210.5\n", " ran none\n");
  const auto without = render_docs(shorter);
  ASSERT_TRUE(without.has_value()) << without.error();
  const auto numbers = [](const Docs& of, std::string_view kind) {
    return std::ranges::find(of.inventory, kind, &InventoryRow::kind)->numbers;
  };
  const std::string copied = "registered run 5's figures, copied from each host's summary";
  EXPECT_EQ(numbers(*docs, copied), numbers(*without, copied) + 1);
  EXPECT_EQ(numbers(*docs, docs->inventory.front().kind),
            numbers(*without, without->inventory.front().kind));
}

// Of two later windows the one with the latest start gives a step its state and reason, whatever
// the records' names; a control that was withdrawn, and a window with none, measure nothing; a line
// of the table with no row on the page stands under the step records.
TEST(RunWindows, TheRecordWithTheLatestStartGivesAStepItsState) {
  const std::string later_line =
      "simd-math-inverse-normal-plain step 2026-01-02 2026-01-04 simd-rerun-steps-2.txt exit-1 "
      "none";
  const std::string control_line =
      "simd-math-philox-novec.20260104T100000Z control 2026-01-02 2026-01-04 "
      "simd-rerun-steps-2.txt not-run none";
  DocsInputs none = later_inputs(false);
  none.files.erase(std::ranges::find(none.files, std::string(kLaterPlain), &DocsFile::name));
  none.verdicts = swapped(none.verdicts, " results/linux-zen1/" + std::string(kLaterPlain), "");
  none.run_records[std::string(kSteps2)] = later_record(kLaterWithdrawn, "2026-01-04T10:00:00Z");
  none.run_records[std::string(kSummary)] =
      say_windows(summary_text("missed", "linux-zen1", testing::kCommit,
                               windows_table(line_rows({later_line, control_line})), "", "none"),
                  "column plain_vectorised text none\ncolumn verdict text none\n",
                  "row RNG-4 cycles 52.1 none yes missed", "none");
  const auto docs = render_docs(none);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "(cpu5-busy; no later record gives it as ran). A withdrawn"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, "plain withdrawn (exit-1), not judged")) << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  " Its control, `simd-math-philox-novec`, was withdrawn (not-run): the "
                  "difference between the two windows is not measured.\n"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, std::string(kColumns) + " whose rows are not on this page: `" +
                                        later_line + "`.\n"))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "rows of different windows, of ")) << docs->results_md;

  // The window that ran the step starts after it, and its record comes first by name.
  DocsInputs both = later_inputs();
  both.run_records[std::string(kSteps3)] = later_record(kLaterWithdrawn, "2026-01-04T10:00:00Z");
  std::string& summary = both.run_records[std::string(kSummary)];
  summary = swapped(summary, "row " + std::string(kPlainLine) + "\n",
                    "row " + std::string(kPlainLine) + "\nrow " +
                        swapped(control_line, "steps-2", "steps-3") + "\n");
  const auto two = render_docs(both);
  ASSERT_TRUE(two.has_value()) << two.error();
  EXPECT_TRUE(has(two->results_md,
                  "`simd-math-inverse-normal-plain` (exit-1; the later record "
                  "[simd-rerun-steps-2.txt](" +
                      std::string(kSteps2) + "), of 2026-01-05, gives it as ran)"))
      << two->results_md;
  EXPECT_TRUE(has(two->results_md, "`), " + std::string(kApart) + " |\n")) << two->results_md;

  DocsInputs alone = later_inputs();
  std::string& record = alone.run_records[std::string(kSteps2)];
  record = later_record(kLaterRan.substr(0, kLaterRan.find('\n') + 1), "2026-01-05T10:00:00Z", 1);
  std::string& lines = alone.run_records[std::string(kSummary)];
  const std::string no_control =
      "no-control.20260105T100000Z control 2026-01-02 2026-01-05 simd-rerun-steps-2.txt none none";
  lines = swapped(lines, kControlLine, no_control);
  const auto uncontrolled = render_docs(alone);
  ASSERT_TRUE(uncontrolled.has_value()) << uncontrolled.error();
  EXPECT_TRUE(has(uncontrolled->results_md,
                  "It had no control: the difference between the two windows is not measured.\n"))
      << uncontrolled->results_md;
  EXPECT_TRUE(
      has(uncontrolled->results_md, "whose rows are not on this page: `" + no_control + "`.\n"))
      << uncontrolled->results_md;
}

// A host has one record of the run's 32 steps; a later window's record names only steps that one
// gives as withdrawn and none since as ran, and one control that one gives as ran, last; it is of
// the same two binaries, started after it and gives its own count of steps.
TEST(RunWindows, RefusesARecordThatIsNotAFirstOrARegisteredLaterOne) {
  const auto with = [](std::string_view record, std::string_view from, std::string_view to) {
    DocsInputs in = later_inputs();
    std::string& text = in.run_records[std::string(record)];
    text = swapped(text, from, to);
    return in;
  };
  const std::string at = std::string(kSteps2);
  DocsInputs second = later_inputs();
  second.run_records[std::string(kSteps3)] = first_record(kWithdrawnPlain);
  expect_refused(second, std::string(kSteps1) + " and " + std::string(kSteps3) +
                             " are both the record of the run's 32 steps on linux-zen1");
  DocsInputs no_first = later_inputs();
  no_first.run_records.erase(std::string(kSteps1));
  expect_refused(no_first, at + " is a later window's record, and linux-zen1 has no record of the "
                                "run's 32 steps");
  expect_refused(with(kSteps2, "simd-rerun-steps-named 1", "simd-rerun-steps-named 2"),
                 at + ": its record line is neither");
  expect_refused(with(kSteps1, "plain withdrawn cpu5-busy", "plain ran none"),
                 at + " names simd-math-inverse-normal-plain, which " + std::string(kSteps1) +
                     " gives as ran");
  DocsInputs again = later_inputs();
  again.run_records[std::string(kSteps3)] =
      later_record(swapped(std::string(kLaterWithdrawn), "20260104T100000Z 20260104T",
                           "20260106T100000Z 20260106T"),
                   "2026-01-06T10:00:00Z");
  expect_refused(again, std::string(kSteps3) + " names simd-math-inverse-normal-plain, which " +
                            at + " gives as ran");
  expect_refused(with(kSteps1,
                      "row simd-math-inverse-normal-plain withdrawn cpu5-busy 20260102T030001Z "
                      "20260102T030059Z\n",
                      ""),
                 at + " names simd-math-inverse-normal-plain, which is no step of");
  expect_refused(with(kSteps1, "philox-novec ran none", "philox-novec withdrawn cpu5-busy"),
                 at + ": its control simd-math-philox-novec is no step that " +
                     std::string(kSteps1) + " gives as ran");
  const std::string roles = ": each step of a later window is named, or the last is its control";
  expect_refused(with(kSteps2, "ran none named", "ran none control"),
                 at + ": step simd-math-inverse-normal-plain" + roles);
  expect_refused(with(kSteps2, "ran none control", "ran none again"),
                 at + ": step simd-math-philox-novec" + roles);
  expect_refused(with(kSteps2, "ran none named", "running none named"),
                 at + ": step simd-math-inverse-normal-plain is neither ran nor withdrawn");
  expect_refused(with(kSteps2, "steps: 2", "steps: 32"), at + ": it gives 32 steps and names 2");
  for (const auto& [binary, sha] :
       {std::pair{"binary_sha256", kRunBinary}, std::pair{"second_binary_sha256", kSecondBinary}}) {
    std::string refusal = at;
    refusal.append(": its ").append(binary).append(" is not that of ").append(kSteps1);
    for (const std::string_view when : {"_before: ", "_after: "}) {
      const std::string key = std::string("\n").append(binary).append(when);
      expect_refused(with(kSteps2, key + std::string(sha), key + std::string(64, 'c')), refusal);
    }
  }
  // The control is the one registered, and the header gives the host's software at both ends.
  expect_refused(with(kSteps2, "row simd-math-philox-novec simd-math-philox-novec",
                      "row simd-math-inverse-normal-novec simd-math-inverse-normal-novec"),
                 at +
                     ": its control is simd-math-inverse-normal-novec, not simd-math-philox-novec, "
                     "the one registered");
}

// `form` with each '@' of it as `word`.
std::string of_word(std::string_view form, std::string_view word) {
  std::string out;
  for (const char c : form) {
    out.append(c == '@' ? word : std::string_view(&c, 1));
  }
  return out;
}

// The header gives the kernel, libc6 and microcode at the window's start and at its end, on two
// lines or on one; a line on something else, or one with no value, is neither.
TEST(RunWindows, ALaterRecordGivesTheHostsSoftwareAtBothEnds) {
  const auto with = [](std::string_view word, std::string_view form) {
    DocsInputs in = later_inputs();
    std::string& text = in.run_records[std::string(kSteps2)];
    text =
        swapped(text, of_word("@_start: made-up-1\n@_end: made-up-1\n", word), of_word(form, word));
    return in;
  };
  for (const std::string_view word : {"kernel", "libc6", "microcode"}) {
    for (const std::string_view form :
         {"@_before: 7.1-a\n@_after: 7.1-b\n", "@: 7.1-a 7.1-b\n", "@: start 7.1-a, end 7.1-b\n",
          "@: before=7.1-a; after=7.1-b\n"}) {
      const auto docs = render_docs(with(word, form));
      EXPECT_TRUE(docs.has_value()) << word << ' ' << form << docs.error();
    }
    const std::string refusal = of_word(
        "simd-rerun-steps-2.txt: its header does not give the @ at its start and at its end", word);
    for (const std::string_view form :
         {"@_start: 7.1-a\n", "@_end: 7.1-a\n", "@_start: 7.1-a\n@_config: 7.1-b\n",
          "@_start: 7.1-a\n@_end: none\n", "@_start: 7.1-a\n@_end: unknown\n", "@: 7.1-a\n",
          "@: 7.1-a none\n", "@: start 7.1-a, end unknown\n", "@: end 7.1-a, start 7.1-b\n"}) {
      expect_refused(with(word, form), refusal);
    }
  }
}

// Each window ends after it started, each of its steps lies between the two, and a window starts
// after the one before it ended: the date the pages print is its steps'.
TEST(RunWindows, RefusesAWindowWhoseTimesAreNotItsSteps) {
  const auto with = [](std::string_view record, std::string_view from, std::string_view to) {
    DocsInputs in = later_inputs();
    std::string& text = in.run_records[std::string(record)];
    text = swapped(text, from, to);
    return in;
  };
  const std::string at = std::string(kSteps2);
  const std::string no_times =
      ": it does not give the UTC times its window started at and ended at";
  expect_refused(with(kSteps2, "started_at: 2026-01-05T10:00:00Z", "started_at: later"),
                 at + no_times);
  for (const std::string_view start :
       {"2026-13-45T10:00:00Z", "2026-02-29T10:00:00Z", "2026-01-05T24:00:00Z",
        "2026-01-05T10:60:00Z", "2026-01-05T10:00:60Z"}) {
    expect_refused(with(kSteps2, "2026-01-05T10:00:00Z\nended_at: 2026-01-05T10:30:00Z", start),
                   at + no_times);
  }
  expect_refused(with(kSteps2, "ended_at: 2026-01-05T10:30:00Z", "ended_at: later"), at + no_times);
  expect_refused(with(kSteps1, "ended_at: 2026-01-02T04:00:00Z", "ended_at: later"),
                 std::string(kSteps1) + no_times);
  DocsInputs dated = with(kSteps2, "started_at: 2026-01-05", "started_at: 2026-01-20");
  std::string& text = dated.run_records[at];
  text = swapped(text, "ended_at: 2026-01-05", "ended_at: 2026-01-20");
  expect_refused(dated, at + ": step simd-math-inverse-normal-plain started at 20260105T100000Z, "
                             "not within its window, 20260120T100000Z to 20260120T103000Z");
  expect_refused(with(kSteps2, "ended_at: 2026-01-05T10:30", "ended_at: 2026-01-05T10:01"),
                 at + ": step simd-math-philox-novec ended at 20260105T100150Z, not within");
  expect_refused(with(kSteps2, "20260105T100050Z ran", "none ran"),
                 at + ": step simd-math-inverse-normal-plain ended at none, not within");
  expect_refused(with(kSteps1, "ended_at: 2026-01-02T04:00", "ended_at: 2026-01-02T03:00"),
                 std::string(kSteps1) + ": step simd-math-philox-novec started at");
  expect_refused(with(kSteps1, "ended_at: 2026-01-02T04", "ended_at: 2026-01-05T11"),
                 at + ": it started at 2026-01-05T10:00:00Z, not after " + std::string(kSteps1) +
                     ", which ended at 20260105T110000Z");
  // A record cut in the middle of a row is no record.
  DocsInputs cut = later_inputs();
  std::string& record = cut.run_records[at];
  record.resize(record.rfind(" ran none control"));
  expect_refused(cut, at + ": ");
  record += '\n';
  expect_refused(cut, at + ": ");
}

// A record with no end, as a runner that was cut off leaves: its window ended with the last time
// its steps give.
TEST(RunWindows, AWindowCutOffIsReadToTheLastTimeItsStepsGive) {
  constexpr std::string_view kEnd1 = "\nended_at: 2026-01-02T04:00:00Z";
  constexpr std::string_view kEnd2 = "\nended_at: 2026-01-05T10:30:00Z";
  const auto with = [](std::string_view record, std::string_view from, std::string_view to) {
    DocsInputs in = later_inputs();
    std::string& text = in.run_records[std::string(record)];
    text = swapped(text, from, to);
    return in;
  };
  for (const std::string_view end : {"", "\nended_at: none"}) {
    for (const auto& [record, given] : {std::pair{kSteps1, kEnd1}, std::pair{kSteps2, kEnd2}}) {
      const auto docs = render_docs(with(record, given, end));
      EXPECT_TRUE(docs.has_value()) << record << end << docs.error();
    }
  }
  // Its steps are of the day from its start.
  DocsInputs in = with(kSteps2, kEnd2, "");
  std::string& text = in.run_records[std::string(kSteps2)];
  text = swapped(text, "20260105T100050Z ran", "20260106T100001Z ran");
  expect_refused(in, std::string(kSteps2) +
                         ": step simd-math-inverse-normal-plain ended at 20260106T100001Z, not "
                         "within its window, 20260105T100000Z to 20260106T100000Z");
  DocsInputs early = with(kSteps2, kEnd2, "");
  std::string& steps = early.run_records[std::string(kSteps2)];
  steps = swapped(steps, "20260105T100000Z 20260105T100050Z ran",
                  "20260105T095959Z 20260105T100050Z ran");
  expect_refused(early, std::string(kSteps2) + ": step simd-math-inverse-normal-plain started at");
  // The next window starts after the last time the cut one gives.
  DocsInputs overlap = with(kSteps1, kEnd1, "");
  std::string& first = overlap.run_records[std::string(kSteps1)];
  first = swapped(first, "started_at: 2026-01-02T03:00:00Z", "started_at: 2026-01-05T09:30:00Z");
  for (std::size_t i = first.find("20260102T03"); i != std::string::npos;
       i = first.find("20260102T03", i)) {
    first.replace(i, 11, "20260105T10");
  }
  expect_refused(overlap, std::string(kSteps2) +
                              ": it started at 2026-01-05T10:00:00Z, not after " +
                              std::string(kSteps1) + ", which ended at 20260105T100059Z");
}

// A step's file is that of the record it is taken from, stamped within the step there; a control's
// is never among the run's files, and no figures table reads it.
TEST(RunWindows, RefusesAFileThatIsNotTheStepsOrAControlsAmongTheRuns) {
  const std::string at = std::string(kSteps2);
  const std::string folder = "results/linux-zen1/";
  DocsInputs early = later_inputs();
  std::string& record = early.run_records[at];
  record =
      swapped(record, "20260105T100000Z 20260105T100050Z", "20260105T100002Z 20260105T100050Z");
  expect_refused(early, at + ": step simd-math-inverse-normal-plain: its file " +
                            std::string(kLaterPlain) + " is not within its step");
  DocsInputs other = later_inputs();
  other.files.push_back(corrected_file(kPlain, kOld, {"simd-math.inverse-normal-plain"}));
  expect_refused(other, folder + std::string(kPlain) +
                            " is a file of step simd-math-inverse-normal-plain, for which " + at +
                            " names " + std::string(kLaterPlain));
  DocsInputs lost = later_inputs(false);
  lost.files.erase(std::ranges::find(lost.files, std::string(kLaterPlain), &DocsFile::name));
  lost.verdicts = swapped(lost.verdicts, " results/linux-zen1/" + std::string(kLaterPlain), "");
  expect_refused(lost, at + " gives step simd-math-inverse-normal-plain as ran, and its file " +
                           folder + std::string(kLaterPlain) + " is not there");
  DocsInputs among = later_inputs();
  among.files.push_back(corrected_file(kControlFile, kOld, {"simd-math.philox-novec"}));
  expect_refused(among, folder + std::string(kControlFile) + " is the file of the control of " +
                            at + ": it is kept in records/, never among the run's files");
  DocsInputs read = later_inputs();
  const std::string control = folder + "records/" + std::string(kControlFile);
  read.figure_files[control] = "aadp-results 1\nsteady: 5210\n\n";
  read.benchmarks += "- `linux-zen1` again: 5210 steady.\n";
  read.benchmarks_figures = read.benchmarks_figures.value_or("") + "BENCHMARKS.md," +
                            std::to_string(line_number(read.benchmarks, "again: 5210 steady")) +
                            ",5210,field," + control + ",steady\n";
  expect_refused(read, control + " is the file of the control of " + at +
                           ": it is read for the summary's table of the windows alone");
}

// The summary's lines are held to the step records: a line for each step taken from a later window
// and for each control and no other, and the windows of a verdict's rows as the records give them.
TEST(RunWindows, TheSummarysWindowsAreTheStepRecords) {
  const auto with = [](std::string_view from, std::string_view to) {
    DocsInputs in = later_inputs();
    std::string& text = in.run_records[std::string(kSummary)];
    text = swapped(text, from, to);
    return in;
  };
  const std::string at = std::string(kSummary) + ": ";
  expect_refused(with("row " + std::string(kPlainLine) + "\n", ""),
                 at + "rerun_windows has no line of step simd-math-inverse-normal-plain");
  expect_refused(with("row " + std::string(kControlLine) + "\n", ""),
                 at + "rerun_windows has no line of the control of " + std::string(kSteps2));
  expect_refused(with("row simd-math-inverse-normal-plain step", "row simd-math-exp-plain step"),
                 at + "rerun_windows, simd-math-exp-plain: the host's step records take no such");
  const std::string wanted =
      "and the host's step records give different-windows:2026-01-02+2026-01-05";
  expect_refused(with("missed different-windows:2026-01-02+2026-01-05", "missed none"),
                 at + "rerun_verdicts, RNG-4: its windows are none, " + wanted);
  DocsInputs unsaid = later_inputs();
  unsaid.run_records[std::string(kSummary)] =
      summary_text("missed", "linux-zen1", testing::kCommit,
                   windows_table(line_rows({kPlainLine, kControlLine})));
  expect_refused(unsaid, at +
                             "rerun_verdicts, RNG-4: no cell windows of row RNG-4 in "
                             "rerun_verdicts, " +
                             wanted);
}

// A verdict row whose files are of two windows says so where the summary gives no figures beside
// it, and one whose files are of one window does not.
TEST(RunWindows, AVerdictRowOnFilesOfTwoWindowsSaysSo) {
  for (const bool two : {false, true}) {
    DocsInputs in = later_inputs();
    in.benchmarks += "\n### SIMD-9: lanes\n";
    state(in.benchmarks, "SIMD-9", "on `linux-zen1`: no efficiency claimed.");
    in.verdicts += "SIMD-9,linux-zen1,no efficiency claimed,none,files," +
                   (two ? run_files({kNovec, kLaterPlain}) : run_files({kLaterPlain})) + ",,,,\n";
    const auto docs = render_docs(in);
    ASSERT_TRUE(docs.has_value()) << docs.error();
    EXPECT_EQ(has(docs->results_md, "| its files hold " + std::string(kApart) + " |\n") ||
                  has(docs->results_md, "; its files hold " + std::string(kApart) + " |\n"),
              two)
        << docs->results_md;
  }
}

// The words a line of BENCHMARKS.md that reads two windows is refused without.
std::string needs_words(const DocsInputs& in, std::string_view part, std::string_view what) {
  return "BENCHMARKS.md: line " + std::to_string(line_number(in.benchmarks, part)) +
         std::string(what) + ": it needs the words \"" + std::string(kApart) + "\"";
}

constexpr std::string_view kReads =
    " reads rows of registered run 5 of different windows and does not say so";

// Rule (5) on BENCHMARKS.md: the line that states a verdict on rows of two windows says so, with
// both dates and the table's name.
TEST(RunWindows, ABenchmarksLineWhoseVerdictReadsTwoWindowsSaysSo) {
  const DocsInputs silent = later_inputs(false);
  expect_refused(silent, needs_words(silent, "47 scalar, missed",
                                     " states the verdict of RNG-4 on linux-zen1 (47 scalar), "
                                     "which reads rows of registered run 5 of different windows, "
                                     "and does not say so"));
  const std::string words(kApart);
  for (const std::string& part : {std::string("2026-01-02 and "), std::string("`rerun_windows`"),
                                  std::string("different windows")}) {
    DocsInputs in = later_inputs();
    in.benchmarks = swapped(in.benchmarks, words, swapped(words, part, ""));
    const auto docs = render_docs(in);
    ASSERT_FALSE(docs.has_value()) << part;
  }
  EXPECT_TRUE(render_docs(later_inputs()).has_value());
  // Words a reader does not see are not there: in a comment, closed on the line or not.
  const std::string_view verdict = "47 scalar, missed";
  DocsInputs closed = later_inputs(false);
  closed.benchmarks =
      swapped(closed.benchmarks, verdict, std::string(verdict) + " <!-- " + words + " -->");
  DocsInputs open = later_inputs(false);
  say_on_line(open, verdict, "<!-- " + words);
  for (const DocsInputs& hidden : {closed, open}) {
    expect_refused(hidden, needs_words(hidden, verdict,
                                       " states the verdict of RNG-4 on linux-zen1 (47 scalar), "
                                       "which reads rows of registered run 5 of different windows, "
                                       "and does not say so"));
  }
  // The pages by hand that are read elsewhere are given the row's words and the run's files.
  const auto docs = render_docs(later_inputs());
  ASSERT_TRUE(docs.has_value()) << docs.error();
  ASSERT_EQ(docs->windows.rows.size(), 1U);
  EXPECT_EQ(docs->windows.rows.front().target, "RNG-4");
  EXPECT_EQ(docs->windows.rows.front().words, words);
  const auto& files = docs->windows.files;
  EXPECT_EQ(files.at("results/linux-zen1/" + std::string(kLaterPlain)).window, 1U);
  EXPECT_EQ(files.at("results/linux-zen1/" + std::string(kNovec)).date, "2026-01-02");
  EXPECT_EQ(files.at("results/linux-zen1/records/" + std::string(kControlFile)).step, "");
  // With one window there is nothing to say.
  const auto one = render_docs(summary_inputs("missed", run_files({kNovec, kPlain})));
  ASSERT_TRUE(one.has_value()) << one.error();
  EXPECT_TRUE(one->windows.files.empty() && one->windows.rows.empty());
}

// So does a line that names files of two windows, and one whose rows of
// results/benchmarks-figures.csv read the two: files, or cells of the summary.
TEST(RunWindows, ABenchmarksLineWhoseFiguresReadTwoWindowsSaysSo) {
  const auto accepted = [](DocsInputs in, std::string_view part) {
    say_on_line(in, part, kApart);
    const auto docs = render_docs(in);
    EXPECT_TRUE(docs.has_value()) << docs.error();
  };
  DocsInputs named = later_inputs();
  named.benchmarks +=
      "\nThe two files are " + std::string(kNovec) + " and " + std::string(kLaterPlain) + ".\n";
  expect_refused(named, needs_words(named, "The two files", kReads));
  named.benchmarks =
      swapped(named.benchmarks, "The two files are", "Of " + std::string(kApart) + ", the two are");
  EXPECT_TRUE(render_docs(named).has_value());
  DocsInputs one = later_inputs();
  one.benchmarks += "\nThe file is " + std::string(kNovec) + ".\n";
  EXPECT_TRUE(render_docs(one).has_value());

  const std::string novec = "results/linux-zen1/" + std::string(kNovec);
  const std::string plain = "results/linux-zen1/" + std::string(kLaterPlain);
  const std::string summary(kSummary);
  const auto reading = [&](std::initializer_list<std::string> rows) {
    DocsInputs in = later_inputs();
    in.figure_files[novec] = "aadp-results 1\nsteady: 5210\n\n";
    in.figure_files[plain] = "aadp-results 1\nsteady: 4830\n\n";
    in.figure_files[summary] =
        in.run_records.at(summary) +
        record_table("rerun_figures", "column cycles text none\n",
                     "row simd-math-inverse-normal-novec.time 5210\n"
                     "row inverse-normal-plain 4830\n") +
        record_table("rerun_filed", "column file text none\ncolumn cycles text none\n",
                     "row a " + std::string(kLaterPlain) + " 4830\n") +
        say_windows(record_table("rerun_simd1_pricing",
                                 "column over_scalar_as_built text none\n"
                                 "column over_scalar_vectorisers_off text none\n",
                                 "row simd-european 2.39 2.61\n"),
                    "column over_scalar_vectorisers_off text none\n",
                    "row simd-european 2.39 2.61") +
        say_windows(record_table("rerun_forms_predicted",
                                 "column a_row text none\ncolumn a text none\n"
                                 "column b_row text none\ncolumn b text none\n"
                                 "column difference text none\n",
                                 "row plain-and-novec inverse-normal-plain 48.31 "
                                 "inverse-normal-novec 52.11 0.073\n"),
                    "column difference text none\n",
                    "row plain-and-novec inverse-normal-plain 48.31 inverse-normal-novec 52.11 "
                    "0.073");
    std::string numbers;
    std::string cells;
    in.benchmarks += "- `linux-zen1` gives LINE.\n";
    const std::string at = std::to_string(line_number(in.benchmarks, "gives LINE"));
    for (const std::string& row : rows) {
      numbers += (numbers.empty() ? "" : " beside ") + row.substr(0, row.find(','));
      cells.append("BENCHMARKS.md,").append(at).append(",").append(row).append("\n");
    }
    in.benchmarks = swapped(in.benchmarks, "LINE", numbers);
    in.benchmarks_figures = in.benchmarks_figures.value_or("") + cells;
    return in;
  };
  const std::string novec_file = "5210,field," + novec + ",steady";
  const std::string plain_file = "4830,field," + plain + ",steady";
  const std::string novec_cell =
      "5210,cell," + summary + ",rerun_figures;simd-math-inverse-normal-novec.time;cycles";
  const std::string plain_cell =
      "4830,cell," + summary + ",rerun_figures;inverse-normal-plain;cycles";
  const std::string filed_cell = "4830,cell," + summary + ",rerun_filed;a;cycles";
  const std::string both = "5210 beside 4830";
  for (const auto& rows : {std::pair{novec_file, plain_file}, std::pair{novec_cell, plain_cell},
                           std::pair{novec_file, plain_cell}, std::pair{novec_cell, filed_cell}}) {
    const DocsInputs in = reading({rows.first, rows.second});
    expect_refused(in, needs_words(in, both, kReads));
    accepted(in, both);
  }
  for (const std::string& row : {novec_file, plain_file, novec_cell, plain_cell, filed_cell}) {
    const auto docs = render_docs(reading({row}));
    EXPECT_TRUE(docs.has_value()) << row << ": " << docs.error();
  }
  // A cell that reads both windows of its line of the summary, alone.
  const auto cell = [&summary](std::string_view text, std::string_view cells) {
    return std::string(text) + ",cell," + summary + "," + std::string(cells);
  };
  for (const auto& [text, cells] :
       {std::pair{"2.61", "rerun_simd1_pricing;simd-european;over_scalar_vectorisers_off"},
        std::pair{"0.073", "rerun_forms_predicted;plain-and-novec;difference"}}) {
    const DocsInputs in = reading({cell(text, cells)});
    const std::string part = std::string("gives ").append(text);
    expect_refused(in, needs_words(in, part, kReads));
    accepted(in, part);
  }
  // One that reads one window's step of such a line, and the compiler's record, which is of the
  // build, ask for nothing; but two such cells, of a step of each window, do.
  const std::string a = cell("48.31", "rerun_forms_predicted;plain-and-novec;a");
  const std::string b = cell("52.11", "rerun_forms_predicted;plain-and-novec;b");
  const std::string judged = cell("52.1", "rerun_verdicts;RNG-4;novec");
  const std::string beside = cell("48.3", "rerun_verdicts;RNG-4;plain");
  const std::string width = cell("4", "rerun_record;inverse-normal-plain;width");
  const std::string built = cell("2.39", "rerun_simd1_pricing;simd-european;over_scalar_as_built");
  for (const auto& rows :
       {std::pair{novec_file, width}, std::pair{novec_file, built}, std::pair{novec_file, b},
        std::pair{plain_file, a}, std::pair{novec_file, judged}, std::pair{plain_file, beside}}) {
    const auto docs = render_docs(reading({rows.first, rows.second}));
    EXPECT_TRUE(docs.has_value()) << rows.second << ": " << docs.error();
  }
  for (const auto& rows : {std::pair{a, b}, std::pair{judged, beside}}) {
    const DocsInputs in = reading({rows.first, rows.second});
    expect_refused(in, needs_words(in, " beside ", kReads));
  }
  const DocsInputs control =
      reading({"5210.5,cell," + summary +
               ",rerun_windows;simd-math-philox-novec.20260105T100000Z;later_mean"});
  expect_refused(control, needs_words(control, "gives 5210.5", kReads));
}

// The folder's line names the control's file with what the page has of it, not among the files no
// table reads.
TEST(RunWindows, TheFoldersLineSaysTheControlsFileIsRead) {
  DocsInputs in = later_inputs();
  in.folders_table = "folder,what,explained\nrecords,the records,docs/NOTES.md\n";
  in.folders = {{.host_dir = "linux-zen1", .name = "records", .files = 6}};
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md, "[" + std::string(kControlFile) +
                                        "](results/linux-zen1/records/" +
                                        std::string(kControlFile) +
                                        "), for its figures in the summary's table of the windows "
                                        "(`rerun_windows`), copied from there"))
      << docs->results_md;
}

// The second build is read from the run's own record though a later window's stands beside it, and
// SIMD-1's ratio over its scalar row says when that row is of a later window than the lanes.
TEST(RunWindows, SimdOnesRatioOverALaterWindowsSecondBuildSaysSo) {
  constexpr std::string_view kBuilt = "simd-european-20260102T030413Z.txt";
  constexpr std::string_view kOff = "simd-european-scalar-vectorisers-off-20260105T100001Z.txt";
  DocsInputs in = summary_inputs("missed", run_files({kNovec, kPlain}));
  in.benchmarks += "\n### SIMD-1: lanes\n";
  state(in.benchmarks, "SIMD-1", "on `linux-zen1`: no efficiency claimed.");
  in.verdicts +=
      "SIMD-1,linux-zen1,no efficiency claimed,none,files," + run_files({kNovec}) + ",,,,\n";
  in.files.push_back(
      corrected_file(kBuilt, kOld, {"simd-european.scalar", "simd-european.lanes-1"}));
  in.files.push_back(corrected_file(kOff, kNew, {"simd-european.scalar"}, kSecondFlags));
  in.run_records[std::string(kUnitRecord)] = unit_record_text();
  in.run_records[std::string(kSteps1)] = first_record(
      "row simd-european ran none\nrow simd-math-inverse-normal-novec ran none\n"
      "row simd-math-inverse-normal-plain ran none\n"
      "row simd-math-inverse-normal-lanes-4 ran none\n"
      "row simd-european-scalar-vectorisers-off withdrawn exit-9\n");
  in.run_records[std::string(kSteps2)] =
      later_record("row simd-european-scalar-vectorisers-off " + std::string(kOff) +
                       " 20260105T100000Z 20260105T100050Z ran none named\n",
                   "2026-01-05T10:00:00Z", 1);
  const std::string line =
      "simd-european-scalar-vectorisers-off step 2026-01-02 2026-01-05 simd-rerun-steps-2.txt ran "
      "none";
  const std::string tables =
      swapped(std::string(kSimd1Tables), "row simd-european 2.39 not-judged 1.1 unit-loop\n",
              "row simd-european 2.39 2.6 1.1 none\n") +
      windows_table(line_rows({line,
                               "no-control.20260105T100000Z control 2026-01-02 2026-01-05 "
                               "simd-rerun-steps-2.txt none none"}));
  const std::string summary =
      say_windows(summary_text("missed", "linux-zen1", testing::kCommit, tables),
                  "column plain_vectorised text none\ncolumn verdict text none\n",
                  "row RNG-4 cycles 52.1 48.3 yes missed", "none");
  const std::string reason = "column over_lanes_1 text none\ncolumn reason text none\n";
  in.run_records[std::string(kSummary)] =
      say_windows(summary, reason, "row simd-european 2.39 2.6 1.1 none");
  const auto docs = render_docs(in);
  ASSERT_TRUE(docs.has_value()) << docs.error();
  EXPECT_TRUE(has(docs->results_md,
                  "the scalar with the vectorisers off (two binaries of one commit) 2.6, " +
                      std::string(kApart) + ", one lane 1.1 |\n"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md,
                  "no straight-line packing in the pricer's unit; in the summary's table of the "
                  "windows (`rerun_windows`" +
                      std::string(kColumns) + ": `" + line + "` | "))
      << docs->results_md;
  EXPECT_FALSE(has(docs->results_md, "`inverse_normal.hpp:52`), rows of different"))
      << docs->results_md;
  in.run_records[std::string(kSummary)] =
      say_windows(summary, reason, "row simd-european 2.39 2.6 1.1 none", "none");
  expect_refused(in, std::string(kSummary) +
                         ": rerun_simd1_pricing, simd-european: its windows are none, and the "
                         "host's step records give different-windows:2026-01-02+2026-01-05");
  // Where the second build's rows are not published, the line of its step stands under the records.
  in.run_records[std::string(kUnitRecord)] =
      unit_record_text("row loop-1 aadp::pricer::RunBatches draws.hpp:39 4\n");
  in.run_records[std::string(kSummary)] =
      say_windows(swapped(summary, "2.39 2.6 1.1 none\n", "2.39 not-judged 1.1 unit-loop\n"),
                  reason, "row simd-european 2.39 not-judged 1.1 unit-loop", "none");
  const auto absent = render_docs(in);
  ASSERT_TRUE(absent.has_value()) << absent.error();
  EXPECT_TRUE(has(absent->results_md,
                  std::string(kColumns) + " whose rows are not on this page: `" + line + "`; `no-"))
      << absent->results_md;
}

// A file's cv that is not a number at or above zero, or a row given two cv aggregates, is refused;
// so is a line of results/unsteady-sentences.csv before the header that is not it, one with fewer
// than six fields or a field that is not what its column holds, a sheet with no header, and a
// second row of one row giving the same marked words.
TEST(Unsteady, AMalformedCvOrSheetLineIsRefused) {
  const auto file_with = [](std::string_view cv) {
    DocsInputs in = citing({"s.txt"});
    in.files.push_back(corrected_file(
        "s.txt", kOld, {"simd-european.scalar", "simd-european.lanes-1", "simd-european.lanes-4"},
        kFirstFlags, {{"simd-european.scalar", cv}}));
    return in;
  };
  expect_refused(file_with("-0.1"), "simd-european.scalar's cv is not a number");
  expect_refused(file_with(R"("x")"), "simd-european.scalar's cv is not a number");
  expect_refused(file_with(R"(0.01}, {"run_name": "simd-european.scalar/manual_time", )"
                           R"("aggregate_name": "cv", "time_unit": "ns", "real_time": 0.02)"),
                 "simd-european.scalar has two cv aggregates");
  const auto sheet = [](std::string text) {
    DocsInputs in = unsteady_price();
    in.unsteady_sentences = std::move(text);
    return in;
  };
  const std::string row = "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,";
  const std::string at = "results/unsteady-sentences.csv: line ";
  expect_refused(sheet("target,host,file,row,kind\n" + row + "not-read,a\n"),
                 at + "1 is not the header");
  expect_refused(sheet(std::string(kSheetHeader) + row + "not-read\n"),
                 at + "2 has fewer than six fields");
  expect_refused(sheet(std::string(kSheetHeader) + row + "unread,a\n"),
                 at + "2: not a target, a host, a file of its folder, a row, marked or not-read, "
                      "and words");
  expect_refused(sheet("# a comment alone\n"), "results/unsteady-sentences.csv has no header");
  const std::string marked = row + "marked,met (unsteady, cv 22.8%)\n";
  expect_refused(sheet(std::string(kSheetHeader) + marked + marked),
                 at + "3: a second row for w.price");
}

// The holds paragraph counts BENCHMARKS.md's marks and names, by its figure and its place, each
// that no marked row of results/unsteady-sentences.csv holds on a Measured line of the row's
// target and host: a held mark is not named; the sheet's words off a Measured line hold nothing;
// a digit inside a name is no figure.
TEST(Unsteady, TheHoldsParagraphNamesEachMarkTheSheetDoesNotHold) {
  DocsInputs in = unsteady_price();
  in.unsteady_sentences = std::string(kSheetHeader) +
                          "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,marked,met "
                          "(unsteady, cv 22.8%)\n" +
                          std::string(kOtherSheetRows);
  in.benchmarks = swapped(in.benchmarks, "2 on scalar code, met;",
                          "2 on scalar code, met (unsteady, cv 22.8%);");
  const auto held = render_docs(in);
  ASSERT_TRUE(held.has_value()) << held.error();
  EXPECT_TRUE(has(held->results_md,
                  "from that row; each of BENCHMARKS.md's 1 mark \"(unsteady, cv "
                  "X.X%)\" is read so; nor the reason"))
      << held->results_md;

  in.benchmarks = swapped(in.benchmarks, "met (unsteady, cv 22.8%); on lanes it misses.\n",
                          "met (unsteady, cv 22.8%); on lanes it misses.\n\nA note: 7.5, met "
                          "(unsteady, cv 22.8%).\n");
  in.benchmarks += "\n## Notes\n\nThe 9.75 of `w2x` (unsteady, cv 22.8%).\n";
  const auto named = render_docs(in);
  ASSERT_TRUE(named.has_value()) << named.error();
  EXPECT_TRUE(has(named->results_md,
                  "from that row; of BENCHMARKS.md's 3 marks \"(unsteady, cv "
                  "X.X%)\", no check reads 2: the 7.5 under AAD-1, the 9.75 in the section "
                  "\"Notes\"; nor the reason"))
      << named->results_md;
}

// unsteady_price() with AAD-1's marked sheet row on the words `words`, its Measured line ending
// in "; price 2.0 ms (unsteady, cv 22.8%)" and then `more`, and `page` added to BENCHMARKS.md.
DocsInputs marked_price(std::string_view words, std::string_view more = "",
                        std::string_view mc1 = "the line gives no figure") {
  DocsInputs in = unsteady_price();
  in.unsteady_sentences =
      std::string(kSheetHeader) + "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,marked," +
      std::string(words) +
      "\nAAD-5,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,the line reads the tape\n"
      "MC-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read," +
      std::string(mc1) +
      "\nMEM-4,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,the line reads no time\n";
  in.benchmarks =
      swapped(in.benchmarks, "on lanes it misses.\n",
              "on lanes it misses; price 2.0 ms (unsteady, cv 22.8%)" + std::string(more) + ".\n");
  return in;
}

std::string clause_of(const DocsInputs& in) {
  const auto docs = render_docs(in);
  if (!docs) {
    return docs.error();
  }
  constexpr std::string_view kBefore = "another row of the table reads from that row; ";
  const std::size_t from = docs->results_md.find(kBefore);
  const std::size_t to = docs->results_md.find(" nor the reason", from);
  return from == std::string::npos || to == std::string::npos
             ? std::string("no clause")
             : docs->results_md.substr(from + kBefore.size(), to - from - kBefore.size());
}

// `in` with the Measured line of `id` on linux-zen1, "on `linux-zen1`: missed.", ending instead in
// "; price 2.0 ms (unsteady, cv 22.8%)".
void price_on(DocsInputs& in, std::string_view id) {
  constexpr std::string_view kMissed = "on `linux-zen1`: missed.\n";
  const std::size_t at = in.benchmarks.find(kMissed, in.benchmarks.find("### " + std::string(id)));
  in.benchmarks.replace(at, kMissed.size(),
                        "on `linux-zen1`: missed; price 2.0 ms (unsteady, cv 22.8%).\n");
}

constexpr std::string_view kPrice = "price 2.0 ms (unsteady, cv 22.8%)";

// Each condition of a held mark decides a case of its own: the mark stands inside the marked
// words (not after them on the line), on a Measured line of the row's host and of its target, and
// the row is marked, not not-read. A page with no mark says so.
TEST(Unsteady, EachConditionOfAHeldMarkDecidesItsCase) {
  EXPECT_EQ(clause_of(marked_price(kPrice)),
            "each of BENCHMARKS.md's 1 mark \"(unsteady, cv X.X%)\" is read so;");
  // After the words on their own line.
  EXPECT_EQ(clause_of(marked_price(kPrice, ", 7.5 (unsteady, cv 22.8%)")),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 7.5 under "
            "AAD-1;");
  // The words on a Measured line of another host of the same target.
  DocsInputs host = marked_price(kPrice);
  state(host.benchmarks, "AAD-1", "on `mac-m4max`: price 2.0 ms (unsteady, cv 22.8%).");
  host.files.push_back(
      {.host_dir = "mac-m4max", .name = "m.txt", .text = results_text("mac-m4max", section())});
  host.verdicts += "AAD-1,mac-m4max,,none,files,results/mac-m4max/m.txt,,,,\n";
  EXPECT_EQ(clause_of(host),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 2.0 under "
            "AAD-1;");
  // The words on a Measured line of another target of the same host.
  DocsInputs target = marked_price(kPrice);
  price_on(target, "AAD-5");
  EXPECT_EQ(clause_of(target),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 2.0 under "
            "AAD-5;");
  // A not-read row whose words stand on its own Measured line.
  DocsInputs kind = marked_price(kPrice, "", kPrice);
  price_on(kind, "MC-1");
  EXPECT_EQ(clause_of(kind),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 2.0 under "
            "MC-1;");
  DocsInputs none = unsteady_price();
  none.unsteady_sentences = std::string(kSheetHeader) +
                            "AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,no line "
                            "gives a figure of the primal alone\n" +
                            std::string(kOtherSheetRows);
  EXPECT_EQ(clause_of(none), "BENCHMARKS.md has no mark \"(unsteady, cv X.X%)\";");
}

// A mark is held only by the row it is the mark of: words that hold another row's whole mark are
// refused, naming the row (the case of RNG-4's line, a `log` figure after the inverse normal's);
// and a mark the words end inside is not held by them unless its cv is the row's own.
TEST(Unsteady, AMarkIsHeldOnlyByItsOwnRow) {
  constexpr std::string_view kLog = ": `log` at 4 lanes 23.4 (unsteady, cv 14.4%)";
  expect_refused(marked_price(std::string(kPrice) + std::string(kLog), kLog),
                 "results/unsteady-sentences.csv: w.price of results/linux-zen1/a.txt under AAD-1 "
                 "on linux-zen1: the words hold the mark \"(unsteady, cv 14.4%)\", which is not "
                 "the row's own \"(unsteady, cv 22.8%)\"");
  EXPECT_EQ(clause_of(marked_price(std::string(kPrice) + ": `log` at 4 lanes 23.4 (unsteady, cv 1",
                                   kLog)),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 23.4 under "
            "AAD-1;");
}

// The figure named beside a mark no check reads is the number whole as the page writes it, its
// thousands commas, exponent, sign or unit letters with it; a mark after no such figure is
// refused with its line.
TEST(Unsteady, TheFigureBesideAMarkIsNamedWholeOrTheMarkIsRefused) {
  DocsInputs in = marked_price(kPrice);
  in.benchmarks +=
      "\n## Notes\n\nThe 4,194,304 (unsteady, cv 22.8%), 1.13e+05 (unsteady, cv "
      "22.8%), x -0.3 (unsteady, cv 22.8%) and 2.5x (unsteady, cv 22.8%).\n";
  EXPECT_EQ(clause_of(in),
            "of BENCHMARKS.md's 5 marks \"(unsteady, cv X.X%)\", no check reads 4: the 4,194,304 "
            "in the section \"Notes\", the 1.13e+05 in the section \"Notes\", the -0.3 in the "
            "section \"Notes\", the 2.5x in the section \"Notes\";");
  for (const std::string_view bad :
       {"The 1,23 (unsteady, cv 22.8%).", "(unsteady, cv 22.8%) alone.",
        "The 8bb2116 (unsteady, cv 22.8%)."}) {
    DocsInputs refused = marked_price(kPrice);
    refused.benchmarks += "\n## Notes\n\n" + std::string(bad) + "\n";
    expect_refused(refused, "BENCHMARKS.md: line " +
                                std::to_string(line_number(refused.benchmarks, bad)) +
                                ": the mark \"(unsteady, cv 22.8%)\" stands after no figure "
                                "written whole");
  }
  // A figure in a code span is refused, not passed over to the number before it; a name in
  // backticks with no number written whole in it is passed over.
  DocsInputs code = marked_price(kPrice);
  code.benchmarks += "\n## Notes\n\nThe 7.5 and `2.53` (unsteady, cv 22.8%).\n";
  expect_refused(code, "BENCHMARKS.md: line " +
                           std::to_string(line_number(code.benchmarks, "`2.53`")) +
                           ": the mark \"(unsteady, cv 22.8%)\" stands after the figure `2.53` in "
                           "a code span, and the page writes its figures plain");
  DocsInputs name = marked_price(kPrice);
  name.benchmarks += "\n## Notes\n\nThe 7.5 of `w2x` (unsteady, cv 22.8%).\n";
  EXPECT_EQ(clause_of(name),
            "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 7.5 in the "
            "section \"Notes\";");
}

// A quote of results/stated.csv that is a piece of a marked row's words carries their mark.
TEST(Unsteady, AQuoteOfMarkedWordsKeepsTheirMark) {
  DocsInputs in = marked_price("2 on scalar code, met (unsteady, cv 22.8%)");
  in.benchmarks = swapped(in.benchmarks, "2 on scalar code, met;",
                          "2 on scalar code, met (unsteady, cv 22.8%);");
  expect_refused(in,
                 "results/stated.csv: the quote \"2 on scalar code, met\" of AAD-1 on "
                 "linux-zen1 is a piece of the words \"2 on scalar code, met (unsteady, cv "
                 "22.8%)\" of results/unsteady-sentences.csv without their mark (unsteady, "
                 "cv 22.8%)");
  quote(in, "AAD-1,linux-zen1,scalar", "2 on scalar code, met (unsteady, cv 22.8%)");
  expect_rendered(in);
}

// The note of a row that states no verdict, in the verdicts table and copied under a workload's
// heading, carries the mark of each unsteady row of the files it cites directly after that row's
// time, and names the rows after it, as in the verdicts table; its numbers are still counted with
// the notes.
DocsInputs none_row_noted(std::string_view note) {
  const std::string row = "AAD-8,linux-zen1,,none,files,results/linux-zen1/a.txt,,,,";
  DocsInputs in = marked_price(kPrice);
  const auto a = std::ranges::find(in.files, std::string("a.txt"), &DocsFile::name);
  a->text = results_text("linux-zen1", section("AAD-1, AAD-5, MC-1, AAD-8"), "2026-01-02T03:04:06Z",
                         "2e6", {"baseline", "SSE2"}, "0.228");
  in.verdicts = swapped(in.verdicts, row + "\n", row + std::string(note) + "\n");
  return in;
}

TEST(Unsteady, ACopiedNoteOfARowWithNoVerdictCarriesTheMark) {
  const std::string note = "price took 2 ms, read beside 2.5 with care, 7 of 8 checks";
  const auto docs = render_docs(none_row_noted(note));
  ASSERT_TRUE(docs.has_value()) << docs.error();
  constexpr std::string_view kMarked =
      "price took 2 (unsteady, cv 22.8%) ms, read beside 2.5 with care, 7 of 8 checks; a file it "
      "cites has an unsteady row: `w.price` of a.txt (unsteady, cv 22.8%)";
  EXPECT_TRUE(has(docs->results_md,
                  "The note of AAD-8's verdict row on `linux-zen1` "
                  "([Verdicts](#verdicts)): " +
                      std::string(kMarked) + ".\n\n"))
      << docs->results_md;
  EXPECT_TRUE(has(docs->results_md, std::string(kMarked) + " |\n")) << docs->results_md;
  const auto notes =
      std::ranges::find(docs->inventory, std::string("verdict rows' notes"), &InventoryRow::kind);
  ASSERT_NE(notes, docs->inventory.end());
  EXPECT_EQ(notes->numbers, 2 * count_numbers(note));
}

// A note of a row that states no verdict that does not give an unsteady row's time exactly once
// as a number of its own is refused, naming the row: the mark has no one place to stand.
TEST(Unsteady, ANoteGivingAnUnsteadyRowsTimeOtherThanOnceIsRefused) {
  for (const auto& [note, times] : std::vector<std::pair<std::string, std::string>>{
           {"read beside 2.5 with care, 7 of 8 checks", "0"},
           {"price took 2 ms, then 2 ms again", "2"}}) {
    expect_refused(
        none_row_noted(note),
        "results/verdicts.csv: the note of AAD-8 on linux-zen1 gives the time of w.price "
        "of results/linux-zen1/a.txt (2 ms) " +
            times +
            " times as a number of its own, and its mark (unsteady, cv 22.8%) stands "
            "directly after it once");
  }
}

// On a line results/benchmarks-figures.csv covers, a `cv` row whose text is a mark's cv, read from
// the file of the mark's row, holds the mark that follows a figure of that row, and no other; a
// ratio row reading an unsteady row's times holds its figure to carry the mark.
TEST(Unsteady, ACvRowOfACoveredLineHoldsItsMark) {
  const std::string novec = "results/linux-zen1/" + std::string(kNovec);
  const std::string cell =
      "BENCHMARKS.md,<line>,52.1,cell," + std::string(kSummary) + ",rerun_verdicts;RNG-4;novec\n";
  const auto with = [&](std::string_view words, std::string_view rows) {
    DocsInputs in = figure_inputs(std::string(kBarRow) + cell + std::string(rows));
    DocsFile& file = *std::ranges::find(in.files, std::string(kNovec), &DocsFile::name);
    file = corrected_file(kNovec, kOld, {"simd-math.inverse-normal-novec"}, kFirstFlags,
                          {{"simd-math.inverse-normal-novec", "0.146"}});
    in.figure_files[novec] = file.text;
    in.unsteady_sentences = std::string(kSheetHeader) + "RNG-4,linux-zen1," + novec +
                            ",simd-math.inverse-normal-novec,not-read,the line gives the "
                            "summary's figures\n";
    const std::string tail = " 52.1 cycles none yes none\n";
    in.run_records[std::string(kSummary)] = summary_text(
        "missed", "linux-zen1", testing::kCommit,
        record_table("rerun_rows", kRerunRowsColumns,
                     "row simd-math-inverse-normal-novec " + std::string(kNovec) +
                         " 100 0.146 yes" + tail + "row simd-math-inverse-normal-plain " +
                         std::string(kPlain) + " 100 0.01 no" + tail));
    in.figure_files[std::string(kSummary)] = in.run_records[std::string(kSummary)];
    in.benchmarks = swapped(in.benchmarks, "at 52.1 cycles a value;",
                            "at 52.1 cycles a value" + std::string(words) + ";");
    return in;
  };
  const std::string cv =
      "BENCHMARKS.md,<line>,14.6,cv," + novec + ",simd-math.inverse-normal-novec\n";
  const std::string ratio = "BENCHMARKS.md,<line>,1.00,ratio," + novec +
                            ",simd-math.inverse-normal-novec;simd-math.inverse-normal-novec\n";
  // The mark after a figure of the cv row's own row (the ratio 1.00 of it) is held.
  EXPECT_EQ(clause_of(with(", 1.00 (unsteady, cv 14.6%) of itself", ratio + cv)),
            "each of BENCHMARKS.md's 1 mark \"(unsteady, cv X.X%)\" is read so;");
  // A stray mark of the same cv after a steady figure (the summary's 52.1) is not held by the cv
  // row, which holds the one after its own row's figure.
  EXPECT_EQ(
      clause_of(with(" (unsteady, cv 14.6%), 1.00 (unsteady, cv 14.6%) of itself", ratio + cv)),
      "of BENCHMARKS.md's 2 marks \"(unsteady, cv X.X%)\", no check reads 1: the 52.1 under "
      "RNG-4;");
  EXPECT_EQ(clause_of(with(" (unsteady, cv 14.6%)", cv)),
            "of BENCHMARKS.md's 1 mark \"(unsteady, cv X.X%)\", no check reads 1: the 52.1 under "
            "RNG-4;");
  EXPECT_EQ(clause_of(with(" (unsteady, cv 14.6%)", "BENCHMARKS.md,<line>,14.6,literal,,a cv\n")),
            "of BENCHMARKS.md's 1 mark \"(unsteady, cv X.X%)\", no check reads 1: the 52.1 under "
            "RNG-4;");
  // A cv row that reads the cv at another precision holds no mark, not even the one after its own
  // row's figure.
  EXPECT_EQ(clause_of(with(
                ", 1.00 (unsteady, cv 14.6%) of itself, cv 15%",
                ratio + "BENCHMARKS.md,<line>,14.6,literal,,a cv\nBENCHMARKS.md,<line>,15,cv," +
                    novec + ",simd-math.inverse-normal-novec\n")),
            "of BENCHMARKS.md's 1 mark \"(unsteady, cv X.X%)\", no check reads 1: the 1.00 under "
            "RNG-4;");
  // A ratio of the unsteady row's times (the row over itself, 1.00) carries its mark.
  const DocsInputs unmarked = with(", 1.00 of itself", ratio);
  expect_refused(unmarked, "1.00 reads an unsteady row of " + novec + ", and line " +
                               std::to_string(line_number(unmarked.benchmarks, "at 52.1")) +
                               " of BENCHMARKS.md does not give it the mark (unsteady, cv 14.6%) "
                               "after it in its cell, with no other number between");
  expect_rendered(with(", 1.00 (unsteady, cv 14.6%) of itself", ratio + cv));
}

// A line of results/unsteady-sentences.csv that one field makes wrong is refused, naming the line.
void expect_sheet_line_refused(std::string_view line) {
  DocsInputs in = unsteady_price();
  in.unsteady_sentences = std::string(kSheetHeader) + std::string(line) + "\n";
  expect_refused(in,
                 "results/unsteady-sentences.csv: line 2: not a target, a host, a file of its "
                 "folder, a row, marked or not-read, and words");
}

TEST(Unsteady, ASheetRowWhoseTargetIsNoTargetIdIsRefused) {
  expect_sheet_line_refused("aad-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,a");
}

TEST(Unsteady, ASheetRowOfAnUnknownHostIsRefused) {
  expect_sheet_line_refused("AAD-1,linux-zen9,results/linux-zen9/a.txt,w.price,not-read,a");
}

TEST(Unsteady, ASheetRowWhoseFileIsNotInItsHostsFolderIsRefused) {
  expect_sheet_line_refused("AAD-1,linux-zen1,results/mac-m4max/a.txt,w.price,not-read,a");
}

TEST(Unsteady, ASheetRowNamingNoRowIsRefused) {
  expect_sheet_line_refused("AAD-1,linux-zen1,results/linux-zen1/a.txt,,not-read,a");
}

TEST(Unsteady, ASheetRowWithNoWordsIsRefused) {
  expect_sheet_line_refused("AAD-1,linux-zen1,results/linux-zen1/a.txt,w.price,not-read,");
}

}  // namespace
}  // namespace aadp::results
