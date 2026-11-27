// The absolute form of the forward-mode Dual, which carries the scale of every error bound, exists
// for double only. The control asks for it on double.
// expect: static assertion failed.*only a double Dual has an absolute form
#include "ad/dual.hpp"

void MakeDual() {
#ifdef AADP_MISUSE
  [[maybe_unused]] const aadp::ad::Dual<float, 1, true> d{};
#else
  [[maybe_unused]] const aadp::ad::Dual<double, 1, true> d{};
#endif
}
