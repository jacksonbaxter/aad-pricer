// A fixture of tests/bench/simd_vectorisation_record_test.py, in no target: one loop that the
// loop vectoriser must vectorise and one straight-line pair that the straight-line vectoriser
// must pack into one vector operation, at -O2 or -O3 with either vectoriser on, on AVX2 and NEON.
// The test compiles it with a build's own command through scripts/simd_vectorisation_record.py
// and checks that the record reports both.
#include <cstddef>

namespace fixture {

void Loop(const double* __restrict a, const double* __restrict b, double* __restrict out,
          std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) out[i] = a[i] + b[i];
}

void Pair(const double* __restrict a, const double* __restrict b, double* __restrict out) {
  out[0] = a[0] * b[0];
  out[1] = a[1] * b[1];
}

}  // namespace fixture
