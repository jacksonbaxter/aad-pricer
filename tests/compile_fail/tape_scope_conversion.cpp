// A tape does not turn into a TapeScope by conversion: the scope makes its tape this thread's
// active tape for its lifetime, so it is only ever made by name. The control names it.
// expect: conversion from '[^']*Tape' to [^']*'[^']*TapeScope'
#include "ad/tape.hpp"

void UseTape(aadp::ad::Tape& tape) {
#ifdef AADP_MISUSE
  [[maybe_unused]] const aadp::ad::TapeScope scope = tape;
#else
  [[maybe_unused]] const aadp::ad::TapeScope scope(tape);
#endif
}
