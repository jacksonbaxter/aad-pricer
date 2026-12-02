// Generic harness, bar item B19: one table of operations, each a generic lambda instantiated on
// double and on Dual. Every operation is checked against finite differences, and against double
// at NaN, inf and zero. The same checks then run on the tape's active type, ad::Real, under a tape
// scope, for the operations the tape has (below), together with the floating-point exception
// flags each raises against double's.
//
// Finite-difference tolerance is fixed from the method: the five-point stencil has truncation
// h^4 |f^(5)| / 30 and round-off about 1e-16 |f| / h. The tightest point is inverse_normal at
// 0.01 and 0.99, 0.01 from its singularity: f' = 37.5 and f^(5) = 7.1e10 there, so truncation at
// h = 1e-4 is 2.4e-7, or 6.3e-9 |f'|, against a tolerance of 3.9e-7: a margin of only 1.6.
// Round-off is 1e-12 |f|. A wrong chain rule misses 1e-8 relative to 1 + |derivative| by far
// more than that.
#include "support/dual.hpp"

#include <gtest/gtest.h>

#include <cfenv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

// The pricer area, which builds the tape, links it and sets this. Without that area the taped
// half is one visible skip.
#ifndef AADP_DUAL_TEST_ON_TAPE
#define AADP_DUAL_TEST_ON_TAPE 0
#endif
#if AADP_DUAL_TEST_ON_TAPE
#include "ad/real.hpp"
#include "ad/tape.hpp"
#include "pricer/normal_cdf.hpp"
#include "pricer/real_ops.hpp"
#endif

namespace aadp::test {
namespace {

using std::exp;
using std::expm1;
using std::fabs;
using std::log;
using std::log1p;
using std::max;
using std::min;
using std::pow;
using std::sqrt;

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

struct UnaryOp {
  std::string name;
  std::function<double(double)> on_double;
  std::function<Dual(const Dual&)> on_dual;
  std::vector<double> smooth_points;
};

struct BinaryOp {
  std::string name;
  std::function<double(double, double)> on_double;
  std::function<Dual(const Dual&, const Dual&)> on_dual;
  std::vector<std::pair<double, double>> smooth_points;
};

template <class F>
UnaryOp Unary(std::string name, F f, std::vector<double> points) {
  return {std::move(name), [f](double x) { return f(x); }, [f](const Dual& x) { return f(x); },
          std::move(points)};
}

template <class F>
BinaryOp Binary(std::string name, F f, std::vector<std::pair<double, double>> points) {
  return {std::move(name), [f](double a, double b) { return f(a, b); },
          [f](const Dual& a, const Dual& b) { return f(a, b); }, std::move(points)};
}

const std::vector<double> kEverywhere = {-3.0, -1.0, -0.25, 0.25, 0.5, 1.0, 2.5};
const std::vector<double> kPositive = {0.05, 0.25, 0.5, 1.0, 2.5, 40.0};
const std::vector<double> kProbability = {0.01, 0.1, 0.3, 0.5, 0.7, 0.99};

std::vector<UnaryOp> UnaryOps() {
  return {
      Unary(
          "negate", [](auto x) { return -x; }, kEverywhere),
      Unary(
          "plus", [](auto x) { return +x; }, kEverywhere),
      Unary(
          "exp", [](auto x) { return exp(x); }, kEverywhere),
      Unary(
          "expm1", [](auto x) { return expm1(x); }, kEverywhere),
      Unary(
          "log", [](auto x) { return log(x); }, kPositive),
      Unary("log1p", [](auto x) { return log1p(x); }, {-0.5, 0.0, 0.5, 3.0}),
      Unary(
          "sqrt", [](auto x) { return sqrt(x); }, kPositive),
      Unary(
          "fabs", [](auto x) { return fabs(x); }, kEverywhere),
      Unary(
          "normal_pdf", [](auto x) { return normal_pdf(x); }, kEverywhere),
      Unary(
          "normal_cdf", [](auto x) { return normal_cdf(x); }, kEverywhere),
      Unary(
          "inverse_normal", [](auto p) { return inverse_normal(p); }, kProbability),
      Unary(
          "pow_const_exponent", [](auto x) { return pow(x, 2.5); }, kPositive),
      Unary(
          "pow_const_base", [](auto x) { return pow(1.7, x); }, kEverywhere),
      Unary(
          "add_double", [](auto x) { return x + 2.0; }, kEverywhere),
      Unary(
          "double_add", [](auto x) { return 2.0 + x; }, kEverywhere),
      Unary(
          "sub_double", [](auto x) { return x - 2.0; }, kEverywhere),
      Unary(
          "double_sub", [](auto x) { return 2.0 - x; }, kEverywhere),
      Unary(
          "mul_double", [](auto x) { return x * 2.0; }, kEverywhere),
      Unary(
          "double_mul", [](auto x) { return 2.0 * x; }, kEverywhere),
      Unary(
          "div_double", [](auto x) { return x / 2.0; }, kEverywhere),
      Unary(
          "double_div", [](auto x) { return 2.0 / x; }, kEverywhere),
      Unary(
          "compound_add",
          [](auto x) {
            auto y = x;
            y += x * x;
            return y;
          },
          kEverywhere),
      Unary(
          "compound_sub",
          [](auto x) {
            auto y = x;
            y -= x * x;
            return y;
          },
          kEverywhere),
      Unary(
          "compound_mul",
          [](auto x) {
            auto y = x;
            y *= x;
            return y;
          },
          kEverywhere),
      Unary(
          "compound_div",
          [](auto x) {
            auto y = x + 3.5;
            y /= x;
            return y;
          },
          kEverywhere),
  };
}

std::vector<BinaryOp> BinaryOps() {
  const std::vector<std::pair<double, double>> points = {
      {0.5, 2.0}, {3.0, 0.25}, {-1.5, 2.5}, {2.0, -0.75}, {-0.5, -2.0}};
  const std::vector<std::pair<double, double>> distinct = {{0.5, 2.0}, {3.0, 0.25}, {-1.5, 2.5}};
  return {
      Binary(
          "add", [](auto a, auto b) { return a + b; }, points),
      Binary(
          "sub", [](auto a, auto b) { return a - b; }, points),
      Binary(
          "mul", [](auto a, auto b) { return a * b; }, points),
      Binary(
          "div", [](auto a, auto b) { return a / b; }, points),
      Binary("pow", [](auto a, auto b) { return pow(a, b); },
             {{0.5, 2.0}, {3.0, 0.25}, {2.0, -0.75}}),
      Binary(
          "max", [](auto a, auto b) { return max(a, b); }, distinct),
      Binary(
          "min", [](auto a, auto b) { return min(a, b); }, distinct),
  };
}

// Five-point stencil.
template <class F>
double Derivative(const F& f, double x) {
  constexpr double h = 1e-4;
  return (-f(x + 2 * h) + 8 * f(x + h) - 8 * f(x - h) + f(x - 2 * h)) / (12 * h);
}

constexpr double kFdTolerance = 1e-8;

TEST(DualGeneric, EveryUnaryOpMatchesFiniteDifferences) {
  for (const UnaryOp& op : UnaryOps()) {
    for (const double x : op.smooth_points) {
      for (std::size_t slot = 0; slot < kTangents; ++slot) {
        const Dual out = op.on_dual(Dual::Variable(x, slot));
        const double expected = Derivative(op.on_double, x);
        EXPECT_NEAR(out.tangent[slot], expected, kFdTolerance * (1.0 + std::fabs(expected)))
            << op.name << " at " << x << " slot " << slot;
        for (std::size_t other = 0; other < kTangents; ++other) {
          if (other != slot) {
            EXPECT_EQ(out.tangent[other], 0.0) << op.name;
          }
        }
      }
    }
  }
}

TEST(DualGeneric, EveryBinaryOpMatchesFiniteDifferences) {
  for (const BinaryOp& op : BinaryOps()) {
    for (const auto& [a, b] : op.smooth_points) {
      const Dual out = op.on_dual(Dual::Variable(a, 1), Dual::Variable(b, 3));
      const double along_a = Derivative([&](double x) { return op.on_double(x, b); }, a);
      const double along_b = Derivative([&](double x) { return op.on_double(a, x); }, b);
      EXPECT_NEAR(out.tangent[1], along_a, kFdTolerance * (1.0 + std::fabs(along_a))) << op.name;
      EXPECT_NEAR(out.tangent[3], along_b, kFdTolerance * (1.0 + std::fabs(along_b))) << op.name;
      EXPECT_EQ(out.tangent[0], 0.0) << op.name;
    }
  }
}

// Same bits, including the sign of zero and NaN-ness, so a Dual kernel takes every branch a
// double kernel takes.
bool SameValue(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
  return a == b && std::signbit(a) == std::signbit(b);
}

const std::vector<double> kSpecial = {0.0,  -0.0,   1.0,     -1.0,  kInf,  -kInf,
                                      kNan, 1e-320, -1e-320, 1e308, -1e308};

TEST(DualParity, ValuesMatchDoubleAtSpecialInputs) {
  for (const UnaryOp& op : UnaryOps()) {
    for (const double x : kSpecial) {
      EXPECT_TRUE(SameValue(op.on_dual(Dual(x)).value, op.on_double(x))) << op.name << " at " << x;
      EXPECT_TRUE(SameValue(op.on_dual(Dual::Variable(x, 2)).value, op.on_double(x)))
          << op.name << " at " << x;
    }
  }
  for (const BinaryOp& op : BinaryOps()) {
    for (const double a : kSpecial) {
      for (const double b : kSpecial) {
        EXPECT_TRUE(SameValue(op.on_dual(Dual(a), Dual(b)).value, op.on_double(a, b)))
            << op.name << " at " << a << ", " << b;
      }
    }
  }
}

// A constant has no derivative wherever its local derivative is inf or NaN.
TEST(DualParity, ZeroTangentStaysZero) {
  for (const UnaryOp& op : UnaryOps()) {
    for (const double x : kSpecial) {
      const Dual out = op.on_dual(Dual(x));
      for (const double t : out.tangent) EXPECT_EQ(t, 0.0) << op.name << " at " << x;
    }
  }
  for (const BinaryOp& op : BinaryOps()) {
    for (const double a : kSpecial) {
      for (const double b : kSpecial) {
        const Dual out = op.on_dual(Dual(a), Dual(b));
        for (const double t : out.tangent) EXPECT_EQ(t, 0.0) << op.name;
      }
    }
  }
}

// One-sided limits written out, so the IEEE behaviour on a live tangent is a stated contract.
TEST(DualParity, LiveTangentAtSingularities) {
  const auto seed = [](double x) { return Dual::Variable(x, 0); };
  EXPECT_EQ(sqrt(seed(0.0)).tangent[0], kInf);
  EXPECT_EQ(log(seed(0.0)).tangent[0], kInf);
  EXPECT_EQ(log(seed(0.0)).value, -kInf);
  EXPECT_TRUE(std::isnan(log(seed(-1.0)).value));
  EXPECT_EQ(inverse_normal(seed(0.0)).value, -kInf);
  EXPECT_TRUE(std::isnan(inverse_normal(seed(0.0)).tangent[0]) ||
              std::isinf(inverse_normal(seed(0.0)).tangent[0]));
  EXPECT_TRUE(std::isnan(inverse_normal(seed(kNan)).tangent[0]));
  EXPECT_TRUE(std::isnan(exp(seed(kNan)).tangent[0]));
  // A sum's local derivatives are 1 whatever the value, so the NaN stays in the value here. In a
  // product the NaN is itself a local derivative, so it reaches the tangent.
  EXPECT_TRUE(std::isnan((seed(kNan) + seed(1.0)).value));
  EXPECT_EQ((seed(kNan) + seed(1.0)).tangent[0], 2.0);
  EXPECT_TRUE(std::isnan((seed(kNan) * seed(1.0)).tangent[0]));
  EXPECT_EQ(exp(seed(-kInf)).tangent[0], 0.0);
  EXPECT_EQ(exp(seed(kInf)).tangent[0], kInf);
  EXPECT_EQ(normal_cdf(seed(kInf)).value, 1.0);
  EXPECT_EQ(normal_cdf(seed(kInf)).tangent[0], 0.0);
  EXPECT_EQ((seed(1.0) / Dual(0.0)).value, kInf);
  EXPECT_TRUE(std::isnan((seed(0.0) / seed(0.0)).value));
}

TEST(DualParity, ComparisonsMatchDouble) {
  for (const double a : kSpecial) {
    for (const double b : kSpecial) {
      const Dual x(a);
      const Dual y(b);
      EXPECT_EQ(x == y, a == b);
      EXPECT_EQ(x != y, a != b);
      EXPECT_EQ(x < y, a < b);
      EXPECT_EQ(x <= y, a <= b);
      EXPECT_EQ(x > y, a > b);
      EXPECT_EQ(x >= y, a >= b);
      EXPECT_EQ(x > b, a > b);
      EXPECT_EQ(a < y, a < b);
    }
  }
}

// Whole-expression check: products of the Phi route used by one-step survival.
TEST(DualChain, ComposedExpressionMatchesFiniteDifferences) {
  const auto f = [](auto x) {
    const auto p = normal_cdf(x);
    return log(p) * inverse_normal(p * 0.75) + exp(-x * x) / sqrt(1.0 + x * x);
  };
  for (const double x : {-1.5, -0.2, 0.3, 1.2}) {
    const double expected = Derivative([&](double v) { return f(v); }, x);
    EXPECT_NEAR(f(Dual::Variable(x, 4)).tangent[4], expected,
                kFdTolerance * (1.0 + std::fabs(expected)));
  }
}

TEST(DualSeeding, TangentsStayInTheirOwnSlots) {
  const Dual a = Dual::Variable(2.0, 0);
  const Dual b = Dual::Variable(3.0, 1);
  const Dual product = a * b;
  EXPECT_EQ(product.tangent[0], 3.0);
  EXPECT_EQ(product.tangent[1], 2.0);
  EXPECT_EQ(product.tangent[2], 0.0);
}

// The same harness on the tape's active type, ad::Real, under a tape scope. Each operation the tape
// has is written once, with the pricer's names, so the double side is src/pricer/real_ops.hpp's
// (src/math/ and the pricer's normal CDF, which the tape's values are bit for bit) and the Real
// side src/ad/real.hpp's. The tape has no expm1, log1p, fabs, normal pdf or pow, so those rows of
// the table above have no taped row. Derivatives come from a reverse sweep and from a forward
// tangent sweep, against the same finite differences and tolerance as above.
#if AADP_DUAL_TEST_ON_TAPE
namespace taped {

using ad::Real;
using pricer::Exp;
using pricer::InverseNormal;
using pricer::Log;
using pricer::Max;
using pricer::Min;
using pricer::NormalCdf;
using pricer::Sqrt;

struct TapedUnaryOp {
  std::string name;
  std::function<double(double)> on_double;
  std::function<Real(const Real&)> on_real;
  std::vector<double> smooth_points;
};

struct TapedBinaryOp {
  std::string name;
  std::function<double(double, double)> on_double;
  std::function<Real(const Real&, const Real&)> on_real;
  std::vector<std::pair<double, double>> smooth_points;
};

template <class F>
TapedUnaryOp TapedUnary(std::string name, F f, std::vector<double> points) {
  return {std::move(name), [f](double x) { return f(x); }, [f](const Real& x) { return f(x); },
          std::move(points)};
}

template <class F>
TapedBinaryOp TapedBinary(std::string name, F f, std::vector<std::pair<double, double>> points) {
  return {std::move(name), [f](double a, double b) { return f(a, b); },
          [f](const Real& a, const Real& b) { return f(a, b); }, std::move(points)};
}

std::vector<TapedUnaryOp> TapedUnaryOps() {
  return {
      TapedUnary(
          "negate", [](auto x) { return -x; }, kEverywhere),
      TapedUnary(
          "plus", [](auto x) { return +x; }, kEverywhere),
      TapedUnary(
          "exp", [](auto x) { return Exp(x); }, kEverywhere),
      TapedUnary(
          "log", [](auto x) { return Log(x); }, kPositive),
      TapedUnary(
          "sqrt", [](auto x) { return Sqrt(x); }, kPositive),
      TapedUnary(
          "normal_cdf", [](auto x) { return NormalCdf(x); }, kEverywhere),
      TapedUnary(
          "inverse_normal", [](auto p) { return InverseNormal(p); }, kProbability),
      TapedUnary(
          "add_double", [](auto x) { return x + 2.0; }, kEverywhere),
      TapedUnary(
          "double_add", [](auto x) { return 2.0 + x; }, kEverywhere),
      TapedUnary(
          "sub_double", [](auto x) { return x - 2.0; }, kEverywhere),
      TapedUnary(
          "double_sub", [](auto x) { return 2.0 - x; }, kEverywhere),
      TapedUnary(
          "mul_double", [](auto x) { return x * 2.0; }, kEverywhere),
      TapedUnary(
          "double_mul", [](auto x) { return 2.0 * x; }, kEverywhere),
      TapedUnary(
          "div_double", [](auto x) { return x / 2.0; }, kEverywhere),
      TapedUnary(
          "double_div", [](auto x) { return 2.0 / x; }, kEverywhere),
      TapedUnary(
          "compound_add",
          [](auto x) {
            auto y = x;
            y += x * x;
            return y;
          },
          kEverywhere),
      TapedUnary(
          "compound_sub",
          [](auto x) {
            auto y = x;
            y -= x * x;
            return y;
          },
          kEverywhere),
      TapedUnary(
          "compound_mul",
          [](auto x) {
            auto y = x;
            y *= x;
            return y;
          },
          kEverywhere),
      TapedUnary(
          "compound_div",
          [](auto x) {
            auto y = x + 3.5;
            y /= x;
            return y;
          },
          kEverywhere),
  };
}

std::vector<TapedBinaryOp> TapedBinaryOps() {
  const std::vector<std::pair<double, double>> points = {
      {0.5, 2.0}, {3.0, 0.25}, {-1.5, 2.5}, {2.0, -0.75}, {-0.5, -2.0}};
  const std::vector<std::pair<double, double>> distinct = {{0.5, 2.0}, {3.0, 0.25}, {-1.5, 2.5}};
  return {
      TapedBinary(
          "add", [](auto a, auto b) { return a + b; }, points),
      TapedBinary(
          "sub", [](auto a, auto b) { return a - b; }, points),
      TapedBinary(
          "mul", [](auto a, auto b) { return a * b; }, points),
      TapedBinary(
          "div", [](auto a, auto b) { return a / b; }, points),
      TapedBinary(
          "max", [](auto a, auto b) { return Max(a, b); }, distinct),
      TapedBinary(
          "min", [](auto a, auto b) { return Min(a, b); }, distinct),
  };
}

// d out / d x by a reverse sweep and by a forward tangent sweep of one recording.
struct Sweeps {
  double reverse = 0.0;
  double forward = 0.0;
};

Sweeps UnaryDerivatives(const TapedUnaryOp& op, double x) {
  ad::Tape tape;
  const ad::TapeScope scope(tape);
  const Real in = tape.Register(x);
  const ad::Position start = tape.GetPosition();
  const Real out = op.on_real(in);
  tape.SetTangent(in, 1.0);
  tape.SweepForward(start);
  Sweeps s{.reverse = 0.0, .forward = tape.Tangent(out)};
  tape.AddAdjoint(out, 1.0);
  tape.SweepBack(tape.GetPosition(), start);
  s.reverse = tape.Adjoint(in);
  return s;
}

std::pair<Sweeps, Sweeps> BinaryDerivatives(const TapedBinaryOp& op, double a, double b) {
  ad::Tape tape;
  const ad::TapeScope scope(tape);
  const Real x = tape.Register(a);
  const Real y = tape.Register(b);
  const ad::Position start = tape.GetPosition();
  const Real out = op.on_real(x, y);
  std::pair<Sweeps, Sweeps> s;
  tape.SetTangent(x, 1.0);
  tape.SweepForward(start);
  s.first.forward = tape.Tangent(out);
  tape.ClearTangents();
  tape.SetTangent(y, 1.0);
  tape.SweepForward(start);
  s.second.forward = tape.Tangent(out);
  tape.AddAdjoint(out, 1.0);
  tape.SweepBack(tape.GetPosition(), start);
  s.first.reverse = tape.Adjoint(x);
  s.second.reverse = tape.Adjoint(y);
  return s;
}

TEST(TapeGeneric, EveryUnaryOpMatchesFiniteDifferences) {
  std::size_t checked = 0;
  for (const TapedUnaryOp& op : TapedUnaryOps()) {
    for (const double x : op.smooth_points) {
      const double expected = Derivative(op.on_double, x);
      const Sweeps s = UnaryDerivatives(op, x);
      const double tolerance = kFdTolerance * (1.0 + std::fabs(expected));
      EXPECT_NEAR(s.reverse, expected, tolerance) << op.name << " at " << x;
      EXPECT_NEAR(s.forward, expected, tolerance) << op.name << " at " << x;
      ++checked;
    }
  }
  EXPECT_GT(checked, 0U);
}

TEST(TapeGeneric, EveryBinaryOpMatchesFiniteDifferences) {
  for (const TapedBinaryOp& op : TapedBinaryOps()) {
    for (const auto& [a, b] : op.smooth_points) {
      const auto [along_a, along_b] = BinaryDerivatives(op, a, b);
      const double want_a = Derivative([&](double x) { return op.on_double(x, b); }, a);
      const double want_b = Derivative([&](double x) { return op.on_double(a, x); }, b);
      const double tol_a = kFdTolerance * (1.0 + std::fabs(want_a));
      const double tol_b = kFdTolerance * (1.0 + std::fabs(want_b));
      EXPECT_NEAR(along_a.reverse, want_a, tol_a) << op.name;
      EXPECT_NEAR(along_a.forward, want_a, tol_a) << op.name;
      EXPECT_NEAR(along_b.reverse, want_b, tol_b) << op.name;
      EXPECT_NEAR(along_b.forward, want_b, tol_b) << op.name;
    }
  }
}

// The values at NaN, inf, zero and the other special inputs are double's, bit for bit, whether
// the operand is a constant or on the tape; a constant records nothing.
TEST(TapeParity, ValuesMatchDoubleAtSpecialInputs) {
  ad::Tape tape;
  const ad::TapeScope scope(tape);
  for (const TapedUnaryOp& op : TapedUnaryOps()) {
    for (const double x : kSpecial) {
      const Real passive = op.on_real(Real(x));
      EXPECT_FALSE(passive.active()) << op.name << " at " << x;
      EXPECT_TRUE(SameValue(passive.value(), op.on_double(x))) << op.name << " at " << x;
      EXPECT_TRUE(SameValue(op.on_real(tape.Register(x)).value(), op.on_double(x)))
          << op.name << " at " << x;
    }
  }
  for (const TapedBinaryOp& op : TapedBinaryOps()) {
    for (const double a : kSpecial) {
      for (const double b : kSpecial) {
        const double want = op.on_double(a, b);
        const Real passive = op.on_real(Real(a), Real(b));
        EXPECT_FALSE(passive.active()) << op.name << " at " << a << ", " << b;
        EXPECT_TRUE(SameValue(passive.value(), want)) << op.name << " at " << a << ", " << b;
        EXPECT_TRUE(SameValue(op.on_real(tape.Register(a), Real(b)).value(), want)) << op.name;
        EXPECT_TRUE(SameValue(op.on_real(Real(a), tape.Register(b)).value(), want)) << op.name;
        EXPECT_TRUE(SameValue(op.on_real(tape.Register(a), tape.Register(b)).value(), want))
            << op.name << " at " << a << ", " << b;
      }
    }
  }
}

// Floating-point exception flags. On a constant an operation raises exactly the flags its double
// raises. On the tape it differs by design: recording computes the partials at once, in double, so
// the taped operation raises its double's flags and those of its partials' arithmetic, and nothing
// else. The partials are those of src/ad/real.hpp, written below as it computes them; at the
// special inputs they divide by zero, overflow, underflow and make NaN where the value does not
// (log at 0: 1 / 0; a / b at b = 1e-320: 1 / b overflows and b b underflows). Inexact is left
// out: nearly every operation raises it. The inputs and the results go through volatile, so the
// flags read are the operation's own.
// A set of the four flags, as bits: <cfenv>'s macros are int.
using Flags = unsigned;
constexpr Flags Bit(int flag) { return static_cast<Flags>(flag); }
constexpr Flags kFlags = Bit(FE_DIVBYZERO) | Bit(FE_INVALID) | Bit(FE_OVERFLOW) | Bit(FE_UNDERFLOW);

Flags FlagsOf(const std::function<double()>& f) {
  std::feclearexcept(FE_ALL_EXCEPT);
  const volatile double sink = f();
  static_cast<void>(sink);
  return Bit(std::fetestexcept(static_cast<int>(kFlags)));
}

std::string FlagNames(Flags flags) {
  std::string out;
  for (const auto& [flag, name] :
       {std::pair{FE_DIVBYZERO, "divbyzero"}, std::pair{FE_INVALID, "invalid"},
        std::pair{FE_OVERFLOW, "overflow"}, std::pair{FE_UNDERFLOW, "underflow"}}) {
    if ((flags & Bit(flag)) != 0U) out += std::string(out.empty() ? "" : "|") + name;
  }
  return out.empty() ? "none" : out;
}

// The flags of the partials the tape computes when it records the operation on an active x. The
// rows not named here have partials that are constants or operand values: no arithmetic.
Flags UnaryPartialFlags(const std::string& op, double x) {
  volatile double in = x;
  if (op == "log") return FlagsOf([&] { return 1.0 / in; });
  if (op == "sqrt") return FlagsOf([&] { return 0.5 / Sqrt(in); });
  if (op == "normal_cdf") return FlagsOf([&] { return ad::NormalPdf(in); });
  if (op == "inverse_normal") {
    return FlagsOf([&] { return 1.0 / ad::NormalPdf(InverseNormal(in)); });
  }
  if (op == "double_div") return FlagsOf([&] { return -2.0 / (in * in); });
  if (op == "compound_div") {
    return FlagsOf([&] { return 1.0 / in; }) | FlagsOf([&] { return -(in + 3.5) / (in * in); });
  }
  return 0U;
}

// Likewise with both operands active.
Flags BinaryPartialFlags(const std::string& op, double a, double b) {
  volatile double va = a;
  volatile double vb = b;
  if (op == "div") {
    return FlagsOf([&] { return 1.0 / vb; }) | FlagsOf([&] { return -va / (vb * vb); });
  }
  return 0U;
}

TEST(TapeParity, ExceptionFlagsMatchDoubleAtSpecialInputs) {
  ad::Tape tape;
  const ad::TapeScope scope(tape);
  std::size_t partials_add_flags = 0;
  for (const TapedUnaryOp& op : TapedUnaryOps()) {
    for (const double special : kSpecial) {
      volatile double input = special;
      const Flags on_double = FlagsOf([&] { return op.on_double(input); });
      const Flags passive = FlagsOf([&] { return op.on_real(Real(input)).value(); });
      EXPECT_EQ(passive, on_double) << op.name << " at " << special << ": constant "
                                    << FlagNames(passive) << ", double " << FlagNames(on_double);
      const Real x = tape.Register(input);
      const Flags active = FlagsOf([&] { return op.on_real(x).value(); });
      const Flags partials = UnaryPartialFlags(op.name, special);
      EXPECT_EQ(active, on_double | partials)
          << op.name << " at " << special << ": taped " << FlagNames(active) << ", double "
          << FlagNames(on_double) << ", partials " << FlagNames(partials);
      if ((partials & ~on_double) != 0U) ++partials_add_flags;
    }
  }
  std::printf("measured: the partials add flags to %zu of %zu unary operation and input pairs\n",
              partials_add_flags, TapedUnaryOps().size() * kSpecial.size());
  EXPECT_GT(partials_add_flags, 0U) << "the special inputs no longer reach a partial's edge";
}

TEST(TapeParity, BinaryExceptionFlagsMatchDoubleAtSpecialInputs) {
  ad::Tape tape;
  const ad::TapeScope scope(tape);
  std::size_t partials_add_flags = 0;
  for (const TapedBinaryOp& op : TapedBinaryOps()) {
    for (const double special_a : kSpecial) {
      for (const double special_b : kSpecial) {
        volatile double a = special_a;
        volatile double b = special_b;
        const Flags on_double = FlagsOf([&] { return op.on_double(a, b); });
        const Flags passive = FlagsOf([&] { return op.on_real(Real(a), Real(b)).value(); });
        EXPECT_EQ(passive, on_double) << op.name << " at " << special_a << ", " << special_b;
        const Real x = tape.Register(a);
        const Real y = tape.Register(b);
        const Flags active = FlagsOf([&] { return op.on_real(x, y).value(); });
        const Flags partials = BinaryPartialFlags(op.name, special_a, special_b);
        EXPECT_EQ(active, on_double | partials)
            << op.name << " at " << special_a << ", " << special_b << ": taped "
            << FlagNames(active) << ", double " << FlagNames(on_double) << ", partials "
            << FlagNames(partials);
        if ((partials & ~on_double) != 0U) ++partials_add_flags;
      }
    }
  }
  std::printf("measured: the partials add flags to %zu binary operation and input pairs\n",
              partials_add_flags);
  EXPECT_GT(partials_add_flags, 0U) << "the special inputs no longer reach a partial's edge";
}

}  // namespace taped
#else
TEST(TapeGeneric, NeedsThePricerArea) {
  GTEST_SKIP() << "the pricer area is off, so there is no tape to run the harness on";
}
#endif

}  // namespace
}  // namespace aadp::test
