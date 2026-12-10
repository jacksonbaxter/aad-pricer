// Runs the real binaries, because the refusals only matter if they survive the tools around
// them: exit status, the stated reason, and no output file on refusal.
#include <gtest/gtest.h>
#include <sys/resource.h>
#include <sys/wait.h>  // IWYU pragma: keep
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <string_view>

#include "fixtures.hpp"
#include "git_environment.hpp"
#include "results/results_file.hpp"

#ifdef __APPLE__
#include <sys/sysctl.h>

#include <cstddef>
#endif

namespace aadp::testing {
namespace {

namespace fs = std::filesystem;

const std::string kFastArgs = " --batches=200 --repetitions=2 --warmup-ms=1 --gb-warmup-s=0.001";

fs::path fresh_dir() {
  const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
  const fs::path dir =
      fs::path(AADP_TEST_SCRATCH) / (std::string(info->test_suite_name()) + "_" + info->name());
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

int run(const std::string& command) {
  const int status = std::system(command.c_str());
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::string slurp(const fs::path& path) {
  const std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

std::string quoted(const fs::path& path) { return "'" + path.string() + "'"; }

std::string stderr_to_file(const fs::path& dir) { return " 2>" + quoted(dir / "err.txt"); }

// Every refusal of a tool shares its exit status, so a test of one refusal has to read the reason
// too, or it passes when the tool stops for something else.
void expect_reason(const fs::path& dir, std::string_view reason) {
  const std::string said = slurp(dir / "err.txt");
  EXPECT_NE(said.find(reason), std::string::npos) << "wanted: " << reason << "\nsaid: " << said;
}

std::string short_name() {
  std::array<char, 256> name{};
  gethostname(name.data(), name.size() - 1);
  const std::string_view view(name.data());
  return std::string(view.substr(0, view.find('.')));
}

std::string host_label(const fs::path& dir) {
  EXPECT_EQ(run(std::string(AADP_STAMP_BIN) + " --print-host-label > " + quoted(dir / "label")), 0);
  std::string label = slurp(dir / "label");
  while (label.ends_with('\n')) {
    label.pop_back();
  }
  return label;
}

std::string selftest(const fs::path& out, const std::string& args) {
  return std::string(AADP_SELFTEST_BIN) + " --source-root=" + quoted(out.parent_path()) + args +
         " > " + quoted(out);
}

TEST(HarnessSelftest, WritesACompleteRawFile) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  EXPECT_TRUE(results::missing_keys(*file, results::kRunHeaderKeys).empty());
  EXPECT_TRUE(results::missing_keys(*file, results::kPerfHeaderKeys).empty());
  EXPECT_EQ(file->value("claim"), "none");
  EXPECT_NE(file->section("benchmark_json"), nullptr);
  ASSERT_NE(file->section("histogram_harness_selftest"), nullptr);
  EXPECT_EQ(file->value("repetitions"), "2");
  EXPECT_EQ(file->value("batches_per_repetition"), "200");
  // No warm-up batch got into the histogram: exactly repetitions times batches.
  EXPECT_NE(file->section("histogram_harness_selftest")->body.find("batches 400\n"),
            std::string::npos);
  EXPECT_NE(file->value("timer_resolution_ns"), "0.000");
}

// Two increments, so that a constant in the header cannot pass by matching one of them. The test
// may itself run niced, and nice adds to the caller's value up to the kernel's ceiling.
TEST(HarnessSelftest, HeaderRecordsTheNiceValue) {
#ifdef __APPLE__
  constexpr int kMaxNice = 20;
#else
  constexpr int kMaxNice = 19;
#endif
  const fs::path dir = fresh_dir();
  const int caller = getpriority(PRIO_PROCESS, 0);
  for (const int increment : {3, 7}) {
    const std::string text = std::to_string(increment);
    const fs::path raw = dir / ("raw-" + text + ".txt");
    ASSERT_EQ(run("nice -n " + text + " " + selftest(raw, kFastArgs)), 0);
    const auto file = results::parse_results_file(slurp(raw));
    ASSERT_TRUE(file.has_value()) << file.error();
    EXPECT_EQ(file->value("process_nice"), std::to_string(std::min(caller + increment, kMaxNice)))
        << "caller at nice " << caller << ", increment " << increment;
  }
}

// 400 batches take milliseconds, so a count in the billions would be Google Benchmark's own
// start-up, which spins for a second on macOS.
TEST(HarnessSelftest, CountersCoverOnlyTheMeasuredRepetitions) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  const auto cycles = file->value("perf_cycles");
  if (!cycles) FAIL() << "no perf_cycles field";
  if (*cycles != "missing") {
    EXPECT_LT(std::stod(std::string(*cycles)), 1e9);
  }
}

// Recorded on every host, enforced on none: the stamp is what requires it on linux-zen1.
TEST(HarnessSelftest, TheHeaderRecordsTheCpusMeantToBeIdle) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "none.txt", kFastArgs)), 0);
  const auto none = results::parse_results_file(slurp(dir / "none.txt"));
  ASSERT_TRUE(none.has_value()) << none.error();
  EXPECT_EQ(none->value(results::kMeantIdleCpusKey), "none");
  ASSERT_EQ(run(selftest(dir / "idle.txt", kFastArgs + " --meant-idle-cpus=5")), 0);
  const auto idle = results::parse_results_file(slurp(dir / "idle.txt"));
  ASSERT_TRUE(idle.has_value()) << idle.error();
  EXPECT_EQ(idle->value(results::kMeantIdleCpusKey), "5 (not enforced)");
}

#ifdef __APPLE__
TEST(HarnessSelftest, MacOsHeaderSaysNotPinned) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  EXPECT_EQ(file->value("pinning_state"), "not pinned");
  EXPECT_EQ(file->value("pinned_cpus"), "none");
}

// The header end of PerfCounters.MacOsCountersAreProcessWideAndLabelled: real hardware writes
// counts, and a virtual machine whose counters stay still writes them as unavailable, never 0.
TEST(HarnessSelftest, MacOsHeaderNeverWritesAStuckCounterAsACount) {
  int present = 0;
  std::size_t size = sizeof(present);
  const bool virtual_machine =
      sysctlbyname("kern.hv_vmm_present", &present, &size, nullptr, 0) == 0 && present != 0;
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  const std::string note(file->required("perf_counters_note"));
  for (const char* key : {"perf_cycles", "perf_instructions"}) {
    const auto value = file->value(key);
    if (!value) FAIL() << "no " << key << " field";
    EXPECT_NE(*value, "0") << key;
    if (*value == "missing") {
      EXPECT_TRUE(virtual_machine) << key << " missing on real hardware: " << note;
      EXPECT_NE(note.find("unavailable"), std::string::npos) << key << ": " << note;
    }
  }
}

TEST(HarnessSelftest, RefusesToPretendToPinOnMacOs) {
  const fs::path dir = fresh_dir();
  EXPECT_EQ(run(selftest(dir / "raw.txt", kFastArgs + " --pin-cpu=0" + stderr_to_file(dir))), 6);
  expect_reason(dir, "macOS has no way to pin a thread to CPU 0");
}
#endif

#ifdef __linux__
TEST(HarnessSelftest, PinCpuPinsAndTheHeaderReadsItBack) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs + " --pin-cpu=0")), 0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  EXPECT_EQ(file->value("pinning_state"), "pinned");
  EXPECT_EQ(file->value("pinned_cpus"), "0");
  EXPECT_EQ(file->value("observed_cpu"), "0");
}

// What a threaded row on linux-zen1 does (taskset -c 4,6), on two CPUs any Linux host has.
TEST(HarnessSelftest, ATwoCpuMaskIsAPinAndTheHeaderNamesBoth) {
  if (sysconf(_SC_NPROCESSORS_ONLN) < 3) {
    FAIL() << "needs three online CPUs, so that two are a pin";
  }
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run("taskset -c 0,2 " + selftest(dir / "raw.txt", kFastArgs + " --meant-idle-cpus=1")),
            0);
  const auto file = results::parse_results_file(slurp(dir / "raw.txt"));
  ASSERT_TRUE(file.has_value()) << file.error();
  EXPECT_EQ(file->value("pinning_state"), "pinned");
  EXPECT_EQ(file->value("pinned_cpus"), "0,2");
  EXPECT_EQ(file->value("pin_method"), "inherited mask, read back");
  EXPECT_EQ(file->value(results::kMeantIdleCpusKey), "1 (not enforced)");
}
#endif

// A batch with no work in it, so it is too short to resolve whatever the instrumentation and the
// host. One unit of work (16 multiply-adds) was not: under Linux TSan it takes about 200 ns, at the
// gate, and on GitHub's runner it resolved and the run went through.
TEST(HarnessSelftest, RefusesAHistogramOfBatchesTooShortToResolve) {
  const fs::path dir = fresh_dir();
  EXPECT_EQ(run(selftest(dir / "raw.txt",
                         kFastArgs + " --batch-units=1 --no-work 2>" + quoted(dir / "err.txt"))),
            5);
  EXPECT_NE(slurp(dir / "err.txt").find("refusing to produce a histogram"), std::string::npos);
  EXPECT_EQ(slurp(dir / "raw.txt").find("@section"), std::string::npos);
}

TEST(HarnessSelftest, ReportableRefusesAnUnknownTree) {
  const fs::path dir = fresh_dir();
  EXPECT_EQ(run(selftest(dir / "raw.txt", kFastArgs + " --reportable" + stderr_to_file(dir))), 4);
  expect_reason(dir, "reportable run refused: tree is unknown");
}

TEST(HarnessSelftest, ReportableRefusesADirtyTree) {
  const fs::path dir = fresh_dir();
  ASSERT_TRUE(clear_git_location_variables()) << kCannotClearGitLocationVariables;
  const std::string git = "git -C " + quoted(dir) + " ";
  ASSERT_EQ(run(git + "init -q"), 0);
  ASSERT_EQ(run(git + "-c user.name=t -c user.email=t@example.invalid commit -q --allow-empty "
                      "-m first"),
            0);
  std::ofstream(dir / "dirty.txt") << "x\n";
  EXPECT_EQ(run(selftest(dir / "raw.txt", kFastArgs + " --reportable" + stderr_to_file(dir))), 4);
  expect_reason(dir, "reportable run refused: tree is dirty");
}

// The harness passes what it does not know on to Google Benchmark, so this is that library's text.
TEST(HarnessSelftest, RejectsAnUnknownFlag) {
  const fs::path dir = fresh_dir();
  EXPECT_EQ(run(selftest(dir / "raw.txt", " --no-such-flag" + stderr_to_file(dir))), 2);
  expect_reason(dir, "unrecognized command-line flag: --no-such-flag");
}

std::string stamp_command(const fs::path& dir, const std::string& mode) {
  return std::string(AADP_STAMP_BIN) + " --raw=" + quoted(dir / "raw.txt") +
         " --stderr=" + quoted(dir / "stderr.txt") + " --out=" + quoted(dir / "out.txt") + " " +
         mode + " 2>" + quoted(dir / "err.txt");
}

TEST(Stamp, ToolWritesNothingOnRefusal) {
  const fs::path dir = fresh_dir();
  std::ofstream(dir / "raw.txt") << text_of(raw_file());
  std::ofstream(dir / "stderr.txt") << "nothing useful\n";
  EXPECT_EQ(run(stamp_command(dir, "--reportable")), 1);
  EXPECT_FALSE(fs::exists(dir / "out.txt"));
  EXPECT_FALSE(fs::exists(dir / "out.txt.tmp"));
  expect_reason(dir, "refused: no measure.sh start line");
}

TEST(Stamp, ToolRefusesAFileFromAnotherHost) {
  const fs::path dir = fresh_dir();
  results::ResultsFile raw = raw_file();
  set_field(raw, "host_label", host_label(dir) == "mac-m4max" ? "linux-zen1" : "mac-m4max");
  std::ofstream(dir / "raw.txt") << text_of(raw);
  std::ofstream(dir / "stderr.txt")
      << "measure.sh: start load1=0.1 host=" << short_name() << " at=2026-01-02T03:04:05Z\n"
      << end_line() << "\n";
  EXPECT_EQ(run(stamp_command(dir, "--reportable")), 1);
  EXPECT_NE(slurp(dir / "err.txt").find("stamping on"), std::string::npos);
  EXPECT_FALSE(fs::exists(dir / "out.txt"));
}

TEST(Stamp, ToolScansARealRunAndLeavesNoPrivateText) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  std::ofstream(dir / "stderr.txt") << "";
  ASSERT_EQ(run(stamp_command(dir, "--not-reportable='iteration run'")), 0)
      << slurp(dir / "err.txt");
  const std::string out = slurp(dir / "out.txt");
  EXPECT_EQ(out.find("\"host_name\""), std::string::npos);
  EXPECT_EQ(out.find("\"executable\""), std::string::npos);
  EXPECT_EQ(out.find(short_name()), std::string::npos);
  const auto file = results::parse_results_file(out);
  ASSERT_TRUE(file.has_value()) << file.error();
  EXPECT_TRUE(results::missing_stamped_keys(*file).empty());
  EXPECT_EQ(file->value("reportable"), "no");
}

TEST(Stamp, ToolRefusesAForbiddenString) {
  const fs::path dir = fresh_dir();
  ASSERT_EQ(run(selftest(dir / "raw.txt", kFastArgs)), 0);
  std::ofstream(dir / "stderr.txt") << "";
  // The stamp accepts this input as it stands, so the refusal below can only come from the flag.
  ASSERT_EQ(run(stamp_command(dir, "--not-reportable=x")), 0) << slurp(dir / "err.txt");
  fs::remove(dir / "out.txt");
  EXPECT_EQ(run(stamp_command(dir, "--not-reportable=x --forbid=harness_selftest")), 1);
  expect_reason(dir, "refused: refusing to write: line ");
  expect_reason(dir, " has a forbidden string;");
  EXPECT_FALSE(fs::exists(dir / "out.txt"));
}

results::ResultsFile stamped_file(std::string_view label) {
  StampCase test_case;
  results::ResultsFile raw = raw_file();
  set_field(raw, "host_label", label);
  test_case.raw = text_of(raw);
  test_case.request.current_host_label = std::string(label);
  return *results::parse_results_file(*test_case.run());
}

TEST(Table, ToolPrintsToStdoutOneTablePerHost) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in");
  std::ofstream(dir / "in" / "a.txt") << text_of(stamped_file("linux-zen1"));
  std::ofstream(dir / "in" / "b.txt") << text_of(stamped_file("mac-m4max"));
  ASSERT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in") + " > " +
                quoted(dir / "table.md")),
            0);
  const std::string table = slurp(dir / "table.md");
  EXPECT_NE(table.find("### linux-zen1"), std::string::npos);
  EXPECT_NE(table.find("### mac-m4max"), std::string::npos);
}

TEST(Table, ToolRefusesTwoHostsInOneTable) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in");
  std::ofstream(dir / "in" / "a.txt") << text_of(stamped_file("linux-zen1"));
  std::ofstream(dir / "in" / "b.txt") << text_of(stamped_file("mac-m4max"));
  EXPECT_EQ(run(std::string(AADP_TABLE_BIN) + " --one-table " + quoted(dir / "in") + " > " +
                quoted(dir / "table.md") + stderr_to_file(dir)),
            1);
  expect_reason(dir, "refusing to put hosts linux-zen1 and mac-m4max in one table");
  EXPECT_EQ(slurp(dir / "table.md"), "");
}

TEST(Table, ToolRefusesAFileUnderTheWrongHostDirectory) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in" / "mac-m4max");
  std::ofstream(dir / "in" / "mac-m4max" / "a.txt") << text_of(stamped_file("linux-zen1"));
  EXPECT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in") + " >/dev/null" +
                stderr_to_file(dir)),
            1);
  expect_reason(dir, "a.txt is under mac-m4max but its header says otherwise");
}

TEST(Table, ToolLeavesOutAFaultReportFoundInADirectoryAndSaysSo) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in" / "mac-m4max");
  std::ofstream(dir / "in" / "mac-m4max" / "a.txt") << text_of(stamped_file("mac-m4max"));
  std::ofstream(dir / "in" / "mac-m4max" / "fault-injection-1.txt")
      << "aadp-fault-injection 1\nclaim: none\nsummary: caught=1\n";
  ASSERT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in") + " > " +
                quoted(dir / "table.md") + stderr_to_file(dir)),
            0);
  const std::string table = slurp(dir / "table.md");
  EXPECT_NE(table.find("### mac-m4max"), std::string::npos);
  EXPECT_EQ(table.find("fault"), std::string::npos);
  expect_reason(dir, "left out fault-injection-1.txt: a fault-injection report");
}

TEST(Table, ToolRefusesAFaultReportNamedDirectly) {
  const fs::path dir = fresh_dir();
  std::ofstream(dir / "fault-injection-1.txt") << "aadp-fault-injection 1\nclaim: none\n";
  EXPECT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "fault-injection-1.txt") +
                " >/dev/null" + stderr_to_file(dir)),
            1);
  expect_reason(dir, "first line is not the results magic");
}

TEST(Table, ToolRefusesAFaultReportOutsideAHostDirectory) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in" / "scratch");
  std::ofstream(dir / "in" / "scratch" / "fault-injection-1.txt")
      << "aadp-fault-injection 1\nclaim: none\n";
  EXPECT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in") + " >/dev/null" +
                stderr_to_file(dir)),
            1);
  expect_reason(dir, "first line is not the results magic");
}

// A repo tree the --docs mode can generate from: one host file and one oracle run.
void docs_tree(const fs::path& root) {
  fs::create_directories(root / "results" / "linux-zen1");
  fs::create_directories(root / "references");
  std::ofstream(root / "results" / "linux-zen1" / "a.txt") << text_of(stamped_file("linux-zen1"));
  std::ofstream(root / "results" / "headline.csv")
      << "kind,id,host,source,detail,target,target_text,better,scale,unit,label,reader_text,bar_"
         "source,screen\n"
         "measured_run,run 1,linux-zen1,references/r.csv,,,,,,,,,,\n"
         "oracle_run,run 1,linux-zen1,references/r.csv,,,,,,,,reference comparisons that pass,,1\n";
  std::ofstream(root / "references" / "r.csv")
      << "# Code run at commit 89abcde.\n"
         "id,estimate,reference,se,bound,verdict\nA,1,1,1,1,pass\nB,1,1,1,1,FAIL\n";
  std::ofstream(root / "results" / "verdicts.csv")
      << "target,host,condition,verdict,basis,files,headline,withdrawn,rerun,note\n"
         "MEM-6,any,,met,test,TapeAllocation.NoHeapAllocationAfterWarmUp,,,,a test\n";
  fs::create_directories(root / "tests" / "ad");
  std::ofstream(root / "tests" / "ad" / "allocation_test.cpp")
      << "TEST(TapeAllocation, NoHeapAllocationAfterWarmUp) {\n}\n";
  std::ofstream(root / "results" / "run_conditions.csv")
      << "host,from,to,files,run,conditions\n"
         "linux-zen1,2026-01-02T00:00:00Z,2026-01-02T23:59:59Z,1,the one run,nothing stopped\n";
  std::ofstream(root / "results" / "stated.csv")
      << "target,host,condition,stated\nMEM-6,any,,Measured: met\n";
  std::ofstream(root / "results" / "folders.csv")
      << "folder,what,explained\ncounters,wrapped runs and their 2 plain twins,docs/RUNS.md\n";
  std::ofstream(root / "results" / "retired-names.csv") << "retired,successors,why\n";
  std::ofstream(root / "results" / "registrations.csv") << "host,files,registration\n";
  std::ofstream(root / "results" / "remeasure-notes.csv")
      << "host,form,source,names,reads,registration\n";
  fs::create_directories(root / "scripts");
  std::ofstream(root / "scripts" / "measured_sources.csv")
      << "path,class,measured,pinned,rule,lines,sha256,why\n";
  std::ofstream(root / "BENCHMARKS.md")
      << "# BENCHMARKS\n\n### MEM-6: no heap allocation\n\n- Measured: met, by a test.\n";
  fs::create_directories(root / "faults");
  std::ofstream(root / "faults" / "manifest.json")
      << "{\"schema\": 1, \"faults\": [{\"id\": \"a\", \"kind\": \"oracle\"}, {\"id\": \"b\", "
         "\"kind\": \"fuzz\", \"system\": \"Linux\"}]}\n";
  std::ofstream(root / "README.md")
      << "# r\n\n<!-- BEGIN GENERATED HEADLINE: aadp_results_table "
         "--docs . --write; do not edit -->\n<!-- END GENERATED "
         "HEADLINE -->\n\nFaults. <!-- GENERATED FAULT COUNT, from faults/manifest.json by "
         "aadp_results_table; do not edit --><!-- END GENERATED FAULT COUNT --> Each.\n\nrest\n";
}

std::string docs_command(const fs::path& root, std::string_view mode, const fs::path& dir) {
  return std::string(AADP_TABLE_BIN) + " --docs " + quoted(root) + " " + std::string(mode) +
         " >/dev/null" + stderr_to_file(dir);
}

TEST(Table, DocsWritesBothFilesAndThenFindsThemCurrent) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir,
                "README.md headline and its fault count each differs from a fresh generation, "
                "first at line 4");
  expect_reason(dir, "RESULTS.md differs from a fresh generation, first at line 1");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 0) << slurp(dir / "err.txt");
  const std::string readme = slurp(dir / "repo" / "README.md");
  EXPECT_NE(
      readme.find(
          "| reference comparisons that pass | every comparison within its bound, set before the "
          "run | [1 of 2 pass](references/r.csv) | 1 failed: B |"),
      std::string::npos)
      << readme;
  EXPECT_NE(readme.find("<!-- END GENERATED HEADLINE -->\n\nFaults. "), std::string::npos)
      << readme;
  EXPECT_TRUE(readme.ends_with("<!-- END GENERATED FAULT COUNT --> Each.\n\nrest\n")) << readme;
}

TEST(Table, DocsCheckFailsOnAHandEditToEitherFile) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  std::string readme = slurp(dir / "repo" / "README.md");
  readme.replace(readme.find("1 of 2 pass"), 11, "2 of 2 pass");
  std::ofstream(dir / "repo" / "README.md") << readme;
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "README.md headline differs from a fresh generation");
  EXPECT_EQ(slurp(dir / "err.txt").find("RESULTS.md differs"), std::string::npos);

  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  std::ofstream(dir / "repo" / "RESULTS.md", std::ios::app) << "\nan edit\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "RESULTS.md differs from a fresh generation");
  EXPECT_EQ(slurp(dir / "err.txt").find("README.md headline differs"), std::string::npos);
}

// The README's count of faults is written from faults/manifest.json and held by --check; a
// manifest missing, or with a system the tool does not know, is refused.
TEST(Table, DocsWritesTheFaultCountAndHoldsIt) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string sentence =
      "There are 2 faults: 1 against the oracles, 0 against the checks and 1 against the fuzz "
      "targets. 1 of them is marked for Linux and is not run on another system.";
  std::string readme = slurp(repo / "README.md");
  EXPECT_NE(readme.find("Faults. <!-- GENERATED FAULT COUNT, from faults/manifest.json by "
                        "aadp_results_table; do not edit -->" +
                        sentence + "<!-- END GENERATED FAULT COUNT --> Each.\n\nrest\n"),
            std::string::npos)
      << readme;
  ASSERT_EQ(run(docs_command(repo, "--check", dir)), 0) << slurp(dir / "err.txt");

  // Only the count differs: the message names the count, not the headline.
  readme.replace(readme.find("There are 2 faults"), 18, "There are 3 faults");
  std::ofstream(repo / "README.md") << readme;
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "README.md fault count differs from a fresh generation");
  EXPECT_EQ(slurp(dir / "err.txt").find("README.md headline"), std::string::npos)
      << slurp(dir / "err.txt");
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");

  // The headline and the count both differ: the message names each.
  readme = slurp(repo / "README.md");
  readme.replace(readme.find("There are 2 faults"), 18, "There are 3 faults");
  readme.replace(readme.find("1 of 2 pass"), 11, "2 of 2 pass");
  std::ofstream(repo / "README.md") << readme;
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "README.md headline and its fault count each differs from a fresh generation");
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");

  std::ofstream(repo / "faults" / "manifest.json")
      << "{\"faults\": [{\"id\": \"a\", \"kind\": \"oracle\", \"system\": \"Windows\"}]}\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "fault 1's system \"Windows\" is not one the tool knows");
  fs::remove(repo / "faults" / "manifest.json");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results_table: faults/manifest.json is missing");
}

TEST(Table, DocsCountsTheVerdictsAndNeedsThem) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string readme = slurp(dir / "repo" / "README.md");
  EXPECT_NE(readme.find("Every target, by machine: by tests that name no machine, 1 judged: 1 "
                        "met, 0 missed, 0 met in part, 0 waiting."),
            std::string::npos)
      << readme;
  const std::string page = slurp(dir / "repo" / "RESULTS.md");
  EXPECT_NE(page.find("- By tests whose \"Measured\" line names no host: 1 target judged. Met, "
                      "1: [MEM-6](BENCHMARKS.md#mem-6-no-heap-allocation)."),
            std::string::npos)
      << page;
  fs::remove(dir / "repo" / "results" / "verdicts.csv");
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "verdicts.csv: no rows");
}

TEST(Table, DocsReadsTheRunConditionsAndNeedsThem) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string results = slurp(dir / "repo" / "RESULTS.md");
  EXPECT_NE(results.find("| the one run | 1 | 2026-01-02T03:04:06Z | 2026-01-02T03:04:06Z | "
                         "nothing stopped |"),
            std::string::npos)
      << results;
  fs::remove(dir / "repo" / "results" / "run_conditions.csv");
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "results/run_conditions.csv is missing");
}

TEST(Table, DocsReadsTheRetiredNamesAndNeedsThem) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  std::ofstream(dir / "repo" / "results" / "retired-names.csv")
      << "retired,successors,why\nx.a-scalar,,a why\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "results/retired-names.csv: line 2: x.a-scalar has no successor");
  fs::remove(dir / "repo" / "results" / "retired-names.csv");
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "results/retired-names.csv is missing");
}

// A file results/registrations.csv names links its registration's heading, which the tool reads
// from docs/REGISTERED-RUNS.md; a file with no section of its own to carry the link is refused.
TEST(Table, DocsReadsTheRegistrationsAndTheirPage) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  const results::ResultsFile raw = raw_report_file(
      "type table\ntitle A table\ntargets none\ntiming no\nuses_chain no\n"
      "column value real none\nrow r1 1.5\n");
  StampCase report;
  report.raw = text_of(raw);
  const auto stamped = report.run();
  ASSERT_TRUE(stamped.has_value()) << stamped.error().detail;
  std::ofstream(repo / "results" / "linux-zen1" / "r-20260102T030406Z.txt") << *stamped;
  std::ofstream(repo / "results" / "run_conditions.csv")
      << "host,from,to,files,run,conditions\n"
         "linux-zen1,2026-01-02T00:00:00Z,2026-01-02T23:59:59Z,2,the one run,nothing stopped\n";
  std::ofstream(repo / "results" / "registrations.csv")
      << "host,files,registration\nlinux-zen1,r-*.txt,1. A run (linux-zen1)\n";
  EXPECT_EQ(run(docs_command(repo, "--write", dir)), 1);
  expect_reason(dir, "docs/REGISTERED-RUNS.md has no heading \"1. A run (linux-zen1)\"");
  fs::create_directories(repo / "docs");
  std::ofstream(repo / "docs" / "REGISTERED-RUNS.md")
      << "# Registered runs\n\n## 1. A run (linux-zen1)\n\nText.\n";
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string page = slurp(repo / "RESULTS.md");
  EXPECT_NE(page.find("\nRegistration: [1. A run (linux-zen1)](docs/REGISTERED-RUNS.md#1-a-run-"
                      "linux-zen1).\n"),
            std::string::npos)
      << page;
  std::ofstream(repo / "results" / "registrations.csv")
      << "host,files,registration\nlinux-zen1,a.txt,1. A run (linux-zen1)\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/registrations.csv: line 2: a.txt has no AAD or report section to carry "
                "the link");
  fs::remove(repo / "results" / "registrations.csv");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results/registrations.csv is missing");
}

// The note's list and the measured sources' table are needed, and a file a row of the list reads
// is read by the path the row names, and refused when it is not there.
TEST(Table, DocsReadsTheRemeasureNotesAndWhatTheyRead) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  fs::create_directories(repo / "docs");
  std::ofstream(repo / "docs" / "REGISTERED-RUNS.md") << "# Registered runs\n\n## 5. Again\n";
  std::ofstream(repo / "scripts" / "measured_sources.csv")
      << "path,class,measured,pinned,rule,lines,sha256,why\n"
         "bench/simd_bench.cpp,timed,abc,abc,c,1,0,in the measured folders\n";
  std::ofstream(repo / "results" / "remeasure-notes.csv")
      << "host,form,source,names,reads,registration\n"
         "linux-zen1,vectorised,bench/simd_bench.cpp,simd-math.philox-scalar,"
         "results/linux-zen1/records/r.txt,5. Again\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/remeasure-notes.csv: line 2: results/linux-zen1/records/r.txt is not in "
                "the tree");
  fs::remove(repo / "results" / "remeasure-notes.csv");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results/remeasure-notes.csv is missing");
  std::ofstream(repo / "results" / "remeasure-notes.csv")
      << "host,form,source,names,reads,registration\n";
  fs::remove(repo / "scripts" / "measured_sources.csv");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "scripts/measured_sources.csv is missing");
}

// A file of the corrected SIMD bench timing simd-european.scalar alone, of the build `flags`.
std::string corrected_simd_file(std::string_view flags, std::string_view started) {
  results::ResultsFile file = stamped_file("linux-zen1");
  set_field(file, "claim", "result");
  for (const std::string_view key :
       {"simd_lane_widths_timed", "simd_lane_ceiling", "simd_check", "simd_scalar_forms"}) {
    set_field(file, key, "1");
  }
  set_field(file, "cxx_flags", flags);
  set_field(file, "run_started_at", started);
  for (results::ResultsSection& s : file.sections) {
    if (s.name == "benchmark_json") {
      s.body =
          "{\n  \"context\": {\"date\": \"2026-01-03T00:00:00+00:00\"},\n  \"benchmarks\": "
          "[{\"run_name\": \"simd-european.scalar/manual_time\", \"aggregate_name\": \"mean\", "
          "\"time_unit\": \"ns\", \"real_time\": 100}]\n}\n";
    } else if (s.name.starts_with("histogram_")) {
      s.name = "histogram_simd-european.scalar";
    }
  }
  return text_of(file);
}

// The step record and the record of the second build's pricer unit are read from the host's
// records/ folder, whose other files are not.
TEST(Table, DocsReadsTheSecondBuildsRecordsFromTheRecordsFolder) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  const fs::path host = repo / "results" / "linux-zen1";
  std::ofstream(host / "p1.txt") << corrected_simd_file("-O3", "2026-01-02T03:04:07Z");
  std::ofstream(host / "p2.txt") << corrected_simd_file("-O3 -fno-vectorize -fno-slp-vectorize",
                                                        "2026-01-02T03:04:08Z");
  std::ofstream(repo / "results" / "run_conditions.csv")
      << "host,from,to,files,run,conditions\n"
         "linux-zen1,2026-01-02T00:00:00Z,2026-01-02T23:59:59Z,3,the one run,nothing stopped\n";
  std::ofstream(repo / "results" / "folders.csv")
      << "folder,what,explained\nrecords,the run's records,docs/RUNS.md\n";
  fs::create_directories(host / "records");
  const std::string sha(64, 'b');
  const std::string commit(kCommit);
  const std::string table = "\ntype table\ntitle A table\ntargets none\ntiming no\nuses_chain no\n";
  const std::string first(64, 'a');
  std::ofstream(host / "records" / "simd-rerun-steps-1.txt")
      << "aadp-results 1\nrecord: simd-rerun-steps 1\nhost_label: linux-zen1\ncommit: " + commit +
             "\nbinary_sha256_before: " + first + "\nsecond_binary_sha256_before: " + sha +
             "\n\n@section report_simd_rerun_steps" + table +
             "column status text none\nrow s ran\n";
  // The run's summary, which does not judge RNG-1, beside RNG-1's waiting row.
  std::ofstream(host / "records" / "simd-rerun-summary.txt")
      << "aadp-results 1\nsummary: simd_rerun_verdict 1\nhost_label: linux-zen1\nrun_commit: " +
             commit + "\nbinary_sha256: " + first + "\n\n@section report_rerun_verdicts" + table +
             "column unit text none\ncolumn novec text none\ncolumn plain text none\n"
             "column plain_vectorised text none\ncolumn verdict text none\n"
             "row RNG-1 cycles/byte 3.1 1.2 yes not-judged-withdrawn\n"
             "@section report_rerun_rows" +
             table +
             "column file text none\ncolumn unsteady text none\n"
             "row simd-math-xoshiro256pp-scalar none none\n";
  std::ofstream(repo / "results" / "verdicts.csv", std::ios::app)
      << "RNG-1,linux-zen1,,waiting,pending,,,,,\n";
  std::ofstream(repo / "BENCHMARKS.md", std::ios::app)
      << "\n### RNG-1: philox\n\n- Waiting on `linux-zen1` for the verdict.\n";
  // A host with its summary has BENCHMARKS.md's figures of the run read through this table.
  std::ofstream(repo / "results" / "benchmarks-figures.csv") << "page,line,text,kind,file,cells\n";
  std::ofstream(host / "records" / "unit-vectorisation-pricer-1.txt")
      << "aadp-results 1\nsummary: unit_vectorisation 1\ncommit: " + commit +
             "\nhost_label: linux-zen1\nbinary_sha256: " + sha +
             "\n\n@section report_unit_vectorised_loops" + table +
             "column function text -\ncolumn source_line text -\ncolumn width integer lanes\n"
             "row none none none 0\n@section report_unit_slp" +
             table + "column function text -\ncolumn source_line text -\nrow site.0 none none\n";
  std::ofstream(host / "records" / "other.txt") << "not read\n";
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string page = slurp(repo / "RESULTS.md");
  EXPECT_NE(page.find("| simd-european.scalar, vectorisers off; [unit-vectorisation-pricer-1.txt]"),
            std::string::npos)
      << page;
  EXPECT_NE(page.find("unit-vectorisation-pricer-1.txt)) shows no vectorised loop"),
            std::string::npos)
      << page;
  // The folder's sentence names the three records the pages read, and not the fourth file.
  EXPECT_NE(page.find("\n`results/linux-zen1/records/` holds 4 files: the run's records. The "
                      "pages read 3 of them: [simd-rerun-steps-1.txt](results/linux-zen1/records/"
                      "simd-rerun-steps-1.txt), for which record is the second build's, and the "
                      "list of its steps; [simd-rerun-summary.txt](results/linux-zen1/records/"
                      "simd-rerun-summary.txt), for the verdicts it holds the rows of RNG-4 and "
                      "RNG-1 to, and the figures beside the rows that cite the run's files; "
                      "[unit-vectorisation-pricer-1.txt](results/linux-zen1/records/"
                      "unit-vectorisation-pricer-1.txt), for the paragraph on the second build, "
                      "and the line on each of its rows. No table the generator writes and no "
                      "figure or verdict row it checks reads the other 1, though a line "
                      "written by hand may cite it or quote a figure from it, and no time in it "
                      "is a published timing; [docs/RUNS.md](docs/RUNS.md) explains them.\n"),
            std::string::npos)
      << page;
  // The run's summary is read from the same folder: one of another host is refused.
  const std::string summary = slurp(host / "records" / "simd-rerun-summary.txt");
  std::ofstream(host / "records" / "simd-rerun-summary.txt")
      << "aadp-results 1\nsummary: simd_rerun_verdict 1\nhost_label: mac-m4max\n\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/linux-zen1/records/simd-rerun-summary.txt is the summary of "
                "mac-m4max, not of linux-zen1");
  // With no step record the summary is refused, and with neither, the host's files of the run.
  std::ofstream(host / "records" / "simd-rerun-summary.txt") << summary;
  // A summary that judges a target reads the compiler's record it names from the same folder.
  std::ofstream(host / "records" / "simd-rerun-summary.txt")
      << summary.substr(0, summary.find("row RNG-1")) +
             "row RNG-1 cycles/byte 3.1 1.2 yes missed\n@section report_rerun_record_status" +
             table + "column file text none\nrow record simd-vectorisation-1.txt\n" +
             "@section report_rerun_record" + table +
             "column vectorised text none\ncolumn width text none\ncolumn inlined text none\n"
             "column out_of_line text none\nrow philox-novec no 1 yes none\n"
             "row philox-plain no 1 yes none\n@section report_rerun_record_slp" +
             table +
             "column function text none\ncolumn source_line text none\n"
             "row philox-novec.0 none none\nrow philox-plain.0 none none\n" +
             summary.substr(summary.find("@section report_rerun_rows"));
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/linux-zen1/records/simd-rerun-summary.txt: it names the compiler's record "
                "simd-vectorisation-1.txt, which is not in results/linux-zen1/records/");
  std::ofstream(host / "records" / "simd-vectorisation-1.txt")
      << "aadp-results 1\nsummary: simd_vectorisation 1\nhost_label: linux-zen1\ncommit: " +
             commit + "\nbinary_sha256: " + first + "\n\n@section report_simd_vectorisation" +
             table + "column vectorised text -\nrow philox-novec no\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/verdicts.csv: RNG-1 on linux-zen1: the row says waiting, and the summary");
  fs::remove(host / "records" / "simd-vectorisation-1.txt");
  std::ofstream(host / "records" / "simd-rerun-summary.txt") << summary;
  fs::remove(host / "records" / "simd-rerun-steps-1.txt");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/linux-zen1/records/simd-rerun-summary.txt: the step record of its run "
                "(commit 0123456, its binary_sha256) is not in results/linux-zen1/records/");
  fs::remove(host / "records" / "simd-rerun-summary.txt");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/linux-zen1/records/simd-rerun-summary.txt is missing, and linux-zen1 "
                "has files of the corrected SIMD bench: registered run 5's summary is committed "
                "with them");
}

// A host's replaced/ folder is read: its files of the measured commit are the earlier files its
// replaced row names, and anything in it but a .txt file is refused.
TEST(Table, DocsReadsAHostsReplacedFolder) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  const fs::path host = repo / "results" / "linux-zen1";
  const std::string run_commit(40, '5');
  results::ResultsFile later =
      results::parse_results_file(corrected_simd_file("-O3", "2026-01-02T03:04:07Z")).value();
  set_field(later, "commit", run_commit);
  // Of the bench before its correction: a host with files of the corrected bench has a summary.
  remove_field(later, "simd_scalar_forms");
  std::ofstream(host / "n.txt") << text_of(later);
  fs::create_directories(host / "replaced");
  std::ofstream(host / "replaced" / "s.txt") << corrected_simd_file("-O3", "2026-01-02T03:04:08Z");
  std::ofstream(repo / "results" / "run_conditions.csv")
      << "host,from,to,files,run,conditions\n"
         "linux-zen1,2026-01-02T00:00:00Z,2026-01-02T23:59:59Z,3,the one run,nothing stopped\n";
  fs::create_directories(repo / "docs");
  std::ofstream(repo / "docs" / "REGISTERED-RUNS.md") << "# Registered runs\n\n## 5. Again\n";
  std::ofstream(repo / "results" / "remeasure-notes.csv")
      << "host,form,source,names,reads,registration\n"
         "linux-zen1,replaced,bench/simd_bench.cpp,*,-,5. Again\n";
  std::ofstream(repo / "scripts" / "measured_sources.csv")
      << "path,class,measured,pinned,rule,lines,sha256,why\nbench/simd_bench.cpp,remeasure-"
         "pending," +
             std::string(kCommit) + "," + run_commit +
             ",c,1,0,registered run 5; waits for: mac-m4max\n";
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string page = slurp(repo / "RESULTS.md");
  EXPECT_NE(page.find("The 1 earlier file is in [`results/linux-zen1/replaced/`]"),
            std::string::npos)
      << page;
  EXPECT_NE(page.find("| the one run | 3 (1 replaced) |"), std::string::npos) << page;
  std::ofstream(host / "replaced" / "notes.md") << "not a results file\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results/linux-zen1/replaced/notes.md is not a results file");
}

// results/benchmarks-figures.csv is a file of results/, read when it is there.
TEST(Table, DocsReadsTheBenchmarksFiguresTable) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  std::ofstream(repo / "results" / "benchmarks-figures.csv") << "page,line,text,kind,file,cells\n";
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  std::ofstream(repo / "results" / "benchmarks-figures.csv") << "page,line\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results/benchmarks-figures.csv");
}

// results/writeup-figures.csv is read when it is there: a host folder's line names each file its
// rows read.
TEST(Table, DocsReadsTheWriteupFiguresTable) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  const fs::path folder = repo / "results" / "linux-zen1" / "counters";
  fs::create_directories(folder);
  std::ofstream(folder / "b.txt") << "a run's file\n";
  std::ofstream(folder / "summary.txt") << "not a results file\n";
  std::ofstream(repo / "results" / "writeup-figures.csv")
      << "page,line,text,kind,file,cells\n"
         "WRITEUP.md,1,2,cell,results/linux-zen1/counters/summary.txt,t;r;c\n";
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string page = slurp(repo / "RESULTS.md");
  EXPECT_TRUE(
      page.contains("The pages read 1 of them: "
                    "[summary.txt](results/linux-zen1/counters/summary.txt), for 1 figure "
                    "of [WRITEUP.md](WRITEUP.md). No table the generator writes and no "
                    "figure or verdict row it checks reads the other 1, though a line "
                    "written by hand may cite it or quote a figure from it,"))
      << page;
  std::ofstream(repo / "results" / "writeup-figures.csv") << "page,line\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "results/writeup-figures.csv: line 1 is not the header");
}

TEST(Table, DocsReadsTheTestsUnderTests) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  std::ofstream(dir / "repo" / "tests" / "ad" / "allocation_test.cpp")
      << "TEST(TapeAllocation, Renamed) {\n}\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "names the test TapeAllocation.NoHeapAllocationAfterWarmUp, which no TEST");
}

TEST(Table, DocsReadsTheStatedQuotesAndNeedsThem) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  std::ofstream(dir / "repo" / "results" / "stated.csv")
      << "target,host,condition,stated\nMEM-6,any,,Measured: missed\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "results/stated.csv: MEM-6 on any (): \"Measured: missed\" is in no counted");
  fs::remove(dir / "repo" / "results" / "stated.csv");
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "results/stated.csv is missing");
}

// A file the stamp left not reportable, with a later start than the published one.
results::ResultsFile unpublished_file() {
  results::ResultsFile file = stamped_file("linux-zen1");
  set_field(file, "reportable", "no");
  set_field(file, "reportable_reason", "a registered diagnosis run");
  set_field(file, "run_started_at", "2026-01-03T00:00:00Z");
  return file;
}

// A folder under a host's directory is left out by rule: it changes no row, figure or verdict,
// a file in it is never read, and the page says in one line what the folder holds.
TEST(Table, DocsLeavesOutAFolderOfAHostAndSaysWhatItHolds) {
  const fs::path dir = fresh_dir();
  const fs::path repo = dir / "repo";
  docs_tree(repo);
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string before = slurp(repo / "RESULTS.md");
  const std::string readme = slurp(repo / "README.md");

  const fs::path folder = repo / "results" / "linux-zen1" / "counters";
  fs::create_directories(folder / "deeper");
  std::ofstream(folder / "b.txt") << text_of(unpublished_file());
  std::ofstream(folder / "summary.txt") << "not a results file\n";
  std::ofstream(folder / "deeper" / "c.txt") << "nor this\n";
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "RESULTS.md differs from a fresh generation");
  ASSERT_EQ(run(docs_command(repo, "--write", dir)), 0) << slurp(dir / "err.txt");
  const std::string after = slurp(repo / "RESULTS.md");
  const std::string line =
      "\n`results/linux-zen1/counters/` holds 3 files: wrapped runs and their 2 plain twins. No "
      "table the generator writes and no figure or verdict row it checks reads them, though a "
      "line written by hand may cite them or quote a figure from them, and no time in them is "
      "a published timing; [docs/RUNS.md](docs/RUNS.md) explains them.\n";
  const std::size_t at = after.find(line);
  ASSERT_NE(at, std::string::npos) << after;
  // Above the inventory, which counts the line's numbers too, nothing else changes.
  const std::string inventory = "\n## What the check holds";
  const std::string rest = after.substr(0, at) + after.substr(at + line.size());
  EXPECT_EQ(rest.substr(0, rest.find(inventory)), before.substr(0, before.find(inventory)));
  EXPECT_NE(before.find(inventory), std::string::npos);
  EXPECT_EQ(slurp(repo / "README.md"), readme);
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 0) << slurp(dir / "err.txt");

  // The same file one level up is read, and refused.
  fs::rename(folder / "b.txt", repo / "results" / "linux-zen1" / "b.txt");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir, "not reportable: a registered diagnosis run");
  fs::remove(repo / "results" / "linux-zen1" / "b.txt");

  // A folder results/folders.csv does not describe is refused.
  fs::create_directories(repo / "results" / "linux-zen1" / "other");
  EXPECT_EQ(run(docs_command(repo, "--check", dir)), 1);
  expect_reason(dir,
                "results/linux-zen1/other/ is a folder that results/folders.csv does not "
                "describe");
}

TEST(Table, DocsNeedsTheFoldersTable) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  fs::remove(dir / "repo" / "results" / "folders.csv");
  EXPECT_EQ(run(docs_command(dir / "repo", "--write", dir)), 1);
  expect_reason(dir, "results/folders.csv is missing");
}

// Table mode on a host's directory leaves its folders out, and says so; named directly, a
// folder's files are read as any others.
TEST(Table, ToolLeavesOutAFolderOfAHostDirectoryAndSaysSo) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in" / "linux-zen1" / "iteration");
  std::ofstream(dir / "in" / "linux-zen1" / "a.txt") << text_of(stamped_file("linux-zen1"));
  std::ofstream(dir / "in" / "linux-zen1" / "iteration" / "summary.txt") << "plain text\n";
  ASSERT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in" / "linux-zen1") + " > " +
                quoted(dir / "table.md") + stderr_to_file(dir)),
            0)
      << slurp(dir / "err.txt");
  EXPECT_NE(slurp(dir / "table.md").find("### linux-zen1"), std::string::npos);
  expect_reason(dir,
                "left out linux-zen1/iteration/: a folder of a host's directory, which the "
                "tables do not read");
  EXPECT_EQ(
      run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in" / "linux-zen1" / "iteration") +
          " >/dev/null" + stderr_to_file(dir)),
      1);
  expect_reason(dir, "first line is not the results magic");
}

TEST(Table, DocsPrintsTheInventoryOfNumbers) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(std::string(AADP_TABLE_BIN) + " --docs " + quoted(dir / "repo") +
                " --inventory > " + quoted(dir / "out.txt") + stderr_to_file(dir)),
            0)
      << slurp(dir / "err.txt");
  const std::string out = slurp(dir / "out.txt");
  EXPECT_TRUE(out.starts_with("numbers\theld\tkind\n")) << out;
  EXPECT_TRUE(out.contains("\tno\tverdict rows' notes\n")) << out;
  EXPECT_TRUE(out.contains("\ntotal\t")) << out;
  // BENCHMARKS.md's covered lines, a page by hand, after the total of the generated pages.
  const std::size_t hand =
      out.find("\nBENCHMARKS.md covered lines\t0\t0 held by a check, 0 by none\n");
  EXPECT_NE(hand, std::string::npos) << out;
  EXPECT_GT(hand, out.find("\ntotal\t")) << out;
}

// With WRITEUP.md in the tree the tool fills its two blocks, prints its word counts and needs its
// three tables; without it, none of that is read.
TEST(Table, DocsWritesTheWriteupWhenItIsThereAndNeedsItsTables) {
  const fs::path dir = fresh_dir();
  const fs::path root = dir / "repo";
  docs_tree(root);
  std::string words;
  for (int i = 0; i < 2500; ++i) {
    words += i == 0 ? "word" : " word";
  }
  std::ofstream(root / "WRITEUP.md") << "# W\n\n"
                                     << words
                                     << "\n\n<!-- GENERATED: scoreboard -->\n\n"
                                        "<!-- GENERATED: missed targets -->\n";
  std::ofstream(root / "results" / "missed-why.csv")
      << "target,group,shown_linux_zen1,shown_mac_m4max,shown_any,why\n";
  std::ofstream(root / "results" / "missed-groups.csv") << "group,name,sentence\n";
  std::ofstream(root / "results" / "writeup-figures.csv") << "page,line,text,kind,file,cells\n";
  const std::string write = std::string(AADP_TABLE_BIN) + " --docs " + quoted(root) +
                            " --write > " + quoted(dir / "out.txt") + stderr_to_file(dir);
  ASSERT_EQ(run(write), 0) << slurp(dir / "err.txt");
  EXPECT_NE(slurp(dir / "out.txt")
                .find("results_table: WRITEUP.md: 2501 readable words: prose "
                      "2500, headings 1, why cells 0, group paragraphs 0\n"),
            std::string::npos)
      << slurp(dir / "out.txt");
  const std::string page = slurp(root / "WRITEUP.md");
  EXPECT_NE(page.find("<!-- GENERATED: scoreboard -->\n\nEvery target, by machine:"),
            std::string::npos)
      << page;
  EXPECT_NE(page.find("<!-- END GENERATED: missed targets -->"), std::string::npos) << page;
  EXPECT_EQ(run(docs_command(root, "--check", dir)), 0) << slurp(dir / "err.txt");
  fs::remove(root / "results" / "missed-why.csv");
  EXPECT_EQ(run(docs_command(root, "--check", dir)), 1);
  expect_reason(dir, "results/missed-why.csv is missing, and WRITEUP.md is there");
  fs::remove(root / "WRITEUP.md");
  EXPECT_EQ(run(docs_command(root, "--check", dir)), 0) << slurp(dir / "err.txt");
}

// An unfilled slot is refused on every Markdown page of the tree.
TEST(Table, DocsRefusesAnUnfilledSlotOnAnyPage) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  ASSERT_EQ(run(docs_command(dir / "repo", "--write", dir)), 0) << slurp(dir / "err.txt");
  fs::create_directories(dir / "repo" / "docs");
  std::ofstream(dir / "repo" / "docs" / "KNOWN.md") << "# K\n\nIt costs {{slot:cost}}.\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "docs/KNOWN.md: an unfilled {{slot:cost}}");
  std::ofstream(dir / "repo" / "docs" / "KNOWN.md") << "# K\n\nIt costs {{check:cost}}.\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 1);
  expect_reason(dir, "docs/KNOWN.md: an unfilled {{check:cost}}");
  std::ofstream(dir / "repo" / "docs" / "KNOWN.md") << "# K\n\nIt costs 3 cycles.\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--check", dir)), 0) << slurp(dir / "err.txt");
}

TEST(Table, DocsRefusesAnythingElseUnderResults) {
  const fs::path dir = fresh_dir();
  docs_tree(dir / "repo");
  std::ofstream(dir / "repo" / "results" / "notes.txt") << "x\n";
  EXPECT_EQ(run(docs_command(dir / "repo", "--write", dir)), 1);
  expect_reason(dir, "results/notes.txt is neither the spec nor a host");
  EXPECT_FALSE(fs::exists(dir / "repo" / "RESULTS.md"));
}

TEST(Table, ToolStillRefusesAnUnknownFileWhateverItIsCalled) {
  const fs::path dir = fresh_dir();
  fs::create_directories(dir / "in");
  std::ofstream(dir / "in" / "fault-injection-1.txt") << "not a report\n";
  EXPECT_EQ(run(std::string(AADP_TABLE_BIN) + " " + quoted(dir / "in") + " >/dev/null" +
                stderr_to_file(dir)),
            1);
  expect_reason(dir, "first line is not the results magic");
}

}  // namespace
}  // namespace aadp::testing
