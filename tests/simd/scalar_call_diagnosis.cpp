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
//
//   aadp_simd_call_diagnosis [--aadp-scale=<d>] [--aadp-require-valid] [harness flags]
//
// --aadp-scale=<d> runs 1 / d of the 2^20 values a call. --reportable is refused.
#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <bit>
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
      "free), scalar-inline (the same loop, vectorising, interleaving and unrolling off)\n"
      "values per call: " +
      std::to_string(n) + "\n";
  std::size_t failed = 0;
  std::vector<aadp::bench::Workload> timed;
  for (const Kernel& k : kKernels) failed += AddKernel(k, n, timed, body);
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
  return status;
} catch (const std::exception& error) {
  std::fprintf(stderr, "aadp_simd_call_diagnosis: %s\n", error.what());
  return aadp::bench::kExitFailure;
}
