// The runner's failure paths. Each is a way the suite could lie, so each has a fixture that must
// come back non-zero, for the reason named.
#include "runner.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <fstream>
#include <ios>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "oracle/black_scholes.hpp"
#include "oracle/catalog.hpp"
#include "oracle/decode_util.hpp"
#include "oracle/plan.hpp"
#include "oracle/references.hpp"
#include "oracle/tolerance.hpp"

namespace aadp::oracle_runner {
namespace {

const std::string kInstrument = catalog::kVanillaO2;
const std::string kParameters(InstrumentParameters(kInstrument));

double TrueValue() {
  return BlackScholes(
             OptionType::kCall, 75.0,
             MarketParams<double>{.spot = 72, .sigma = 0.19, .r = 0.09, .q = 0.0, .maturity = 1.0})
      .value;
}

ReferenceTable References(double value) {
  return *DecodeReferences("id,parameters,value,b,method,source\nREF," + kParameters + "," +
                           decode::FormatDouble(value) + ",0,closed form,made up\n");
}

std::string Header(std::size_t k, double critical) {
  return "#! K=" + std::to_string(k) +
         "\n#! alpha_F=0.01\n#! B=64\n#! critical=" + decode::FormatDouble(critical) +
         "\n#! ceiling_factor=1.65\n#! fd_ceiling_factor=3\n#! fd_b_factor=2\n#! pilot_seed=7\n#! "
         "measured_seed=9\n"
         "id,instrument,greek,reference,N,B,seed,se_ceiling,b,status\n";
}

std::string Row(const std::string& reference = "REF", const std::string& ceiling = "1",
                const std::string& b = "0") {
  return "a," + kInstrument + ",value," + reference + ",64000,64,9," + ceiling + "," + b + ",run\n";
}

struct Outcome {
  RunSummary summary;
  std::string text;
};

Outcome Execute(const std::string& text, const ReferenceTable& references, bool smoke = false) {
  const auto plan = DecodePlan(text);
  EXPECT_TRUE(plan.has_value()) << (plan ? "" : plan.error().message);
  std::ostringstream out;
  RunOptions options;
  options.threads = 2;
  options.smoke = smoke;
  const RunSummary summary = RunPlan(*plan, references, options, out);
  return {.summary = summary, .text = out.str()};
}

double Critical(std::size_t k) { return CriticalValue(0.01, k, 64); }

bool Has(const std::string& text, const std::string& needle) { return text.contains(needle); }

TEST(RunPlan, CleanRowPassesAndExitsZero) {
  const Outcome o = Execute(Header(1, Critical(1)) + Row(), References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 0) << o.text;
  EXPECT_EQ(o.summary.passed, 1U);
  EXPECT_TRUE(Has(o.text, "pass condition=none")) << o.text;
  EXPECT_TRUE(Has(o.text, "run=1 passed=1 failed=0 skipped=0 awaiting=0 K=1")) << o.text;
}

TEST(RunPlan, WrongReferenceFailsOnDistance) {
  const Outcome o = Execute(Header(1, Critical(1)) + Row(), References(TrueValue() + 5.0));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_EQ(o.summary.failed, 1U);
  EXPECT_TRUE(Has(o.text, "FAIL condition=distance")) << o.text;
}

TEST(RunPlan, NoisyRunFailsOnTheCeiling) {
  const Outcome o = Execute(Header(1, Critical(1)) + Row("REF", "1e-6"), References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_TRUE(Has(o.text, "FAIL condition=se-ceiling")) << o.text;
}

TEST(RunPlan, RowCountDifferentFromKFailsEvenWhenAllPass) {
  const Outcome o = Execute(Header(2, Critical(2)) + Row(), References(TrueValue()));
  EXPECT_EQ(o.summary.passed, 1U);
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_TRUE(Has(o.text, "ERROR: row count differs")) << o.text;
}

TEST(RunPlan, StaleCriticalValueFails) {
  const Outcome o = Execute(Header(1, 4.155) + Row(), References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_TRUE(Has(o.text, "ERROR: critical value differs")) << o.text;
}

TEST(RunPlan, MissingReferenceIsASkipAndFails) {
  const Outcome o = Execute(Header(1, Critical(1)) + Row("NOPE"), References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_EQ(o.summary.skipped, 1U);
  EXPECT_TRUE(Has(o.text, "SKIPPED: reference id not found")) << o.text;
}

TEST(RunPlan, ReferenceForAnotherContractIsASkipAndFails) {
  const ReferenceTable other = *DecodeReferences(
      "id,parameters,value,b,method,source\nREF,S0=1;K=1,1.0,0,closed form,made up\n");
  const Outcome o = Execute(Header(1, Critical(1)) + Row(), other);
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_TRUE(Has(o.text, "SKIPPED: reference parameters differ")) << o.text;
}

TEST(RunPlan, AllowanceDifferentFromTheReferenceFileIsASkipAndFails) {
  const Outcome o =
      Execute(Header(1, Critical(1)) + Row("REF", "1", "0.5"), References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_TRUE(Has(o.text, "SKIPPED: b differs")) << o.text;
}

// Found while choosing h: both rows printed the second row's numbers. A row must never be judged
// against a step it did not ask for.
TEST(RunPlan, TwoStepsForOneGreekOnOnePathSetAreASkipAndFail) {
  const std::string rows = "d1," + kInstrument + ",vega,FD:0.0001,64000,64,9,1,1e-5,run\n" + "d2," +
                           kInstrument + ",vega,FD:0.0002,64000,64,9,1,1e-5,run\n";
  const Outcome o = Execute(Header(2, Critical(2)) + rows, References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1);
  EXPECT_EQ(o.summary.skipped, 1U);
  EXPECT_TRUE(Has(o.text, "d2                 SKIPPED: another row uses a different step"))
      << o.text;
}

TEST(RunPlan, AwaitingRowsCountInKAndAreNotRun) {
  const std::string awaiting =
      "z,svi-surface:arithmetic,d_a_d05,phase3,-,64,-,-,-,awaiting-phase3\n";
  const Outcome o = Execute(Header(2, Critical(2)) + Row() + awaiting, References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 0) << o.text;
  EXPECT_EQ(o.summary.awaiting, 1U);
  EXPECT_TRUE(Has(o.text, "z                  awaiting-phase3")) << o.text;
  EXPECT_TRUE(Has(o.text, "run=1 passed=1 failed=0 skipped=0 awaiting=1 K=2")) << o.text;
}

TEST(RunPlan, FiniteDifferenceRowAgreesOnASmoothKernel) {
  const std::string row = "d," + kInstrument + ",vega,FD:0.0001,64000,64,9,1,1e-5,run\n";
  const Outcome o = Execute(Header(1, Critical(1)) + row, References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 0) << o.text;
}

// The same row shape on the hard indicator: the difference sees crossings and Dual does not.
TEST(RunPlan, FiniteDifferenceRowCatchesTheNaiveDelta) {
  const std::string hard = "hard:S0=100;K=100;H=95;sigma=0.3;r=0.1;q=0;T=0.2;m=50;type=call;spot=0";
  const std::string row = "d," + hard + ",delta,FD:0.5,640000,64,9,1,1e-3,run\n";
  const Outcome o = Execute(Header(1, Critical(1)) + row, References(TrueValue()));
  EXPECT_EQ(ExitCode(o.summary), 1) << o.text;
  EXPECT_TRUE(Has(o.text, "FAIL condition=distance")) << o.text;
}

TEST(RunPlan, SmokeRunSaysSoAndJudgesNothing) {
  const Outcome o =
      Execute(Header(1, Critical(1)) + Row("REF", "1e-12"), References(TrueValue() + 5.0),
              /*smoke=*/true);
  EXPECT_EQ(ExitCode(o.summary), 0) << o.text;
  EXPECT_TRUE(Has(o.text, "SMOKE RUN: reduced size, not a statistical result")) << o.text;
  EXPECT_TRUE(Has(o.text, "finite condition=not-judged")) << o.text;
  EXPECT_FALSE(Has(o.text, " pass ")) << o.text;
}

// A smoke run never touches the measured seed, so it cannot leak a look at the measured paths.
TEST(RunPlan, SmokeRunDoesNotUseTheMeasuredSeed) {
  const std::string text = Header(1, Critical(1)) + Row();
  const std::string full = Execute(text, References(TrueValue()), true).text;
  const std::string reseeded = [&] {
    std::string other = text;
    other.replace(other.find("measured_seed=9"), 15, "measured_seed=8");
    other.replace(other.find(",64,9,1,0,run"), 13, ",64,8,1,0,run");
    return Execute(other, References(TrueValue()), true).text;
  }();
  EXPECT_EQ(full, reseeded);
}

TEST(PlanTemplate, CoversEveryRequiredComparison) {
  const auto rows = PlanTemplate();
  std::set<std::string> ids;
  // By instrument kind: 102 GBM rows (run 1's 90 and the 12 knock-ins of stage 8) and 45 surface
  // rows. Whether a surface row is unresolved is the plan's, not the template's.
  std::size_t gbm = 0;
  std::size_t knock_in = 0;
  std::size_t surface = 0;
  std::size_t stage8 = 0;
  std::size_t fd = 0;
  for (const auto& row : rows) {
    EXPECT_TRUE(ids.insert(row.id).second) << row.id;
    EXPECT_EQ(row.status, RowStatus::kRun) << row.id;
    const auto instrument = ResolveInstrument(row.instrument);
    if (!instrument) FAIL() << row.id;
    switch (instrument->kind) {
      case InstrumentKind::kGbm:
        ++gbm;
        break;
      case InstrumentKind::kKnockIn:
        ++knock_in;
        break;
      case InstrumentKind::kSurface:
        ++surface;
        break;
    }
    stage8 += row.stage8 ? 1 : 0;
    EXPECT_EQ(row.stage8, instrument->kind != InstrumentKind::kGbm) << row.id;
    if (FiniteDifferenceStep(row.reference)) ++fd;
  }
  EXPECT_EQ(gbm + knock_in, 102U);
  EXPECT_EQ(knock_in, 12U);
  EXPECT_EQ(surface, 45U);
  EXPECT_EQ(stage8, 57U);
  EXPECT_EQ(fd, 29U);  // Asian five, plus four on each of six discrete barriers.
  const auto has = [&](const std::string& id, const std::string& greek,
                       const std::string& reference) {
    for (const auto& row : rows) {
      if (row.id == id) return row.greek == greek && row.reference == reference;
    }
    return false;
  };
  EXPECT_TRUE(has("VA.delta", "delta", "O1"));
  EXPECT_TRUE(has("VB.rho", "rho", "O2"));
  EXPECT_TRUE(has("VC.theta", "theta", "O3"));
  EXPECT_TRUE(has("GA.value", "value", "O4"));
  EXPECT_TRUE(has("GA.vega", "vega", "GA.vega"));
  EXPECT_TRUE(has("AA50K100.value", "value", "O9"));
  EXPECT_TRUE(has("AA50K100.theta", "theta", "FD:0.001"));
  EXPECT_TRUE(has("DB095.value", "value", "O5"));
  EXPECT_TRUE(has("DB095.delta", "delta", "O6"));
  EXPECT_TRUE(has("DB095.divrho", "divrho", "FD:0.0001"));
  EXPECT_TRUE(has("DBS.value", "value", "O8"));
  EXPECT_TRUE(has("CB095.value", "value", "O7"));
  EXPECT_TRUE(has("AA2.value", "value", "O11"));
}

TEST(PlanTemplate, EveryRunRowResolvesAgainstTheCommittedReferences) {
  const std::ifstream file("references/oracle_values.csv", std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  const auto references = DecodeReferences(text.str());
  ASSERT_TRUE(references.has_value());
  // The GBM rows, knock-ins included, by instrument kind. A surface row's reference is its
  // ladder's step, which only the plan holds.
  for (const auto& row : PlanTemplate()) {
    const auto instrument = ResolveInstrument(row.instrument);
    if (!instrument) FAIL() << row.id;
    EXPECT_EQ(row.paths % 64, 0U) << row.id;
    if (instrument->kind == InstrumentKind::kSurface) continue;
    if (FiniteDifferenceStep(row.reference)) continue;
    const Reference* reference = references->Find(row.reference);
    ASSERT_NE(reference, nullptr) << row.reference;
    EXPECT_EQ(reference->parameters, instrument->parameters) << row.id;
  }
}

// The pre-registered file itself. Runs nothing, so it cannot touch the measured seed.
TEST(CommittedPlan, MatchesTheTemplateAndTheStatedRule) {
  const std::ifstream file("references/comparison_plan.csv", std::ios::binary);
  ASSERT_TRUE(file.is_open());
  std::ostringstream text;
  text << file.rdbuf();
  const auto plan = DecodePlan(text.str());
  ASSERT_TRUE(plan.has_value());
  EXPECT_EQ(EncodePlan(*plan), text.str());

  const std::ifstream reference_file("references/oracle_values.csv", std::ios::binary);
  std::ostringstream reference_text;
  reference_text << reference_file.rdbuf();
  const auto references = DecodeReferences(reference_text.str());
  ASSERT_TRUE(references.has_value());

  const auto rows = PlanTemplate();
  const PlanHeader& header = plan->header;
  ASSERT_EQ(plan->rows.size(), rows.size());
  EXPECT_EQ(header.declared_k, rows.size());
  EXPECT_DOUBLE_EQ(header.alpha_f, 0.01);
  EXPECT_EQ(header.batches, 64U);
  EXPECT_DOUBLE_EQ(header.critical, CriticalValue(0.01, rows.size(), 64));
  EXPECT_DOUBLE_EQ(header.ceiling_factor, kCeilingFactor);
  EXPECT_DOUBLE_EQ(header.fd_ceiling_factor, kFdCeilingFactor);
  EXPECT_DOUBLE_EQ(header.fd_b_factor, kFdBFactor);
  EXPECT_NE(header.measured_seed, header.pilot_seed);
  EXPECT_NE(header.measured_seed, header.pilot_seed + 1);  // The smoke seed.

  for (std::size_t i = 0; i < rows.size(); ++i) {
    const PlanRow& row = plan->rows[i];
    EXPECT_EQ(row.id, rows[i].id);
    EXPECT_EQ(row.instrument, rows[i].instrument);
    EXPECT_EQ(row.greek, rows[i].greek);
    if (rows[i].stage8 && row.status == RowStatus::kAwaitingPhase3) {
      // Before stage 8's pilot: the placeholder.
      EXPECT_EQ(row.reference, kPhase3Placeholder) << row.id;
      continue;
    }
    const auto instrument = ResolveInstrument(row.instrument);
    if (!instrument) FAIL() << row.id;
    if (instrument->kind == InstrumentKind::kSurface) {
      // The ladder's FD:<h*>, or FD:<h_8> on an unresolved row, which fixes no ceiling or b.
      EXPECT_TRUE(FiniteDifferenceStep(row.reference).has_value()) << row.id;
      EXPECT_TRUE(row.status == RowStatus::kRun || row.status == RowStatus::kUnresolved) << row.id;
      if (row.status == RowStatus::kUnresolved) continue;
    } else {
      EXPECT_EQ(row.reference, rows[i].reference);
      EXPECT_EQ(row.status, rows[i].status);
    }
    if (row.status != RowStatus::kRun) continue;
    EXPECT_EQ(row.paths, rows[i].paths) << row.id;
    EXPECT_EQ(row.batches, 64U) << row.id;
    EXPECT_EQ(row.seed, header.measured_seed) << row.id;
    EXPECT_GT(row.se_ceiling, 0.0) << row.id;
    if (FiniteDifferenceStep(row.reference)) {
      EXPECT_GT(row.b, 0.0) << row.id;
    } else {
      const Reference* reference = references->Find(row.reference);
      ASSERT_NE(reference, nullptr) << row.id;
      EXPECT_EQ(row.b, reference->b) << row.id;
    }
  }
}

TEST(BuildPlan, AppliesTheStatedRule) {
  const std::vector<PlanTemplateRow> rows = {
      {.id = "a.value",
       .instrument = kInstrument,
       .greek = "value",
       .reference = "REF",
       .paths = 6400,
       .status = RowStatus::kRun},
      {.id = "a.vega",
       .instrument = kInstrument,
       .greek = "vega",
       .reference = "FD:0.0001",
       .paths = 6400,
       .status = RowStatus::kRun},
      {.id = "z",
       .instrument = "svi-surface:arithmetic",
       .greek = "d_a_d05",
       .reference = "phase3",
       .paths = 0,
       .status = RowStatus::kAwaitingPhase3},
  };
  PilotFile pilot;
  pilot.config.seed = 7;
  pilot.config.batches = 64;
  pilot.rows = {{.id = "a.value",
                 .paths = 1600,
                 .estimate = 1.0,
                 .reference = 1.0,
                 .se = 0.04,
                 .two_h_mean = 0.0,
                 .two_h_se = 0.0},
                {.id = "a.vega",
                 .paths = 1600,
                 .estimate = 1.0,
                 .reference = 1.0,
                 .se = 0.01,
                 .two_h_mean = 3e-5,
                 .two_h_se = 1e-6}};
  const Plan plan = BuildPlan(rows, References(1.0), pilot, 9);
  ASSERT_EQ(plan.rows.size(), 3U);
  EXPECT_EQ(plan.header.declared_k, 3U);
  EXPECT_EQ(plan.header.critical, CriticalValue(0.01, 3, 64));
  // 1.65 * 0.04 * sqrt(1600 / 6400) = 0.033, up to three figures.
  EXPECT_NEAR(plan.rows[0].se_ceiling, 0.033, 1e-12);
  EXPECT_EQ(plan.rows[0].b, 0.0);
  EXPECT_EQ(plan.rows[0].seed, 9U);
  // 3 * 0.01 * sqrt(1600 / 6400) = 0.015: FD rows take their own factor.
  EXPECT_NEAR(plan.rows[1].se_ceiling, 0.015, 1e-12);
  const double truncation = (3e-5 + plan.header.critical * 1e-6) / 3.0;
  EXPECT_GE(plan.rows[1].b, 2.0 * truncation);
  EXPECT_LE(plan.rows[1].b, 2.0 * truncation * 1.01);
  EXPECT_EQ(plan.rows[2].status, RowStatus::kAwaitingPhase3);
  const auto decoded = DecodePlan(EncodePlan(plan));
  ASSERT_TRUE(decoded.has_value()) << decoded.error().message;
  EXPECT_EQ(*decoded, plan);
}

// A run row with no pilot row would leave the plan one row short of its K, so it is refused.
TEST(BuildPlan, RefusesARunRowWithNoPilotRow) {
  const std::vector<PlanTemplateRow> rows = {{.id = "a.value",
                                              .instrument = kInstrument,
                                              .greek = "value",
                                              .reference = "REF",
                                              .paths = 6400,
                                              .status = RowStatus::kRun}};
  PilotFile pilot;
  pilot.config.seed = 7;
  pilot.config.batches = 64;
  try {
    (void)BuildPlan(rows, References(1.0), pilot, 9);
    FAIL() << "a plan was built without the row's pilot";
  } catch (const std::runtime_error& error) {
    EXPECT_STREQ(error.what(), "emit-plan: no pilot row for a.value");
  }
}

// A run row whose reference is not in the table would have no pilot row, so the pilot refuses it.
TEST(Pilot, RefusesARunRowWithNoReference) {
  const std::vector<PlanTemplateRow> rows = {{.id = "a.value",
                                              .instrument = kInstrument,
                                              .greek = "value",
                                              .reference = "ABSENT",
                                              .paths = 6400,
                                              .status = RowStatus::kRun}};
  PilotConfig config;
  config.seed = 7;
  std::ostringstream log;
  try {
    (void)RunPilot(rows, References(1.0), config, log);
    FAIL() << "the pilot ran a row with no reference";
  } catch (const std::runtime_error& error) {
    EXPECT_STREQ(error.what(), "pilot: no reference ABSENT for a.value");
  }
}

TEST(Pilot, FileRoundTrips) {
  PilotConfig config;
  config.seed = 7;
  const std::vector<PilotRow> rows = {{.id = "a",
                                       .paths = 1600,
                                       .estimate = 1.5,
                                       .reference = 1.25,
                                       .se = 0.04,
                                       .two_h_mean = 3e-5,
                                       .two_h_se = 1e-6}};
  PilotFile file;
  ASSERT_TRUE(DecodePilot(EncodePilot(rows, config), file));
  EXPECT_EQ(file.config.seed, 7U);
  ASSERT_EQ(file.rows.size(), 1U);
  EXPECT_EQ(file.rows[0].two_h_se, 1e-6);
  EXPECT_FALSE(DecodePilot("garbage,row\n1,2\n", file));
}

}  // namespace
}  // namespace aadp::oracle_runner
