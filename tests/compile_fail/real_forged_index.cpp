// Only the tape makes an active Real: the constructor that takes a tape index is private, so code
// outside the tape cannot point a Real at a statement. The control makes a passive one.
// expect: (private constructor of class '[^']*Real'|Real::Real\(double, [^)]*\)' is private)
#include "ad/tape.hpp"

void MakeReal() {
#ifdef AADP_MISUSE
  [[maybe_unused]] const aadp::ad::Real x(1.0, aadp::ad::Index{3});
#else
  [[maybe_unused]] const aadp::ad::Real x(1.0);
#endif
}
