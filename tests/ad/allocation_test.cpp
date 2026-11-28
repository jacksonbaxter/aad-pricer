// MEM-6 (EVIDENCE B5): no heap allocation after warm-up. This binary replaces the global
// allocation functions with ones that count while counting is on, warms each worker's tape up
// with one path, and then counts across many paths and block-end set-up sweeps, exactly as
// RunBatches drives them. The expectation, stated before measuring, is zero. The vector tape's
// part of this binary is tests/simd/lane_allocation_test.cpp, which reads the counters through
// allocation_counter.hpp.
//
// Not built under TSan on Linux: that runtime is linked statically and its libclang_rt.tsan_cxx.a
// defines these same replaceable functions, so the link fails with multiple definitions. It runs
// in every other preset, macOS TSan included, where the runtime is a dylib. See
// cmake/area_pricer.cmake.
#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#include "ad/allocation_counter.hpp"
#include "ad/gradient.hpp"
#include "ad/real.hpp"
#include "ad/tape.hpp"
#include "cases.hpp"
#include "pricer/draws.hpp"
#include "pricer/runner.hpp"

namespace aadp::testing::allocation {

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables): allocation_counter.hpp.
std::atomic<bool> counting{false};
std::atomic<std::uint64_t> allocations{0};
std::atomic<std::int64_t> live_bytes{0};
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace aadp::testing::allocation

namespace {

using aadp::testing::allocation::allocations;
using aadp::testing::allocation::counting;
using aadp::testing::allocation::live_bytes;

// The allocator's own size of a block, so that a free subtracts what its allocation added. Not
// a size header: a block that a library allocated with another operator new (the system C++
// library's, or a sanitizer's) can still come back through this delete.
// NOLINTNEXTLINE(misc-const-correctness): Linux's malloc_usable_size takes a pointer to non-const.
std::size_t BlockSize(void* p) {
#ifdef __APPLE__
  return malloc_size(p);
#else
  return malloc_usable_size(p);
#endif
}

void* Allocate(std::size_t size) {
  if (counting.load(std::memory_order_relaxed)) {
    allocations.fetch_add(1, std::memory_order_relaxed);
  }
  // This is the allocator being replaced.
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): see above.
  void* p = std::malloc(size == 0 ? 1 : size);
  if (p == nullptr) throw std::bad_alloc();
  live_bytes.fetch_add(static_cast<std::int64_t>(BlockSize(p)), std::memory_order_relaxed);
  return p;
}

void Free(void* p) noexcept {
  if (p == nullptr) return;
  live_bytes.fetch_sub(static_cast<std::int64_t>(BlockSize(p)), std::memory_order_relaxed);
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): as above.
  std::free(p);
}

}  // namespace

// The replaceable global allocation functions ([new.delete]); aligned forms are not used here.
// The library's declarations name their parameters with reserved identifiers, which this file
// cannot use, so the names differ.
// NOLINTBEGIN(readability-inconsistent-declaration-parameter-name): see above.
void* operator new(std::size_t size) { return Allocate(size); }
void* operator new[](std::size_t size) { return Allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
  try {
    return Allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new[](std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
  try {
    return Allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void operator delete(void* p) noexcept { Free(p); }
void operator delete[](void* p) noexcept { Free(p); }
void operator delete(void* p, std::size_t /*size*/) noexcept { Free(p); }
void operator delete[](void* p, std::size_t /*size*/) noexcept { Free(p); }
// NOLINTEND(readability-inconsistent-declaration-parameter-name)

namespace aadp::ad {
namespace {

// Development seed, never 1729 or 271828.
constexpr std::uint64_t kSeed = 20261114;
constexpr std::uint64_t kPaths = 4 * pricer::kBlockPaths;

// The counter can fail: a tape that has to grow past its warm-up is seen allocating.
TEST(TapeAllocation, TheCounterSeesATapeGrow) {
  Tape tape;
  const TapeScope scope(tape);
  const Real x = tape.Register(1.0);
  const Position mark = tape.GetPosition();
  static_cast<void>(x * 2.0);
  tape.Rewind(mark);
  allocations = 0;
  counting = true;
  Real y = x;
  for (std::size_t i = 0; i < 2 * kChunkEntries; ++i) y = y * 1.0001;
  counting = false;
  tape.Rewind(mark);
  EXPECT_GE(allocations.load(), 1U);
}

TEST(TapeAllocation, NoHeapAllocationAfterWarmUp) {
  std::uint64_t total = 0;
  for (const std::uint32_t steps : {50U, 252U}) {
    for (const testing::Case& c : testing::AllCases(steps)) {
      GradientPathFn path_fn(c.contract, testing::kMarket);
      std::vector<double> normal(steps);
      std::vector<double> crossing(steps);
      const pricer::PathUniforms u{.normal = normal, .crossing = crossing};
      std::array<double, kGradientStats> stats{};
      std::array<double, kGradientStats> sum{};
      // Warm-up: one path and one block end.
      pricer::FillPath(kSeed, 0, normal, crossing);
      path_fn(u, stats);
      path_fn.EndBlock(sum);

      allocations = 0;
      counting = true;
      for (std::uint64_t p = 1; p <= kPaths; ++p) {
        pricer::FillPath(kSeed, p, normal, crossing);
        path_fn(u, stats);
        for (std::size_t i = 0; i < kGradientStats; ++i) sum[i] += stats[i];
        if (p % pricer::kBlockPaths == 0) path_fn.EndBlock(sum);
        // One allocation already fails the test. A tape that never rewinds also makes every
        // later sweep longer, so stop at the first one rather than run on.
        if (allocations.load(std::memory_order_relaxed) != 0) break;
      }
      counting = false;
      const std::uint64_t counted = allocations.load();
      total += counted;
      ASSERT_EQ(counted, 0U) << c.name << ", " << steps << " steps: allocated after warm-up";
    }
  }
  std::printf(
      "measured: every product and treatment at 50 and 252 steps, %llu paths each after "
      "warm-up: %llu allocations\n",
      static_cast<unsigned long long>(kPaths), static_cast<unsigned long long>(total));
}

// MEM-2 measured, not computed: the heap bytes a fresh tape holds after recording a known program,
// counted by the replaced allocator in the allocator's own block sizes, against its statement and
// operand counts. The stated layout is a 1-byte count per statement slot and a 12-byte operand
// per operand slot, in whole chunks, and the adjoint vector, 8 bytes per statement slot. Beside
// those the tape may hold only the two vectors of chunk pointers, a few bytes per chunk, so any
// other per-statement or per-operand array shows here by megabytes.
TEST(TapeMemory, HeldBytesAreTheChunksAndTheAdjointsAlone) {
  using aadp::testing::allocation::live_bytes;
  constexpr std::size_t kChunks = 32;
  constexpr std::size_t kSlots = kChunks * kChunkEntries;
  constexpr std::int64_t kPointerBytes = 4096;
  // Slot 0 is reserved and the input takes slot 1, so these fill kChunks statement chunks.
  constexpr std::size_t kPushes = kSlots - 2;
  const std::int64_t before = live_bytes.load();
  std::int64_t held = 0;
  MemoryReport report;
  {
    Tape tape;
    Real x = tape.Register(1.0);
    for (std::size_t i = 0; i < kPushes; ++i) x = tape.Push(1.0, x.index(), 1.0);
    held = live_bytes.load() - before;
    report = tape.Memory();
  }
  EXPECT_EQ(live_bytes.load(), before) << "the tape freed less than it held";
  ASSERT_EQ(report.statements, kPushes + 1);
  ASSERT_EQ(report.operands, kPushes);
  // Every statement and operand slot of the chunks, and an adjoint for every statement slot.
  constexpr std::size_t kStatedBytes = kSlots * (1 + 12 + 8);
  const auto stated = static_cast<std::int64_t>(kStatedBytes);
  std::printf(
      "held %lld B for %zu statements and %zu operands; stated layout %lld B; the tape "
      "reports %zu B allocated\n",
      static_cast<long long>(held), report.statements, report.operands,
      static_cast<long long>(stated), report.allocated_bytes);
  EXPECT_GE(held, stated);
  // Above the stated layout only the adjoint vector's spare capacity, which the tape reports,
  // and the chunk pointers.
  const auto allocated = static_cast<std::int64_t>(report.allocated_bytes);
  EXPECT_GE(held, allocated);
  EXPECT_LE(held - allocated, kPointerBytes)
      << "the tape holds bytes beyond its chunks and adjoints";
}

}  // namespace
}  // namespace aadp::ad
