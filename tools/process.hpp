#pragma once
// One child process, no shell: stdout captured, a per-invocation timeout, the child's CPU time.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace patick::tools {

/// An invocation that outlives this is a protocol violation, not a slow machine.
inline constexpr std::uint64_t kProcessTimeoutNs = 15'000'000'000ull;
/// One document fits here many times; past it the benchmark is not answering the protocol.
inline constexpr std::size_t kProcessStdoutCap = 1u << 20;

struct process_request {
    std::vector<std::string> argv;  // argv[0] is the executable; no shell
    std::uint64_t timeout_ns = kProcessTimeoutNs;
    std::size_t stdout_cap = kProcessStdoutCap;  // 1 MiB
};

struct process_result {
    bool spawned = false;
    std::string spawn_error;  // the OS message, empty when spawned
    bool timed_out = false;
    bool stdout_truncated = false;
    int exit_code = -1;  // the child's exit status when it exited
    bool exited = false;
    std::string stdout_text;
    std::uint64_t wall_ns = 0;
    std::uint64_t cpu_time_ns = 0;  // child user + system
    bool cpu_time_readable = false;
    std::uint64_t cpu_time_resolution_ns = 0;         // Windows: 15'625'000; Linux: 0
    std::uint64_t involuntary_switches = UINT64_MAX;  // Windows: not readable
    bool switches_readable = false;
};

/// Runs the child to its exit or its timeout; a command that does not exist is a result, not a throw.
process_result run_process(const process_request& request);

}  // namespace patick::tools
