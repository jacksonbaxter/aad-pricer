// Combines a binary's raw output with the stderr captured around it, into a results file.
// Everything here is a refusal rule, so the tool around it is only file handling.
//
// Dropped: `host=`, and Google Benchmark's host_name and executable.
// Kept: load, time, exit, governor and frequency, from validated fields.
#ifndef AADP_RESULTS_STAMP_HPP_
#define AADP_RESULTS_STAMP_HPP_

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "results/privacy.hpp"
#include "results/results_file.hpp"

namespace aadp::results {

enum class StampError : std::uint8_t {
  kMalformedRun,      // The binary's output cannot be read
  kIncompleteHeader,  // A required key is missing or empty
  kNoStartLine,
  kNoEndLine,
  kRepeatedLine,    // Two starts or two ends: a capture from more than one run
  kBadMeasureLine,  // A start or end line whose fields do not parse
  kNonZeroExit,
  kWrongHost,
  kOtherHost,  // `other` is never reportable
  kDirtyTree,
  kNoCommit,
  kNotRelease,
  kNotPinned,      // linux-zen1 numbers are pinned or they are not reported
  kNiced,          // Ran at a priority other than the default
  kPinMismatch,    // A pinned CPU is not one measure.sh reported on
  kPinTooWide,     // Pinned to more than kMaxPinnedCpus CPUs
  kNoIdleCpu,      // A linux-zen1 run that does not name the CPUs it leaves idle
  kIdleCpuPinned,  // A CPU meant to be idle is in the pinned mask
  kStaleCapture,   // The binary did not run between the two lines
  kNoReason,       // Not reportable, and not saying why
  kPrivateData,
  kFileKind,         // Both a benchmark and a report file, or neither (results/report.hpp)
  kMalformedReport,  // A report file that breaks a rule of results/report.hpp
  kNoAttribution,    // A report section derived from the chain, without the attribution
};

struct StampRefusal {
  StampError error;
  std::string detail;
};

struct StampRequest {
  std::string_view raw_output;
  std::string_view captured_stderr;
  bool reportable = false;
  std::string not_reportable_reason;  // Required when reportable is false
  std::string current_host_label;
  std::string current_hostname;
  PrivacyConfig privacy;
};

std::expected<std::string, StampRefusal> stamp_results(const StampRequest& request);

// The stamp's rules that read only the stamped file's own fields, for a reportable file read back
// later: tree and commit, Release, nice 0, run_started_at between the measure lines, and the
// pinning rules (linux-zen1 pinned, at most two CPUs and no more than the threads it ran, the
// idle CPU not pinned, every pinned CPU in measure.sh's list). A linux-zen1 file that names no
// idle CPUs was stamped before the stamp asked for them, and is read without that rule. The
// host-name match and the scan for private text need the stamping machine and the raw output,
// and are not re-read.
std::expected<void, StampRefusal> check_stamped_rules(const ResultsFile& file);

}  // namespace aadp::results

#endif  // AADP_RESULTS_STAMP_HPP_
