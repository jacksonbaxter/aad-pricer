// Run 2's code at the development seed (docs/NOTES.md, "Stage 8", and the lead's answer recorded in
// "Stage 8a results"): every row of the committed plan through the production estimator at seed
// 20261128 and N / 1024, as hex floats, bit for bit against references/run2_fingerprint_<host>.txt
// on the two reportable hosts. Each host keeps its own file; on any other host, CI's included,
// nothing is compared bit for bit and the lines that differ from the Mac's are reported. On every
// host the bits must not depend on the thread count. Without the captures the 45 surface rows skip,
// visibly.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "oracle/decode_util.hpp"
#include "oracle/plan.hpp"
#include "oracle/references.hpp"
#include "platform/host_label.hpp"
#include "production.hpp"
#include "svi/chain_surface.hpp"

namespace aadp::oracle_runner {
namespace {

namespace fs = std::filesystem;

std::string ReadFile(const fs::path& path) {
  const std::ifstream file(path, std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

std::vector<std::string> LinesOf(const std::string& text, const std::set<std::string>& skip) {
  std::vector<std::string> out;
  for (const std::string_view line : decode::Lines(text)) {
    if (line.empty() || line.starts_with('#')) continue;
    if (skip.contains(std::string(line.substr(0, line.find(' '))))) continue;
    out.emplace_back(line);
  }
  return out;
}

// Tests run with the repo root as working directory; AADP_DATA_DIR names the capture elsewhere, as
// for the other real-data tests.
fs::path DataDir() {
  const char* override_dir = std::getenv("AADP_DATA_DIR");
  return override_dir != nullptr ? fs::path(override_dir) : fs::path("data");
}

// The committed plan and references, and the captured surface when there is one. Without it the
// surface rows are left out, and a test that compared the rest says so with a skip.
struct Inputs {
  Plan plan;
  ReferenceTable references;
  std::optional<svi::ChainSurface> surface;
  std::set<std::string> left_out;
  std::string why_left_out;
};

std::optional<Inputs> LoadInputs() {
  auto plan = DecodePlan(ReadFile("references/comparison_plan.csv"));
  EXPECT_TRUE(plan.has_value());
  auto references = DecodeReferences(ReadFile("references/oracle_values.csv"));
  EXPECT_TRUE(references.has_value());
  if (!plan || !references) return std::nullopt;
  Inputs in{.plan = *std::move(plan),
            .references = *std::move(references),
            .surface = std::nullopt,
            .left_out = {},
            .why_left_out = {}};
  std::set<std::string> surface_ids;
  for (const PlanRow& row : in.plan.rows) {
    const auto instrument = ResolveInstrument(row.instrument);
    if (instrument && instrument->kind == InstrumentKind::kSurface) surface_ids.insert(row.id);
  }
  const fs::path dir = DataDir();
  if (fs::exists(dir / "DailyMarketReportOpt.csv") &&
      fs::exists(dir / "DailyMarketReportFut.csv")) {
    auto loaded = LoadChainSurface(dir.string());
    EXPECT_TRUE(loaded.has_value()) << loaded.error();
    if (!loaded) return std::nullopt;
    in.surface = *std::move(loaded);
  } else {
    in.left_out = surface_ids;
    in.why_left_out = "SKIP " + dir.string() + " has no capture, so the " +
                      std::to_string(surface_ids.size()) +
                      " surface rows did not run. Fetch it with scripts/fetch_data.sh.";
  }
  return in;
}

TEST(Run2Fingerprint, BitsDoNotDependOnTheThreadCount) {
  const std::optional<Inputs> loaded = LoadInputs();
  if (!loaded) FAIL() << "the committed plan or references do not decode";
  const Inputs& in = *loaded;
  const svi::ChainSurface* s = in.surface ? &*in.surface : nullptr;
  const std::string eight = Fingerprint(in.plan, in.references, s, 8);
  const std::string one = Fingerprint(in.plan, in.references, s, 1);
  EXPECT_EQ(one, eight) << "the bits depend on the thread count";
  EXPECT_EQ(LinesOf(eight, {}).size(), in.plan.rows.size() - in.left_out.size());
  if (!in.left_out.empty()) GTEST_SKIP() << in.why_left_out;
}

TEST(Run2Fingerprint, CommittedBitsOnThisHost) {
  const std::optional<Inputs> loaded = LoadInputs();
  if (!loaded) FAIL() << "the committed plan or references do not decode";
  const Inputs& in = *loaded;
  const svi::ChainSurface* s = in.surface ? &*in.surface : nullptr;
  const std::vector<std::string> produced = LinesOf(Fingerprint(in.plan, in.references, s, 8), {});
  ASSERT_EQ(produced.size(), in.plan.rows.size() - in.left_out.size());

  const std::string host(platform::detect_host_label());
  if (host == platform::kHostOther) {
    const fs::path mac_file =
        "references/run2_fingerprint_" + std::string(platform::kHostMacM4Max) + ".txt";
    std::size_t differ = 0;
    const std::vector<std::string> mac = LinesOf(ReadFile(mac_file), in.left_out);
    for (std::size_t i = 0; i < produced.size() && i < mac.size(); ++i) {
      if (produced[i] != mac[i]) ++differ;
    }
    GTEST_SKIP() << "SKIP host other: no file of its own, nothing compared bit for bit. " << differ
                 << " of " << produced.size() << " lines differ from the Mac's.";
  }
  const fs::path file = "references/run2_fingerprint_" + host + ".txt";
  ASSERT_TRUE(fs::exists(file)) << file.string() << " is missing";
  const std::vector<std::string> committed = LinesOf(ReadFile(file), in.left_out);
  ASSERT_EQ(produced.size(), committed.size());
  for (std::size_t i = 0; i < produced.size(); ++i) {
    EXPECT_EQ(produced[i], committed[i]);
  }
  if (!in.left_out.empty()) GTEST_SKIP() << in.why_left_out;
}

}  // namespace
}  // namespace aadp::oracle_runner
