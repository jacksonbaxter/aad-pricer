// The SIMD primal benchmark (BENCHMARKS.md SIMD-1, SIMD-2, MC-4, RNG-4): the scalar pricer against
// the same pricing on Highway lanes, at every width the build has, one Google Benchmark per
// workload and variant, through the harness (harness.hpp).
//
//   aadp_bench_simd [--aadp-workload=<id>[,<id>...]] [--aadp-scale=<d>] [--aadp-require-valid]
//                   [harness and --benchmark_ flags]
//
// Workloads. The pricing ones run pricer::Price (variant scalar) and simd::PriceLanes at 1, 2, 4
// and 8 lanes up to the build's widest (variants lanes-1 ... lanes-N), one thread, the same seed
// and paths. The math one runs each lane kernel over an array (src/simd/simd_pricer.hpp) against
// the scalar kernel over the same array, in three forms (header key simd_scalar_forms): novec,
// an array loop calling the kernel directly with vectorising, interleaving and unrolling off;
// plain, the same loop with no pragma, as the compiler makes it; indirect, the kernel called
// through a function pointer once a value. No verdict rests on indirect. The Philox generator's
// scalar side has the novec and plain forms too, the plain one being PhiloxScalar itself.
//
// Checked before timing, and recorded: every SIMD estimate (mean, SE, batch means) is Price()'s,
// bit for bit, and the output arrays of every lane kernel and of both array loops are the scalar
// kernel's. The instruction set and lane count are in the header (bench_instruction_set,
// simd_lane_ceiling), so every speedup taken from the file has its ceiling beside it.
//
// --aadp-scale=<d> runs 1 / d of each workload's size: an iteration run, marked as such, and never
// --reportable. --aadp-require-valid exits 9 after writing the file if a check failed.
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
#include <optional>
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
#include "pricer/contract.hpp"
#include "pricer/normal_cdf.hpp"
#include "pricer/pricer.hpp"
#include "pricer/runner.hpp"
#include "rng/philox.hpp"
#include "rng/xoshiro256pp.hpp"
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

// Clang's statement attribute that inlines the calls of the statement it marks. PhiloxNovec's
// call of the generator carries it: left alone, Clang inlines the generator into PhiloxScalar's
// loop and not into PhiloxNovec's, and the two loops must differ in vectorising alone. GCC has
// no such attribute; there the statement is as written.
#ifdef __clang__
#define AADP_INLINE_CALLS [[clang::always_inline]]
#else
#define AADP_INLINE_CALLS
#endif

namespace {

using aadp::pricer::Contract;
using aadp::pricer::Market;

constexpr int kExitInvalid = 9;
// A development seed: never 1729 or 271828, which the oracle plan reserves.
constexpr std::uint64_t kSeed = 20261119;
constexpr std::uint32_t kBatches = 50;
constexpr std::size_t kMathValues = 1U << 20;

enum class Kind : std::uint8_t { kPricing, kMath };

struct Workload {
  std::string_view id;
  std::string_view targets;
  std::string_view description;
  Kind kind = Kind::kPricing;
  Contract contract;
  Market<double> market{};
  std::uint64_t paths = 0;
};

Contract European() {
  Contract c;
  c.product = aadp::pricer::Product::kEuropean;
  c.strike = 100.0;
  c.steps = 1;
  return c;
}

Contract Asian252() {
  Contract c;
  c.product = aadp::pricer::Product::kAsianArithmetic;
  c.strike = 100.0;
  c.steps = 252;
  return c;
}

// The AAD-1 contract under one-step survival.
Contract OneStepBarrier() {
  Contract c;
  c.product = aadp::pricer::Product::kBarrier;
  c.strike = 120.0;
  c.steps = 156;
  c.barrier = {.direction = aadp::pricer::Direction::kUp,
               .knock = aadp::pricer::Knock::kOut,
               .monitoring = aadp::pricer::Monitoring::kDiscrete,
               .treatment = aadp::pricer::Treatment::kOneStep,
               .level = 150.0,
               .smoothing_width = 0.0};
  return c;
}

const std::vector<Workload>& Workloads() {
  static const std::vector<Workload> workloads = {
      {.id = "simd-european",
       .targets = "MC-4, SIMD-1, SIMD-2",
       .description = "European call, K = S0 = 100, vol 20%, r 3%, T = 1, one exact GBM step, "
                      "1,000,000 paths; MC-4's step count and transform are not stated",
       .contract = European(),
       .market = {.spot = 100.0, .sigma = 0.2, .r = 0.03, .q = 0.0, .maturity = 1.0},
       .paths = 1'000'000},
      {.id = "simd-asian252",
       .targets = "MC-1, SIMD-1, SIMD-2",
       .description = "MC-1's arithmetic Asian: 252 fixings, K = 100, vol 20%, r 3%, T = 1, "
                      "300,000 paths, draws inline",
       .contract = Asian252(),
       .market = {.spot = 100.0, .sigma = 0.2, .r = 0.03, .q = 0.0, .maturity = 1.0},
       .paths = 300'000},
      {.id = "simd-barrier-onestep",
       .targets = "SIMD-1, SIMD-2",
       .description = "AAD-1's up-and-out call (K 120, H 150, 156 dates, vol 20%, r 3%, T 3) "
                      "under one-step survival, 500,000 paths",
       .contract = OneStepBarrier(),
       .market = {.spot = 100.0, .sigma = 0.2, .r = 0.03, .q = 0.0, .maturity = 3.0},
       .paths = 500'000},
      {.id = "simd-math",
       .targets = "RNG-1, RNG-2, RNG-4, SIMD-1, SIMD-2",
       .description = "each math kernel over 2^20 doubles: exp on [-5, 5], log on (0, 4], "
                      "inverse normal on Philox-grid uniforms, normal CDF on [-6, 6]; and the "
                      "pricer's Philox4x32-10 generator alone, its raw words, 2^18 blocks of 16 "
                      "bytes (2^20 32-bit words), and xoshiro256++ over as many bytes",
       .kind = Kind::kMath,
       .contract = {},
       .market = {},
       .paths = 0},
  };
  return workloads;
}

struct Options {
  std::vector<std::string> workloads;
  std::uint64_t scale = 1;
  bool require_valid = false;
  bool reportable = false;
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

bool KnownWorkload(std::string_view id) {
  return std::ranges::any_of(Workloads(), [id](const Workload& w) { return w.id == id; });
}

std::optional<Options> Parse(int argc, const char* const* argv) {
  Options options;
  options.rest.emplace_back(argc > 0 ? argv[0] : "aadp_bench_simd");
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    bool ok = true;
    if (arg.starts_with("--aadp-workload=")) {
      std::string_view list = arg.substr(16);
      while (!list.empty()) {
        const auto comma = list.find(',');
        options.workloads.emplace_back(list.substr(0, comma));
        ok = ok && KnownWorkload(options.workloads.back());
        list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
      }
    } else if (arg.starts_with("--aadp-scale=")) {
      ok = ParseUnsigned(arg.substr(13), options.scale) && options.scale >= 1;
    } else if (arg == "--aadp-require-valid") {
      options.require_valid = true;
    } else if (arg.starts_with("--aadp-")) {
      ok = false;
    } else {
      options.reportable = options.reportable || arg == "--reportable";
      options.rest.emplace_back(arg);
    }
    if (!ok) {
      std::cerr << "aadp_bench_simd: bad option " << arg << "\n";
      return std::nullopt;
    }
  }
  return options;
}

bool SameBits(double a, double b) {
  return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

bool SameEstimate(const aadp::pricer::Estimate& a, const aadp::pricer::Estimate& b) {
  return SameBits(a.mean, b.mean) && SameBits(a.standard_error, b.standard_error) &&
         std::ranges::equal(a.batch_means, b.batch_means, SameBits);
}

struct Prepared {
  aadp::bench::RunExtras extras;
  std::vector<aadp::bench::Workload> timed;
  std::vector<std::string> ids;
  std::size_t failed = 0;
  std::string first_failure;
};

void Record(Prepared& out, std::string& body, std::string_view workload, const std::string& check,
            bool passed, const std::string& detail) {
  std::cerr << "aadp_bench_simd: " << workload << ": check " << check << " "
            << (passed ? "pass" : "FAILED") << (detail.empty() ? "" : ": " + detail) << "\n";
  body += "check " + check + ": " + (passed ? "pass" : "FAILED") +
          (detail.empty() ? "" : ", " + detail) + "\n";
  if (!passed && out.failed++ == 0) out.first_failure = std::string(workload) + " " + check;
}

std::optional<int> PreparePricing(const Options& options, const Workload& w, Prepared& out) {
  const std::uint64_t paths = w.paths / options.scale;
  if (paths == 0 || paths % kBatches != 0) {
    std::cerr << "aadp_bench_simd: " << w.id << ": 1/" << options.scale
              << " of its paths is not a whole number per batch\n";
    return aadp::bench::kExitUsage;
  }
  const aadp::pricer::RunConfig config{
      .seed = kSeed, .paths = paths, .batches = kBatches, .threads = 1};
  std::string body = std::string(w.description) + "\ntargets: " + std::string(w.targets) +
                     "\npaths: " + std::to_string(paths) + " in " + std::to_string(kBatches) +
                     " batches, one thread, seed " + std::to_string(kSeed) + "\n";
  const auto scalar = aadp::pricer::Price(w.contract, w.market, config);
  if (!scalar) {
    std::cerr << "aadp_bench_simd: " << w.id << ": Price refused the workload\n";
    return aadp::bench::kExitFailure;
  }
  std::array<char, 64> value{};
  std::snprintf(value.data(), value.size(), "%.17g (SE %.3g)", scalar->mean,
                scalar->standard_error);
  body += "scalar price: ";
  body += value.data();
  body += '\n';
  const std::string name(w.id);
  out.timed.push_back({.name = name + ".scalar",
                       .run =
                           [&w, config](std::uint64_t units) {
                             for (std::uint64_t u = 0; u < units; ++u) {
                               const auto r = aadp::pricer::Price(w.contract, w.market, config);
                               double mean = r->mean;
                               benchmark::DoNotOptimize(mean);
                             }
                           },
                       .units = 1});
  for (const std::size_t lanes : aadp::simd::LaneWidths()) {
    const auto simd = aadp::simd::PriceLanes(w.contract, w.market, config, lanes);
    const std::string variant = "lanes-" + std::to_string(lanes);
    Record(out, body, w.id, variant + "-bits", simd.has_value() && SameEstimate(*simd, *scalar),
           simd ? "mean, SE and " + std::to_string(simd->batch_means.size()) + " batch means"
                : "PriceLanes refused");
    std::string timed_name = name;
    timed_name += '.';
    timed_name += variant;
    out.timed.push_back({.name = timed_name,
                         .run =
                             [&w, config, lanes](std::uint64_t units) {
                               for (std::uint64_t u = 0; u < units; ++u) {
                                 const auto r =
                                     aadp::simd::PriceLanes(w.contract, w.market, config, lanes);
                                 double mean = r->mean;
                                 benchmark::DoNotOptimize(mean);
                               }
                             },
                         .units = 1});
  }
  out.extras.sections.push_back({.name = "simd_" + name, .body = body});
  return std::nullopt;
}

using ArrayFn = bool (*)(std::span<const double>, std::span<double>, std::size_t);
using LoopFn = void (*)(std::span<const double>, std::span<double>);

struct MathKernel {
  const char* name;
  double (*scalar)(double);
  ArrayFn lanes;
  LoopFn novec;
  LoopFn plain;
  double lo;
  double hi;
};

double ScalarExp(double x) { return aadp::math::exp(x); }
double ScalarLog(double x) { return aadp::math::log(x); }
double ScalarInverseNormal(double p) { return aadp::math::inverse_normal(p); }
double ScalarNormalCdf(double x) { return aadp::pricer::NormalCdf(x); }

// The kernels themselves, inline, for the two array loops to call directly.
inline double InlineExp(double x) { return aadp::math::exp(x); }
inline double InlineLog(double x) { return aadp::math::log(x); }
inline double InlineInverseNormal(double p) { return aadp::math::inverse_normal(p); }
inline double InlineNormalCdf(double x) { return aadp::pricer::NormalCdf(x); }

// The scalar kernel over the array one value at a time: no vectorising, interleaving or
// unrolling. Out of line, so the compiler's record names it and a call times the loop alone.
template <double (*F)(double)>
[[gnu::noinline]] void Novec(std::span<const double> in, std::span<double> out) {
  const std::size_t n = in.size();  // GCC ignores loop pragmas when the bound is a call
  AADP_ONE_VALUE_AT_A_TIME
  for (std::size_t i = 0; i < n; ++i) out[i] = F(in[i]);
}

// The same loop as the compiler makes it, vectorised or not.
template <double (*F)(double)>
[[gnu::noinline]] void Plain(std::span<const double> in, std::span<double> out) {
  for (std::size_t i = 0; i < in.size(); ++i) out[i] = F(in[i]);
}

// What the three scalar forms of each math kernel are, for the header and the section.
std::string_view ScalarFormsText() {
  return "novec: the scalar kernel called directly in an array loop with vectorising, "
         "interleaving and unrolling off by loop pragmas; plain: the same loop with no pragma, "
         "as the compiler makes it, vectorised or not; indirect: the scalar kernel called "
         "through a function pointer, one call a value, and no verdict rests on it. Philox has "
         "novec and plain, one block at a time and as the compiler makes the loop. Whether a "
         "loop was vectorised, and whether its kernel was inlined, is the compiler's record of "
         "the build, not this file's";
}

// Inputs spread evenly over [lo, hi] in a scrambled order, so neighbouring lanes take different
// regions of a select-form kernel. For the inverse normal, Philox-grid uniforms as the pricer
// draws them.
std::vector<double> MathInputs(const MathKernel& k, std::size_t n) {
  std::vector<double> x(n);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i * 2654435761U) % n;
    const double t = (static_cast<double>(j) + 0.5) / static_cast<double>(n);
    x[i] = k.lo + (k.hi - k.lo) * t;
  }
  return x;
}

// 1 and the ceiling, once each.
std::vector<std::size_t> MathWidths() {
  std::vector<std::size_t> widths{1};
  if (aadp::simd::MaxLanes() != 1) widths.push_back(aadp::simd::MaxLanes());
  return widths;
}

// Philox4x32-10 blocks first, first + 1, ... into out, four words each, as rng/philox.hpp gives
// them: the scalar generator the lane form is checked against.
void PhiloxScalar(std::uint64_t seed, std::uint64_t first, std::span<std::uint32_t> out) {
  const aadp::Philox4x32Key key = {static_cast<std::uint32_t>(seed),
                                   static_cast<std::uint32_t>(seed >> 32)};
  for (std::size_t b = 0; b < out.size() / 4; ++b) {
    const std::uint64_t c = first + b;
    const aadp::Philox4x32Output words = aadp::Philox4x32_10(
        {static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(c >> 32), 0U, 0U}, key);
    std::ranges::copy(words, out.begin() + static_cast<std::ptrdiff_t>(4 * b));
  }
}

// The same blocks one at a time: PhiloxScalar's loop with vectorising, interleaving and
// unrolling switched off, so that `philox-novec` is the scalar generator whatever the compiler
// does with `philox-plain` (which times PhiloxScalar itself). Not inlined, like Novec<F>.
[[gnu::noinline]] void PhiloxNovec(std::uint64_t seed, std::uint64_t first,
                                   std::span<std::uint32_t> out) {
  const aadp::Philox4x32Key key = {static_cast<std::uint32_t>(seed),
                                   static_cast<std::uint32_t>(seed >> 32)};
  const std::size_t blocks = out.size() / 4;  // GCC ignores loop pragmas when the bound is a call
  AADP_ONE_VALUE_AT_A_TIME
  for (std::size_t b = 0; b < blocks; ++b) {
    const std::uint64_t c = first + b;
    aadp::Philox4x32Output words{};
    AADP_INLINE_CALLS words = aadp::Philox4x32_10(
        {static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(c >> 32), 0U, 0U}, key);
    std::ranges::copy(words, out.begin() + static_cast<std::ptrdiff_t>(4 * b));
  }
}

// RNG-1: the generator alone over the same number of 32-bit words as the math kernels have
// values: the scalar generator one block at a time (novec) and as the compiler makes its loop
// (plain), and on lanes at 1 and the ceiling; the novec and lane words checked against plain's.
void AddPhilox(const Workload& w, std::size_t n, Prepared& out, std::string& body) {
  const std::size_t blocks = n / 4;
  const std::size_t words = 4 * blocks;
  body += "philox: " + std::to_string(blocks) + " Philox4x32-10 blocks a call, counters 0 to " +
          std::to_string(blocks) + " - 1, key the seed, " + std::to_string(16 * blocks) +
          " bytes a call; time per byte is the time over " + std::to_string(16 * blocks) + "\n";
  const auto out_scalar = std::make_shared<std::vector<std::uint32_t>>(words);
  PhiloxScalar(kSeed, 0, *out_scalar);
  const std::string name = std::string(w.id) + ".philox";
  const auto out_novec = std::make_shared<std::vector<std::uint32_t>>(words);
  PhiloxNovec(kSeed, 0, *out_novec);
  Record(out, body, w.id, "philox-novec-bits", *out_novec == *out_scalar,
         std::to_string(words) + " words, the novec loop against the scalar generator");
  out.timed.push_back({.name = name + "-novec",
                       .run =
                           [out_novec](std::uint64_t units) {
                             for (std::uint64_t u = 0; u < units; ++u) {
                               PhiloxNovec(kSeed, 0, *out_novec);
                               benchmark::DoNotOptimize(out_novec->data());
                               benchmark::ClobberMemory();
                             }
                           },
                       .units = 1});
  out.timed.push_back({.name = name + "-plain",
                       .run =
                           [out_scalar](std::uint64_t units) {
                             for (std::uint64_t u = 0; u < units; ++u) {
                               PhiloxScalar(kSeed, 0, *out_scalar);
                               benchmark::DoNotOptimize(out_scalar->data());
                               benchmark::ClobberMemory();
                             }
                           },
                       .units = 1});
  for (const std::size_t lanes : MathWidths()) {
    const auto out_lanes = std::make_shared<std::vector<std::uint32_t>>(words);
    const std::string suffix = "-lanes-" + std::to_string(lanes);
    Record(out, body, w.id, "philox" + suffix + "-bits",
           aadp::simd::PhiloxArray(kSeed, 0, *out_lanes, lanes) && *out_lanes == *out_scalar,
           std::to_string(words) + " words, " + std::to_string(lanes) +
               " lanes against the scalar generator");
    out.timed.push_back({.name = name + suffix,
                         .run =
                             [out_lanes, lanes](std::uint64_t units) {
                               for (std::uint64_t u = 0; u < units; ++u) {
                                 aadp::simd::PhiloxArray(kSeed, 0, *out_lanes, lanes);
                                 benchmark::DoNotOptimize(out_lanes->data());
                                 benchmark::ClobberMemory();
                               }
                             },
                         .units = 1});
  }
}

// RNG-2: xoshiro256++ (rng/xoshiro256pp.hpp), the evaluated CPU-only option, over as many bytes
// as the Philox kernel, scalar only: its state is sequential, so it has no lane form here. Each
// call starts again from the same state, the generator's known-answer state, whose first outputs
// are checked against the published ones before timing; any state but zero runs the same code.
constexpr aadp::Xoshiro256PlusPlus::State kXoshiroState = {1, 2, 3, 4};
constexpr std::array<std::uint64_t, 4> kXoshiroFirst = {41943041ULL, 58720359ULL,
                                                        3588806011781223ULL, 3591011842654386ULL};

void XoshiroFill(std::span<std::uint64_t> out) {
  aadp::Xoshiro256PlusPlus generator(kXoshiroState);
  for (std::uint64_t& word : out) word = generator.Next();
}

void AddXoshiro(const Workload& w, std::size_t n, Prepared& out, std::string& body) {
  const std::size_t words = n / 2;
  body += "xoshiro256pp: " + std::to_string(words) +
          " outputs of 64 bits a call from the state (1, 2, 3, 4), " + std::to_string(8 * words) +
          " bytes a call; time per 64 bits is the time over " + std::to_string(words) + "\n";
  const auto values = std::make_shared<std::vector<std::uint64_t>>(words);
  XoshiroFill(*values);
  const std::size_t compared = std::min(words, kXoshiroFirst.size());
  Record(out, body, w.id, "xoshiro256pp-kat",
         std::ranges::equal(std::span(*values).first(compared),
                            std::span(kXoshiroFirst).first(compared)),
         "the first " + std::to_string(compared) + " outputs against the published ones");
  out.timed.push_back({.name = std::string(w.id) + ".xoshiro256pp-scalar",
                       .run =
                           [values](std::uint64_t units) {
                             for (std::uint64_t u = 0; u < units; ++u) {
                               XoshiroFill(*values);
                               benchmark::DoNotOptimize(values->data());
                               benchmark::ClobberMemory();
                             }
                           },
                       .units = 1});
}

std::optional<int> PrepareMath(const Options& options, const Workload& w, Prepared& out) {
  const std::size_t n = kMathValues / options.scale;
  if (n == 0) return aadp::bench::kExitUsage;
  static const std::array<MathKernel, 4> kKernels = {{
      {.name = "exp",
       .scalar = ScalarExp,
       .lanes = aadp::simd::ExpArray,
       .novec = Novec<InlineExp>,
       .plain = Plain<InlineExp>,
       .lo = -5.0,
       .hi = 5.0},
      {.name = "log",
       .scalar = ScalarLog,
       .lanes = aadp::simd::LogArray,
       .novec = Novec<InlineLog>,
       .plain = Plain<InlineLog>,
       .lo = 0.0,
       .hi = 4.0},
      {.name = "inverse-normal",
       .scalar = ScalarInverseNormal,
       .lanes = aadp::simd::InverseNormalArray,
       .novec = Novec<InlineInverseNormal>,
       .plain = Plain<InlineInverseNormal>,
       .lo = 0.0,
       .hi = 1.0},
      {.name = "normal-cdf",
       .scalar = ScalarNormalCdf,
       .lanes = aadp::simd::NormalCdfArray,
       .novec = Novec<InlineNormalCdf>,
       .plain = Plain<InlineNormalCdf>,
       .lo = -6.0,
       .hi = 6.0},
  }};
  std::string body = std::string(w.description) + "\ntargets: " + std::string(w.targets) +
                     "\nvalues per call: " + std::to_string(n) + "; time per call, so ns per " +
                     "value is the time over " + std::to_string(n) + "\n" +
                     std::string(ScalarFormsText()) + "\n";
  for (const MathKernel& k : kKernels) {
    const auto in = std::make_shared<std::vector<double>>(MathInputs(k, n));
    const auto out_scalar = std::make_shared<std::vector<double>>(n);
    for (std::size_t i = 0; i < n; ++i) (*out_scalar)[i] = k.scalar((*in)[i]);
    const std::string name = std::string(w.id) + "." + k.name;
    const std::array<std::pair<const char*, LoopFn>, 2> loops = {
        {{"novec", k.novec}, {"plain", k.plain}}};
    for (const auto& [form, loop] : loops) {
      const auto out_loop = std::make_shared<std::vector<double>>(n);
      loop(*in, *out_loop);
      std::string check = std::string(k.name);
      check += '-';
      check += form;
      check += "-bits";
      Record(out, body, w.id, check, std::ranges::equal(*out_scalar, *out_loop, SameBits),
             std::to_string(n) + " values, the " + form + " loop against the scalar kernel");
      out.timed.push_back({.name = name + "-" + form,
                           .run =
                               [in, out_loop, loop](std::uint64_t units) {
                                 for (std::uint64_t u = 0; u < units; ++u) {
                                   loop(*in, *out_loop);
                                   benchmark::DoNotOptimize(out_loop->data());
                                   benchmark::ClobberMemory();
                                 }
                               },
                           .units = 1});
    }
    out.timed.push_back({.name = name + "-indirect",
                         .run =
                             [in, out_scalar, f = k.scalar](std::uint64_t units) {
                               for (std::uint64_t u = 0; u < units; ++u) {
                                 for (std::size_t i = 0; i < in->size(); ++i) {
                                   (*out_scalar)[i] = f((*in)[i]);
                                 }
                                 benchmark::DoNotOptimize(out_scalar->data());
                                 benchmark::ClobberMemory();
                               }
                             },
                         .units = 1});
    // The same lane code at one lane and at the ceiling, so the ratio of the two is the lanes'
    // own speedup and the ratio to the scalar kernel also carries the code difference.
    for (const std::size_t lanes : MathWidths()) {
      const auto out_lanes = std::make_shared<std::vector<double>>(n);
      const std::string suffix = "-lanes-" + std::to_string(lanes);
      std::string check = std::string(k.name);
      check += suffix;
      check += "-bits";
      std::string detail = std::to_string(n);
      detail += " values, ";
      detail += std::to_string(lanes);
      detail += " lanes against the scalar kernel";
      Record(
          out, body, w.id, check,
          k.lanes(*in, *out_lanes, lanes) && std::ranges::equal(*out_scalar, *out_lanes, SameBits),
          detail);
      out.timed.push_back({.name = name + suffix,
                           .run =
                               [in, out_lanes, f = k.lanes, lanes](std::uint64_t units) {
                                 for (std::uint64_t u = 0; u < units; ++u) {
                                   f(*in, *out_lanes, lanes);
                                   benchmark::DoNotOptimize(out_lanes->data());
                                   benchmark::ClobberMemory();
                                 }
                               },
                           .units = 1});
    }
  }
  AddPhilox(w, n, out, body);
  AddXoshiro(w, n, out, body);
  out.extras.sections.push_back({.name = "simd_" + std::string(w.id), .body = body});
  return std::nullopt;
}

std::string ScaleText(std::uint64_t scale) {
  if (scale == 1) return "1 (the workloads' full sizes)";
  return "1/" + std::to_string(scale) + " of the workloads' sizes: iteration only, not a result";
}

std::string LaneCeiling() {
  const std::string lanes = std::to_string(aadp::simd::MaxLanes());
  return lanes + " double lanes on " + aadp::simd::TargetName() +
         ": no SIMD speedup over one lane can exceed " + lanes +
         ". NEON is 2 wide, SSE2 2, AVX2 4, AVX-512 8; Zen 1 runs each 256-bit AVX2 operation as "
         "two 128-bit halves, so about 2 lanes' throughput there";
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) try {
  const auto parsed = Parse(argc, argv);
  if (!parsed) return aadp::bench::kExitUsage;
  const Options& options = *parsed;
  if (options.reportable && options.scale != 1) {
    std::cerr << "aadp_bench_simd: a reduced size is never reportable\n";
    return aadp::bench::kExitUsage;
  }

  Prepared prepared;
  prepared.extras.claim = "result";
  for (const Workload& w : Workloads()) {
    if (!options.workloads.empty() &&
        std::ranges::find(options.workloads, w.id) == options.workloads.end()) {
      continue;
    }
    const auto status = w.kind == Kind::kMath ? PrepareMath(options, w, prepared)
                                              : PreparePricing(options, w, prepared);
    if (status) return *status;
    prepared.ids.emplace_back(w.id);
  }

  std::string id_list;
  for (const std::string& id : prepared.ids) id_list += (id_list.empty() ? "" : ",") + id;
  auto& extras = prepared.extras;
  const auto add = [&extras](std::string key, std::string value) {
    extras.header.push_back({.key = std::move(key), .value = std::move(value)});
  };
  std::string widths;
  for (const std::size_t lanes : aadp::simd::LaneWidths()) {
    widths += (widths.empty() ? "" : ",") + std::to_string(lanes);
  }
  add("bench_workloads", id_list);
  add("bench_scale", ScaleText(options.scale));
  add("bench_seed", std::to_string(kSeed));
  add("bench_mc_batches", std::to_string(kBatches));
  add("bench_threads", "1 for every variant");
  add("bench_instruction_set",
      aadp::simd::TargetName() +
          " (AADP_SIMD_TARGET=" + std::string(aadp::build_info::simd_target) +
          ", Highway static dispatch); the pricing workloads' scalar variant is the scalar "
          "pricer, and the math kernels' scalar forms (simd_scalar_forms) are the scalar kernels, "
          "of the same binary");
  add("simd_scalar_forms", std::string(ScalarFormsText()));
  add("simd_lane_widths_timed", widths);
  add("simd_lane_ceiling", LaneCeiling());
  add("simd_check", prepared.failed == 0 ? "pass"
                                         : "FAILED: " + std::to_string(prepared.failed) +
                                               " checks, first " + prepared.first_failure);

  std::vector<std::string> storage = options.rest;
  std::vector<char*> rest;
  rest.reserve(storage.size());
  for (std::string& arg : storage) rest.push_back(arg.data());
  const int status = aadp::bench::harness_main(static_cast<int>(rest.size()), rest.data(),
                                               std::move(prepared.timed), extras);
  if (status == aadp::bench::kExitOk && options.require_valid && prepared.failed != 0) {
    std::cerr << "aadp_bench_simd: check failed: " << prepared.first_failure << "\n";
    return kExitInvalid;
  }
  return status;
} catch (const std::exception& error) {
  std::fprintf(stderr, "aadp_bench_simd: %s\n", error.what());
  return aadp::bench::kExitFailure;
}
