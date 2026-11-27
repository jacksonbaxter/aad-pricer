// A tape is never copied: every active Real and every Position indexes into the one tape that
// recorded it. The control binds a reference instead.
// expect: (call to deleted constructor of|use of deleted function) '[^']*Tape
#include "ad/tape.hpp"

void UseTape(aadp::ad::Tape& tape) {
#ifdef AADP_MISUSE
  [[maybe_unused]] const aadp::ad::Tape other = tape;
#else
  [[maybe_unused]] const aadp::ad::Tape& other = tape;
#endif
}
