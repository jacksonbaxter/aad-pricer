// The fingerprint refuses a plan that disagrees with itself: rows not K, or a critical value not
// its own. Each case runs one row of the committed plan, a European call, so no data is needed.
#include <gtest/gtest.h>

#include <fstream>
#include <ios>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "oracle/plan.hpp"
#include "oracle/references.hpp"
#include "oracle/tolerance.hpp"
#include "production.hpp"

namespace aadp::oracle_runner {
namespace {

std::string ReadFile(const std::string& path) {
  const std::ifstream file(path, std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

struct Inputs {
  Plan plan;
  ReferenceTable references;
};

// The committed plan cut to its first row, with K and the critical value made right for one row.
Inputs OneRow() {
  auto plan = DecodePlan(ReadFile("references/comparison_plan.csv"));
  auto references = DecodeReferences(ReadFile("references/oracle_values.csv"));
  if (!plan || !references) throw std::runtime_error("the committed plan or references");
  plan->rows.resize(1);
  plan->header.declared_k = 1;
  plan->header.critical = CriticalValue(plan->header.alpha_f, 1, plan->header.batches);
  return {.plan = *std::move(plan), .references = *std::move(references)};
}

TEST(FingerprintPlan, AConsistentPlanGivesOneLinePerRow) {
  const Inputs in = OneRow();
  ASSERT_EQ(in.plan.rows.front().id, "VA.value");
  const std::string out = Fingerprint(in.plan, in.references, nullptr, 1);
  EXPECT_EQ(out.rfind("VA.value estimate=0x", 0), 0U) << out;
  EXPECT_EQ(out.find('\n'), out.size() - 1) << out;
}

TEST(FingerprintPlan, RefusesARowCountThatIsNotK) {
  Inputs in = OneRow();
  in.plan.header.declared_k = 2;
  try {
    (void)Fingerprint(in.plan, in.references, nullptr, 1);
    FAIL() << "a plan of 1 row with K 2 gave a fingerprint";
  } catch (const std::runtime_error& error) {
    EXPECT_STREQ(error.what(), "fingerprint: the plan has 1 rows, its K is 2");
  }
}

TEST(FingerprintPlan, RefusesACriticalValueThatIsNotItsOwn) {
  Inputs in = OneRow();
  in.plan.header.critical += 1e-6;
  try {
    (void)Fingerprint(in.plan, in.references, nullptr, 1);
    FAIL() << "a plan with another critical value gave a fingerprint";
  } catch (const std::runtime_error& error) {
    EXPECT_EQ(std::string(error.what()).rfind("fingerprint: the critical value is ", 0), 0U)
        << error.what();
  }
}

}  // namespace
}  // namespace aadp::oracle_runner
