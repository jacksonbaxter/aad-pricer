// MEM-6 (bar item B5): no heap allocation after warm-up. This binary replaces the global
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
#include <mutex>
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
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace aadp::testing::allocation

namespace {

using aadp::testing::allocation::allocations;
using aadp::testing::allocation::counting;

// The allocator's own size of a block, at least what was asked for.
// NOLINTNEXTLINE(misc-const-correctness): Linux's malloc_usable_size takes a pointer to non-const.
std::size_t BlockSize(void* p) {
#ifdef __APPLE__
  return malloc_size(p);
#else
  return malloc_usable_size(p);
#endif
}

// The live blocks allocated while a window is open, each with the size it asked for and the
// allocator's size of it, so that the bytes a program asked for are told apart from the
// allocator's rounding of them. A fixed table in static storage: it allocates nothing, and keeps
// no header in a block, since a block allocated by another operator new (the system C++
// library's, or a sanitizer's) can still come back through this delete. A free of a pointer not
// in the table is ignored; a full table is recorded, never dropped silently.
// The table's lock: std::mutex::lock may throw, and operator delete must not.
class SpinLock {
 public:
  void lock() noexcept {
    while (flag_.test_and_set(std::memory_order_acquire)) {
    }
  }
  void unlock() noexcept { flag_.clear(std::memory_order_release); }

 private:
  std::atomic_flag flag_;
};

struct LiveBlock {
  void* pointer = nullptr;
  std::size_t requested = 0;
  std::size_t block = 0;
};

struct LiveTotals {
  std::size_t blocks = 0;
  std::size_t requested = 0;
  std::size_t block_bytes = 0;
  std::size_t largest_requested = 0;
  std::size_t largest_block = 0;
  bool overflowed = false;
};

class LiveTable {
 public:
  static constexpr std::size_t kCapacity = 1024;

  void Open() {
    const std::scoped_lock lock(lock_);
    used_ = 0;
    overflowed_ = false;
    open_ = true;
    tracking_.store(true, std::memory_order_release);
  }
  // Stops recording new blocks; the ones still live are still forgotten when freed.
  void Close() {
    const std::scoped_lock lock(lock_);
    open_ = false;
  }
  void Add(void* p, std::size_t requested) {
    if (!tracking_.load(std::memory_order_acquire)) return;
    const std::scoped_lock lock(lock_);
    if (!open_) return;
    if (used_ == kCapacity) {
      overflowed_ = true;
      return;
    }
    blocks_.at(used_++) = {.pointer = p, .requested = requested, .block = BlockSize(p)};
  }
  // Called by operator delete, so it cannot throw: indexing below used_, which never passes
  // kCapacity, needs no checked at().
  void Forget(void* p) noexcept {
    if (!tracking_.load(std::memory_order_acquire)) return;
    const std::scoped_lock lock(lock_);
    LiveBlock* const blocks = blocks_.data();
    for (std::size_t i = 0; i < used_; ++i) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic): i < used_, see above.
      if (blocks[i].pointer == p) {
        --used_;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic): as above.
        blocks[i] = blocks[used_];
        break;
      }
    }
    if (!open_ && used_ == 0) tracking_.store(false, std::memory_order_release);
  }
  LiveTotals Totals() {
    const std::scoped_lock lock(lock_);
    LiveTotals t{.blocks = used_, .overflowed = overflowed_};
    for (std::size_t i = 0; i < used_; ++i) {
      const LiveBlock& b = blocks_.at(i);
      t.requested += b.requested;
      t.block_bytes += b.block;
      if (b.requested > t.largest_requested) {
        t.largest_requested = b.requested;
        t.largest_block = b.block;
      }
    }
    return t;
  }

 private:
  SpinLock lock_;
  std::atomic<bool> tracking_{false};  // open, or blocks recorded and not yet freed
  bool open_ = false;
  bool overflowed_ = false;
  std::size_t used_ = 0;
  std::array<LiveBlock, kCapacity> blocks_{};
};

LiveTable& Live() {
  static LiveTable table;
  return table;
}

void* Allocate(std::size_t size) {
  if (counting.load(std::memory_order_relaxed)) {
    allocations.fetch_add(1, std::memory_order_relaxed);
  }
  // This is the allocator being replaced.
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): see above.
  void* p = std::malloc(size == 0 ? 1 : size);
  if (p == nullptr) throw std::bad_alloc();
  Live().Add(p, size);
  return p;
}

void Free(void* p) noexcept {
  if (p == nullptr) return;
  Live().Forget(p);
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

// MEM-2 measured, not computed: the heap bytes a fresh tape asks for while recording a known
// program, read from the replaced allocator's table of live blocks, against its statement and
// operand counts. The stated layout is a 1-byte count per statement slot and a 12-byte operand
// per operand slot, in whole chunks, and the adjoint vector, 8 bytes per statement slot. Beside
// those the tape may ask only for the two vectors of chunk pointers, a few bytes per chunk, so any
// other per-statement or per-operand array shows here by megabytes, and any other block of a few
// kilobytes by the bound. The allocator's own rounding of each block is printed, not bounded: it
// is the allocator's, not the tape's.
TEST(TapeMemory, HeldBytesAreTheChunksAndTheAdjointsAlone) {
  constexpr std::size_t kChunks = 32;
  constexpr std::size_t kSlots = kChunks * kChunkEntries;
  constexpr std::int64_t kPointerBytes = 4096;
  // Slot 0 is reserved and the input takes slot 1, so these fill kChunks statement chunks.
  constexpr std::size_t kPushes = kSlots - 2;
  Live().Open();
  LiveTotals held;
  MemoryReport report;
  {
    Tape tape;
    Real x = tape.Register(1.0);
    for (std::size_t i = 0; i < kPushes; ++i) x = tape.Push(1.0, x.index(), 1.0);
    held = Live().Totals();
    report = tape.Memory();
  }
  Live().Close();
  const LiveTotals after = Live().Totals();
  ASSERT_FALSE(held.overflowed || after.overflowed)
      << "the table of live blocks filled: more than " << LiveTable::kCapacity << " blocks";
  EXPECT_EQ(after.blocks, 0U) << "the tape freed fewer blocks than it held";
  ASSERT_EQ(report.statements, kPushes + 1);
  ASSERT_EQ(report.operands, kPushes);
  // Every statement and operand slot of the chunks, and an adjoint for every statement slot.
  constexpr std::size_t kStatedBytes = kSlots * (1 + 12 + 8);
  const auto stated = static_cast<std::int64_t>(kStatedBytes);
  const auto requested = static_cast<std::int64_t>(held.requested);
  const auto allocated = static_cast<std::int64_t>(report.allocated_bytes);
  const auto block_bytes = static_cast<std::int64_t>(held.block_bytes);
  std::printf(
      "requested %lld B in %zu blocks for %zu statements and %zu operands; stated layout %lld B; "
      "the tape reports %lld B allocated; the allocator's blocks %lld B, its rounding %lld B; "
      "the largest block requested %zu B, given %zu B\n",
      static_cast<long long>(requested), held.blocks, report.statements, report.operands,
      static_cast<long long>(stated), static_cast<long long>(allocated),
      static_cast<long long>(block_bytes), static_cast<long long>(block_bytes - requested),
      held.largest_requested, held.largest_block);
  EXPECT_GE(requested, stated);
  // Above the stated layout only the adjoint vector's spare capacity, which the tape reports,
  // and the chunk pointers.
  EXPECT_GE(requested, allocated);
  EXPECT_LE(requested - allocated, kPointerBytes)
      << "the tape asks for bytes beyond its chunks and adjoints";
  EXPECT_GE(block_bytes, requested);
}

}  // namespace
}  // namespace aadp::ad
