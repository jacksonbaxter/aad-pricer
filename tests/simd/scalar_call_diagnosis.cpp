// What the scalar math variants of aadp_bench_simd's simd-math workload pay for their indirect
// call: test-side, iteration only, never a result. bench/simd_bench.cpp times each scalar kernel
// by calling it through a function pointer held in the timed closure, once per value, while the
// lane kernels run inlined in an array loop. Here each of the four kernels runs over the bench's
// own inputs in three forms, through the harness (bench/harness.hpp), one thread:
//   indirect       the bench's loop as it is: a wrapper function by pointer, once per value
//   direct         an array function whose loop calls the kernel directly, the compiler free to
//                  inline, unroll or vectorise it
//   scalar-inline  the same loop with vectorising, interleaving and unrolling switched off: the
//                  bench's loop without the call, one value at a time
// Checked before timing, and recorded: every form's output is the indirect form's, bit for bit.
// Three more forms, each with its own check:
//   inverse-normal-scalar-inline-sorted  the inverse normal's scalar-inline loop over the same
//                  values in ascending order; its output is the scrambled form's as a multiset
//   exp-libm       the C library's std::exp in the scalar-inline loop over exp's inputs, within
//                  2 ULP of math::exp (not the same bits; the largest difference is recorded)
//   reference-loop another author's price-only Asian loop, rebuilt from its description
//                  (AddReferenceLoop), its price checked against the bench's own
//
//   aadp_simd_call_diagnosis [--aadp-scale=<d>] [--aadp-require-valid] [harness flags]
//
// --aadp-scale=<d> runs 1 / d of the 2^20 values a call and of the reference loop's paths.
// --reportable is refused.
#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build_info.hpp"
#include "harness.hpp"
#include "math/exp.hpp"
#include "math/inverse_normal.hpp"
#include "math/log.hpp"
#include "pricer/normal_cdf.hpp"
#include "rng/philox.hpp"
#include "simd/simd_pricer.hpp"

// The pragmas that keep a loop one value at a time.
#ifdef __clang__
#define AADP_ONE_VALUE_AT_A_TIME \
  _Pragma("clang loop vectorize(disable) interleave(disable) unroll(disable)")
#elifdef __GNUC__
#define AADP_ONE_VALUE_AT_A_TIME _Pragma("GCC novector") _Pragma("GCC unroll 1")
#else
#define AADP_ONE_VALUE_AT_A_TIME
#endif

namespace {

constexpr int kExitInvalid = 9;
constexpr std::size_t kValues = 1U << 20;

// As bench/simd_bench.cpp's ScalarExp and friends: out-of-line wrappers called by pointer.
double ScalarExp(double x) { return aadp::math::exp(x); }
double ScalarLog(double x) { return aadp::math::log(x); }
double ScalarInverseNormal(double p) { return aadp::math::inverse_normal(p); }
double ScalarNormalCdf(double x) { return aadp::pricer::NormalCdf(x); }

using Array = void (*)(std::span<const double>, std::span<double>);

template <double (*F)(double)>
[[gnu::noinline]] void Direct(std::span<const double> in, std::span<double> out) {
  for (std::size_t i = 0; i < in.size(); ++i) out[i] = F(in[i]);
}

template <double (*F)(double)>
[[gnu::noinline]] void ScalarInline(std::span<const double> in, std::span<double> out) {
  const std::size_t n = in.size();  // GCC ignores loop pragmas when the bound is a call
  AADP_ONE_VALUE_AT_A_TIME
  for (std::size_t i = 0; i < n; ++i) out[i] = F(in[i]);
}

// The kernels themselves, inline, so that the two array forms can inline them.
inline double InlineExp(double x) { return aadp::math::exp(x); }
inline double InlineLog(double x) { return aadp::math::log(x); }
inline double InlineInverseNormal(double p) { return aadp::math::inverse_normal(p); }
inline double InlineNormalCdf(double x) { return aadp::pricer::NormalCdf(x); }

struct Kernel {
  const char* name;
  double (*scalar)(double);
  Array direct;
  Array scalar_inline;
  double lo;
  double hi;
};

// bench/simd_bench.cpp's MathInputs, verbatim: the same values in the same order.
std::vector<double> MathInputs(const Kernel& k, std::size_t n) {
  std::vector<double> x(n);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i * 2654435761U) % n;
    const double t = (static_cast<double>(j) + 0.5) / static_cast<double>(n);
    x[i] = k.lo + (k.hi - k.lo) * t;
  }
  return x;
}

bool SameBits(double a, double b) {
  return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

struct Options {
  std::uint64_t scale = 1;
  bool require_valid = false;
  std::vector<std::string> rest;
};

bool ParseUnsigned(std::string_view text, std::uint64_t& out) {
  if (text.empty() || text.size() > 12) return false;
  out = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    out = (out * 10) + static_cast<std::uint64_t>(c - '0');
  }
  return true;
}

bool Parse(int argc, const char* const* argv, Options& options) {
  options.rest.emplace_back(argc > 0 ? argv[0] : "aadp_simd_call_diagnosis");
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg.starts_with("--aadp-scale=")) {
      if (!ParseUnsigned(arg.substr(13), options.scale) || options.scale < 1) return false;
    } else if (arg == "--aadp-require-valid") {
      options.require_valid = true;
    } else if (arg.starts_with("--aadp-") || arg == "--reportable") {
      return false;
    } else {
      options.rest.emplace_back(arg);
    }
  }
  return kValues / options.scale > 0;
}

// The three forms of one kernel as workloads, each array form checked against the indirect form
// first; returns how many checks failed and adds each check's line to `body`.
std::size_t AddKernel(const Kernel& k, std::size_t n, std::vector<aadp::bench::Workload>& timed,
                      std::string& body) {
  const auto in = std::make_shared<std::vector<double>>(MathInputs(k, n));
  std::vector<double> reference(n);
  for (std::size_t i = 0; i < n; ++i) reference[i] = k.scalar((*in)[i]);
  const std::string name = std::string("simd-call.") + k.name;
  const auto out_indirect = std::make_shared<std::vector<double>>(n);
  timed.push_back({.name = name + "-indirect",
                   .run =
                       [in, out_indirect, f = k.scalar](std::uint64_t units) {
                         for (std::uint64_t u = 0; u < units; ++u) {
                           for (std::size_t i = 0; i < in->size(); ++i) {
                             (*out_indirect)[i] = f((*in)[i]);
                           }
                           benchmark::DoNotOptimize(out_indirect->data());
                           benchmark::ClobberMemory();
                         }
                       },
                   .units = 1});
  std::size_t failed = 0;
  const std::array<std::pair<const char*, Array>, 2> forms = {
      {{"direct", k.direct}, {"scalar-inline", k.scalar_inline}}};
  for (const auto& [form, fn] : forms) {
    const auto out = std::make_shared<std::vector<double>>(n);
    fn(*in, *out);
    const bool same = std::ranges::equal(*out, reference, SameBits);
    failed += same ? 0 : 1;
    const std::string verdict = same ? "pass" : "FAILED";
    body += "check " + std::string(k.name) + "-" + form + "-bits: " + verdict + ", " +
            std::to_string(n) + " values against the indirect form\n";
    std::cerr << "aadp_simd_call_diagnosis: " << k.name << "-" << form << "-bits " << verdict
              << "\n";
    timed.push_back({.name = name + "-" + form,
                     .run =
                         [in, out, fn](std::uint64_t units) {
                           for (std::uint64_t u = 0; u < units; ++u) {
                             fn(*in, *out);
                             benchmark::DoNotOptimize(out->data());
                             benchmark::ClobberMemory();
                           }
                         },
                     .units = 1});
  }
  return failed;
}

// One array form as a workload: `fn` over `in` into `out`, once a unit.
aadp::bench::Workload ArrayWorkload(std::string name, std::shared_ptr<std::vector<double>> in,
                                    std::shared_ptr<std::vector<double>> out, Array fn) {
  return {.name = std::move(name),
          .run =
              [in = std::move(in), out = std::move(out), fn](std::uint64_t units) {
                for (std::uint64_t u = 0; u < units; ++u) {
                  fn(*in, *out);
                  benchmark::DoNotOptimize(out->data());
                  benchmark::ClobberMemory();
                }
              },
          .units = 1};
}

void AddCheck(std::string& body, const std::string& name, bool pass, const std::string& detail) {
  const std::string verdict = pass ? "pass" : "FAILED";
  body += "check " + name + ": " + verdict + ", " + detail + "\n";
  std::cerr << "aadp_simd_call_diagnosis: " << name << " " << verdict << "\n";
}

// The scalar-inline loop over the same values sorted ascending, so that the inverse normal's one
// branch (central or not) is taken in runs. Checked: the inputs are ascending, and the output is
// the scrambled form's as a multiset: both outputs sorted ascending by value, then equal bit for
// bit (no output is zero, so a -0 and a +0 cannot trade places). Returns 1 if the check failed.
std::size_t AddSorted(const Kernel& k, std::size_t n, std::vector<aadp::bench::Workload>& timed,
                      std::string& body) {
  const auto in = std::make_shared<std::vector<double>>(MathInputs(k, n));
  std::vector<double> scrambled(n);
  for (std::size_t i = 0; i < n; ++i) scrambled[i] = k.scalar((*in)[i]);
  std::ranges::sort(*in);
  const auto out = std::make_shared<std::vector<double>>(n);
  k.scalar_inline(*in, *out);
  std::vector<double> sorted_out = *out;
  std::ranges::sort(sorted_out);
  std::ranges::sort(scrambled);
  const bool pass =
      std::ranges::is_sorted(*in) && std::ranges::equal(sorted_out, scrambled, SameBits);
  const std::string name = std::string(k.name) + "-scalar-inline-sorted";
  AddCheck(
      body, name + "-multiset", pass,
      std::to_string(n) + " values ascending, output against the scrambled form's, both sorted");
  timed.push_back(ArrayWorkload("simd-call." + name, in, out, k.scalar_inline));
  return pass ? 0 : 1;
}

inline double LibmExp(double x) { return std::exp(x); }

// exp's inputs through the C library's std::exp in the scalar-inline loop. It need not give
// math::exp's bits: math/exp.hpp's target is below 1 ULP of the exact result, and the C library's
// is taken to be as good, so the two may differ by up to 2 ULP, the bound checked. The outputs are
// positive and finite on [-5, 5], so the ULP distance is the distance of their bit patterns.
std::size_t AddLibm(const Kernel& k, std::size_t n, std::vector<aadp::bench::Workload>& timed,
                    std::string& body) {
  constexpr std::uint64_t kBoundUlps = 2;
  const auto in = std::make_shared<std::vector<double>>(MathInputs(k, n));
  const auto out = std::make_shared<std::vector<double>>(n);
  ScalarInline<LibmExp>(*in, *out);
  std::uint64_t largest = 0;
  std::size_t differ = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const auto a = std::bit_cast<std::uint64_t>((*out)[i]);
    const auto b = std::bit_cast<std::uint64_t>(k.scalar((*in)[i]));
    const std::uint64_t ulps = a > b ? a - b : b - a;
    largest = std::max(largest, ulps);
    differ += ulps == 0 ? 0 : 1;
  }
  const bool pass = largest <= kBoundUlps && (*out)[0] > 0.0;
  AddCheck(body, std::string(k.name) + "-libm-ulps", pass,
           "largest difference " + std::to_string(largest) + " ULP, bound " +
               std::to_string(kBoundUlps) + ", " + std::to_string(differ) + " of " +
               std::to_string(n) + " values differ");
  timed.push_back(
      ArrayWorkload("simd-call." + std::string(k.name) + "-libm", in, out, ScalarInline<LibmExp>));
  return pass ? 0 : 1;
}

// Another author's price-only loop for the 252-fixing Asian, as BENCHMARKS.md (MC-1's note) and
// docs/NOTES.md ("Profile on the Linux host") describe it, rebuilt from that description: not that
// author's code, and over this project's draws (Philox4x32-10 and math::inverse_normal), not
// std::mt19937_64 and std::normal_distribution. The normals are drawn before the timed calls; a
// step is one std::exp of the drift plus volatility times z, one multiply and one add; the payoff
// comes at the end. mc-asian252's contract and market: S0 = K = 100, vol 20%, r 3%, q 0, T = 1.
constexpr std::uint32_t kAsianSteps = 252;
constexpr std::size_t kReferencePaths = 16384;
constexpr std::uint64_t kReferenceSeed = 20261128;
// mc-asian252's price, 300,000 paths, linux-zen1 at 8bb2116:
// results/linux-zen1/mc-asian252-20261117T075630Z.txt.
constexpr double kBenchPrice = 5.269572148239754;
constexpr double kBenchSe = 0.013805443923656409;
constexpr double kAsianRate = 0.03;

struct AsianSums {
  double sum = 0.0;
  double sum_sq = 0.0;
};

AsianSums ReferenceLoop(const std::vector<double>& z, std::size_t paths) {
  constexpr double kSpot = 100.0;
  constexpr double kStrike = 100.0;
  constexpr double kSigma = 0.2;
  const double dt = 1.0 / kAsianSteps;
  const double drift = (kAsianRate - (0.5 * kSigma * kSigma)) * dt;
  const double vol = kSigma * std::sqrt(dt);
  AsianSums sums;
  for (std::size_t p = 0; p < paths; ++p) {
    const double* zp = z.data() + (p * kAsianSteps);
    double price = kSpot;
    double running = 0.0;
    for (std::uint32_t s = 0; s < kAsianSteps; ++s) {
      price = price * std::exp(drift + (vol * zp[s]));
      running = running + price;
    }
    const double payoff = std::max((running / kAsianSteps) - kStrike, 0.0);
    sums.sum += payoff;
    sums.sum_sq += payoff * payoff;
  }
  return sums;
}

// Checked: the price within 4 combined standard errors of the bench's. Returns 1 if it is not.
std::size_t AddReferenceLoop(std::uint64_t scale, std::vector<aadp::bench::Workload>& timed,
                             std::string& body) {
  constexpr double kBound = 4.0;
  const std::size_t paths = std::max<std::size_t>(kReferencePaths / scale, 16);
  const auto z = std::make_shared<std::vector<double>>(paths * kAsianSteps);
  for (std::size_t p = 0; p < paths; ++p) {
    for (std::uint32_t s = 0; s < kAsianSteps; ++s) {
      (*z)[(p * kAsianSteps) + s] =
          aadp::math::inverse_normal(aadp::PathUniform(kReferenceSeed, p, s));
    }
  }
  const AsianSums sums = ReferenceLoop(*z, paths);
  const auto count = static_cast<double>(paths);
  const double discount = std::exp(-kAsianRate);
  const double mean = sums.sum / count;
  const double variance = (sums.sum_sq - (count * mean * mean)) / (count - 1.0);
  const double price = discount * mean;
  const double se = discount * std::sqrt(variance / count);
  const bool pass = std::abs(price - kBenchPrice) <= kBound * std::hypot(se, kBenchSe);
  AddCheck(body, "reference-loop-price", pass,
           "price " + std::to_string(price) + " (SE " + std::to_string(se) + ") on " +
               std::to_string(paths) + " paths against the bench's " + std::to_string(kBenchPrice) +
               " (SE " + std::to_string(kBenchSe) + "), bound 4 combined SE");
  body += "reference-loop paths per call: " + std::to_string(paths) + ", steps " +
          std::to_string(kAsianSteps) + "\n";
  timed.push_back({.name = "simd-call.reference-loop",
                   .run =
                       [z, paths](std::uint64_t units) {
                         for (std::uint64_t u = 0; u < units; ++u) {
                           AsianSums s = ReferenceLoop(*z, paths);
                           benchmark::DoNotOptimize(s);
                         }
                       },
                   .units = 1});
  return pass ? 0 : 1;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) try {
  Options options;
  if (!Parse(argc, argv, options)) {
    std::cerr << "aadp_simd_call_diagnosis: bad option, or --reportable: this program's runs are "
                 "iteration only\n";
    return aadp::bench::kExitUsage;
  }
  const std::size_t n = kValues / options.scale;
  static const std::array<Kernel, 4> kKernels = {{
      {.name = "exp",
       .scalar = ScalarExp,
       .direct = Direct<InlineExp>,
       .scalar_inline = ScalarInline<InlineExp>,
       .lo = -5.0,
       .hi = 5.0},
      {.name = "log",
       .scalar = ScalarLog,
       .direct = Direct<InlineLog>,
       .scalar_inline = ScalarInline<InlineLog>,
       .lo = 0.0,
       .hi = 4.0},
      {.name = "inverse-normal",
       .scalar = ScalarInverseNormal,
       .direct = Direct<InlineInverseNormal>,
       .scalar_inline = ScalarInline<InlineInverseNormal>,
       .lo = 0.0,
       .hi = 1.0},
      {.name = "normal-cdf",
       .scalar = ScalarNormalCdf,
       .direct = Direct<InlineNormalCdf>,
       .scalar_inline = ScalarInline<InlineNormalCdf>,
       .lo = -6.0,
       .hi = 6.0},
  }};

  aadp::bench::RunExtras extras;
  extras.claim = "none";
  std::string body =
      "iteration only, not a result: each scalar math kernel of aadp_bench_simd's simd-math "
      "workload over the bench's own inputs, in three forms: indirect (the bench's loop, a "
      "wrapper by pointer once per value), direct (an array loop calling the kernel, compiler "
      "free), scalar-inline (the same loop, vectorising, interleaving and unrolling off); and "
      "inverse-normal-scalar-inline-sorted, exp-libm and reference-loop\n"
      "values per call: " +
      std::to_string(n) + "\n";
  std::size_t failed = 0;
  std::vector<aadp::bench::Workload> timed;
  for (const Kernel& k : kKernels) failed += AddKernel(k, n, timed, body);
  failed += AddSorted(kKernels[2], n, timed, body);
  const std::size_t reference_failed =
      AddLibm(kKernels[0], n, timed, body) + AddReferenceLoop(options.scale, timed, body);
  extras.sections.push_back({.name = "simd_call_diagnosis", .body = body});
  const auto add = [&extras](std::string key, std::string value) {
    extras.header.push_back({.key = std::move(key), .value = std::move(value)});
  };
  add("bench_scale", options.scale == 1 ? "1 (2^20 values a call)"
                                        : "1/" + std::to_string(options.scale) +
                                              " of 2^20 values a call: iteration only");
  add("bench_threads", "1");
  add("bench_instruction_set",
      aadp::simd::TargetName() +
          " (AADP_SIMD_TARGET=" + std::string(aadp::build_info::simd_target) +
          ", Highway static dispatch); every form here is scalar code but direct, which the "
          "compiler may vectorise");
  add("call_diagnosis_check", failed == 0 ? "pass" : "FAILED: " + std::to_string(failed));
  add("reference_forms_check",
      reference_failed == 0 ? "pass" : "FAILED: " + std::to_string(reference_failed));

  std::vector<std::string> storage = options.rest;
  std::vector<char*> rest;
  rest.reserve(storage.size());
  for (std::string& arg : storage) rest.push_back(arg.data());
  const int status = aadp::bench::harness_main(static_cast<int>(rest.size()), rest.data(),
                                               std::move(timed), extras);
  if (status == aadp::bench::kExitOk && options.require_valid && failed != 0) {
    std::cerr << "aadp_simd_call_diagnosis: a form's output is not the indirect form's\n";
    return kExitInvalid;
  }
  if (status == aadp::bench::kExitOk && options.require_valid && reference_failed != 0) {
    std::cerr << "aadp_simd_call_diagnosis: the libm or the reference-loop form failed its check\n";
    return kExitInvalid;
  }
  return status;
} catch (const std::exception& error) {
  std::fprintf(stderr, "aadp_simd_call_diagnosis: %s\n", error.what());
  return aadp::bench::kExitFailure;
}
