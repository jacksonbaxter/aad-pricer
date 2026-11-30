// Counts a whole benchmark run's retired instructions, branches and mispredicted branches, user
// space only, around a benchmark binary that is not changed. Linux only (perf_event_open).
//
//   aadp_count_branches --count-wrap=<binary> [--count-events=<event,...>] [args...]
//
// It takes the place of the binary on scripts/run_bench.sh's command line, so measure.sh, the
// pinning and the stamp are those of any run. Its own --count-* flags are removed; every other
// argument goes to the binary in order. The binary runs as a child: the counters are opened on
// it before it starts the binary (enable_on_exec), inherited by every thread and process it
// starts, and read after it exits. Events: instructions, cycles, branches, branch-misses
// (PERF_TYPE_HARDWARE; the default leaves out cycles, which the benchmark's own counter already
// holds, so that the two sets fit the core's counters together).
//
// Output: the binary's stdout unchanged, and when it exited 0, one more section, branch_counters,
// with each event's count and its enabled and running times, whether any was multiplexed, this
// tool's commit (read from the source tree it was built in) and the sha256 of the wrapped binary.
// The counts cover the whole process, from exec to exit: its checks, warm-up and set-up as well
// as the timed calls. SIGTERM, SIGINT and SIGHUP are passed on to the binary. Exit: the binary's
// own status (128 + n when signal n ended it); 3 when a counter cannot be opened or read (nothing
// is run then, or the run's counts are lost and its output is not written); 64 usage.
#include <fcntl.h>
#include <linux/perf_event.h>
#include <linux/prctl.h>
#include <signal.h>  // NOLINT(modernize-deprecated-headers): kill and sigaction are POSIX
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "results/provenance.hpp"
#include "sha256.hpp"

namespace {

constexpr int kExitCounters = 3;
constexpr int kExitUsage = 64;

struct EventKind {
  std::string_view name;
  std::uint64_t config;
};

constexpr std::array<EventKind, 4> kEvents = {{
    {.name = "instructions", .config = PERF_COUNT_HW_INSTRUCTIONS},
    {.name = "cycles", .config = PERF_COUNT_HW_CPU_CYCLES},
    {.name = "branches", .config = PERF_COUNT_HW_BRANCH_INSTRUCTIONS},
    {.name = "branch-misses", .config = PERF_COUNT_HW_BRANCH_MISSES},
}};
constexpr std::string_view kDefaultEvents = "instructions,branches,branch-misses";

struct Options {
  std::string wrapped;
  std::vector<EventKind> events;
  std::vector<std::string> rest;
};

std::optional<EventKind> FindEvent(std::string_view name) {
  for (const EventKind& e : kEvents) {
    if (e.name == name) return e;
  }
  return std::nullopt;
}

bool ParseEvents(std::string_view list, std::vector<EventKind>& out) {
  out.clear();
  while (!list.empty()) {
    const std::size_t comma = list.find(',');
    const std::optional<EventKind> e = FindEvent(list.substr(0, comma));
    if (!e) return false;
    for (const EventKind& seen : out) {
      if (seen.name == e->name) return false;
    }
    out.push_back(*e);
    list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
  }
  return !out.empty();
}

std::optional<Options> Parse(int argc, const char* const* argv) {
  constexpr std::string_view kWrap = "--count-wrap=";
  constexpr std::string_view kList = "--count-events=";
  Options o;
  bool events_given = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg.starts_with(kWrap)) {
      o.wrapped = std::string(arg.substr(kWrap.size()));
    } else if (arg.starts_with(kList)) {
      if (!ParseEvents(arg.substr(kList.size()), o.events)) return std::nullopt;
      events_given = true;
    } else if (arg.starts_with("--count-")) {
      return std::nullopt;
    } else {
      o.rest.emplace_back(arg);
    }
  }
  if (!events_given) ParseEvents(kDefaultEvents, o.events);
  if (o.wrapped.empty()) return std::nullopt;
  return o;
}

std::optional<std::string> FileSha256(const std::string& path) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  aadp::count_branches::Sha256 hash;
  std::vector<unsigned char> buffer(std::size_t{1} << 16);
  ssize_t got = 0;
  while ((got = read(fd, buffer.data(), buffer.size())) != 0) {
    if (got < 0 && errno == EINTR) continue;
    if (got < 0) break;
    hash.Update(std::span<const unsigned char>(buffer.data(), static_cast<std::size_t>(got)));
  }
  close(fd);
  if (got < 0) return std::nullopt;
  return hash.HexDigest();
}

// The source tree this binary was built in: <root>/build/<preset>/bin/<this>.
std::string ToolCommit() {
  std::error_code error;
  const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
  if (error) return "unknown (no /proc/self/exe)";
  const std::filesystem::path root = self.parent_path().parent_path().parent_path().parent_path();
  const aadp::results::Provenance p = aadp::results::read_provenance(root);
  return p.commit + " (" + p.source + ", tree " + p.tree_state + ")";
}

int OpenEvent(const EventKind& e, pid_t pid, int group_fd) {
  perf_event_attr attr{};
  attr.size = sizeof(attr);
  attr.type = PERF_TYPE_HARDWARE;
  attr.config = e.config;
  attr.disabled = group_fd == -1 ? 1 : 0;
  attr.enable_on_exec = group_fd == -1 ? 1 : 0;
  attr.inherit = 1;
  attr.exclude_kernel = 1;
  attr.exclude_hv = 1;
  attr.read_format = static_cast<std::uint64_t>(PERF_FORMAT_TOTAL_TIME_ENABLED) |
                     static_cast<std::uint64_t>(PERF_FORMAT_TOTAL_TIME_RUNNING);
  return static_cast<int>(
      syscall(SYS_perf_event_open, &attr, pid, -1, group_fd, PERF_FLAG_FD_CLOEXEC));
}

struct Count {
  std::uint64_t value = 0;
  std::uint64_t enabled_ns = 0;
  std::uint64_t running_ns = 0;
};

bool WriteAll(int fd, std::string_view text) {
  while (!text.empty()) {
    const ssize_t put = write(fd, text.data(), text.size());
    if (put < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    text.remove_prefix(static_cast<std::size_t>(put));
  }
  return true;
}

std::string ReadAll(int fd) {
  std::string text;
  std::array<char, 1 << 16> buffer{};
  for (;;) {
    const ssize_t got = read(fd, buffer.data(), buffer.size());
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) break;
    text.append(buffer.data(), static_cast<std::size_t>(got));
  }
  return text;
}

// The binary's pid once it is started, for the signal handler. measure.sh stops the command it
// started (this process) with SIGTERM, and a terminal or a lost session sends SIGINT or SIGHUP:
// each is passed on to the binary, so a stopped run stops the binary too, and this process then
// exits with the binary's status.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): a signal handler's state.
volatile sig_atomic_t g_child = 0;

extern "C" void PassOn(int signal_number) {
  const auto child = static_cast<pid_t>(g_child);
  if (child > 0) kill(child, signal_number);
}

void PassSignalsOn(pid_t child) {
  g_child = static_cast<sig_atomic_t>(child);
  struct sigaction action{};
  action.sa_handler = PassOn;
  sigemptyset(&action.sa_mask);
  for (const int signal_number : {SIGTERM, SIGINT, SIGHUP}) {
    sigaction(signal_number, &action, nullptr);
  }
}

// The child: waits for the go byte (the counters are open by then), then becomes the binary. It
// asks for SIGTERM if this process dies first (kept across exec), so a SIGKILL here cannot leave
// the binary running alone. An exec failure is reported through the error pipe, which exec
// closes on success.
[[noreturn]] void RunChild(const Options& o, pid_t parent, int go_read, int out_write,
                           int error_write) {
  if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parent) _exit(127);
  if (dup2(out_write, STDOUT_FILENO) < 0) _exit(127);
  char byte = 0;
  if (read(go_read, &byte, 1) != 1) _exit(127);
  std::vector<std::string> args;
  args.reserve(o.rest.size() + 1);
  args.push_back(o.wrapped);
  args.insert(args.end(), o.rest.begin(), o.rest.end());
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (std::string& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  execv(o.wrapped.c_str(), argv.data());
  const int code = errno;
  if (write(error_write, &code, sizeof(code)) != static_cast<ssize_t>(sizeof(code))) _exit(126);
  _exit(127);
}

// The binary as a child, waiting for the go byte, and this side's ends of its pipes.
struct Child {
  pid_t pid = -1;
  int go = -1;      // write one byte to start it
  int out = -1;     // its stdout
  int failed = -1;  // an exec failure's errno
};

std::optional<Child> StartChild(const Options& o) {
  std::array<int, 2> go{};
  std::array<int, 2> out{};
  std::array<int, 2> error{};
  if (pipe2(go.data(), O_CLOEXEC) != 0 || pipe2(out.data(), O_CLOEXEC) != 0 ||
      pipe2(error.data(), O_CLOEXEC) != 0) {
    std::cerr << "aadp_count_branches: pipe: " << std::generic_category().message(errno) << "\n";
    return std::nullopt;
  }
  const pid_t parent = getpid();
  const pid_t child = fork();
  if (child < 0) {
    std::cerr << "aadp_count_branches: fork: " << std::generic_category().message(errno) << "\n";
    return std::nullopt;
  }
  if (child == 0) RunChild(o, parent, go[0], out[1], error[1]);
  PassSignalsOn(child);
  close(go[0]);
  close(out[1]);
  close(error[1]);
  return Child{.pid = child, .go = go[1], .out = out[0], .failed = error[0]};
}

// The events as one group on the child, the first its leader; empty with a message if any
// cannot be opened.
std::vector<int> OpenCounters(const Options& o, pid_t child) {
  std::vector<int> fds;
  for (const EventKind& e : o.events) {
    const int fd = OpenEvent(e, child, fds.empty() ? -1 : fds.front());
    if (fd < 0) {
      std::cerr << "aadp_count_branches: perf_event_open " << e.name << ": "
                << std::generic_category().message(errno) << "\n";
      for (const int open_fd : fds) close(open_fd);
      return {};
    }
    fds.push_back(fd);
  }
  return fds;
}

std::optional<std::vector<Count>> ReadCounters(const std::vector<int>& fds) {
  std::vector<Count> counts;
  for (const int fd : fds) {
    std::array<std::uint64_t, 3> data{};
    const bool whole = read(fd, data.data(), sizeof(data)) == static_cast<ssize_t>(sizeof(data));
    close(fd);
    if (!whole) return std::nullopt;
    counts.push_back({.value = data[0], .enabled_ns = data[1], .running_ns = data[2]});
  }
  return counts;
}

std::string Section(const Options& o, const std::string& sha, const std::vector<Count>& counts) {
  bool multiplexed = false;
  std::string section = "@section branch_counters\n";
  section += "tool aadp_count_branches\n";
  section += "tool_commit " + ToolCommit() + "\n";
  section += "wrapped " + std::filesystem::path(o.wrapped).filename().string() + "\n";
  section += "wrapped_sha256 " + sha + "\n";
  section +=
      "scope user space only (exclude_kernel, exclude_hv); the wrapped process and every thread "
      "and process it starts (inherited), from its exec to its exit\n";
  section += "columns event count enabled_ns running_ns\n";
  for (std::size_t i = 0; i < counts.size(); ++i) {
    const Count& c = counts[i];
    multiplexed = multiplexed || c.running_ns < c.enabled_ns || c.running_ns == 0;
    section += "event " + std::string(o.events[i].name) + " " + std::to_string(c.value) + " " +
               std::to_string(c.enabled_ns) + " " + std::to_string(c.running_ns) + "\n";
  }
  section += std::string("multiplexed ") + (multiplexed ? "yes" : "no") + "\n";
  return section;
}

int Run(const Options& o) {
  const std::optional<std::string> sha = FileSha256(o.wrapped);
  if (!sha) {
    std::cerr << "aadp_count_branches: cannot read the wrapped binary\n";
    return kExitUsage;
  }
  const std::optional<Child> started = StartChild(o);
  if (!started) return kExitCounters;
  const Child& child = *started;
  const std::vector<int> fds = OpenCounters(o, child.pid);
  const char byte = 1;
  if (fds.empty() || write(child.go, &byte, 1) != 1) {
    kill(child.pid, SIGKILL);
    close(child.go);
    waitpid(child.pid, nullptr, 0);
    return kExitCounters;
  }
  close(child.go);

  const std::string text = ReadAll(child.out);
  close(child.out);
  int exec_errno = 0;
  const bool exec_failed = read(child.failed, &exec_errno, sizeof(exec_errno)) == sizeof(int);
  close(child.failed);
  int status = 0;
  while (waitpid(child.pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (exec_failed) {
    std::cerr << "aadp_count_branches: exec: " << std::generic_category().message(exec_errno)
              << "\n";
    return kExitUsage;
  }
  const int child_exit = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  const std::optional<std::vector<Count>> counts = ReadCounters(fds);
  if (!counts) {
    std::cerr << "aadp_count_branches: short read from a counter\n";
    return kExitCounters;
  }
  if (!WriteAll(STDOUT_FILENO, text)) return kExitCounters;
  if (child_exit != 0) return child_exit;
  const std::string gap = text.empty() || text.ends_with('\n') ? "" : "\n";
  if (!WriteAll(STDOUT_FILENO, gap + Section(o, *sha, *counts))) return kExitCounters;
  return 0;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) try {
  const std::optional<Options> options = Parse(argc, argv);
  if (!options) {
    std::cerr << "usage: aadp_count_branches --count-wrap=<binary> [--count-events=<event,...>] "
                 "[args...]\n  events: instructions, cycles, branches, branch-misses\n";
    return kExitUsage;
  }
  return Run(*options);
} catch (const std::exception& error) {
  std::cerr << "aadp_count_branches: " << error.what() << "\n";
  return kExitCounters;
}
