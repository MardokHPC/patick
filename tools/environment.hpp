#pragma once
// What the doctor and the supervisor both read from the machine: fingerprint, drift, date.

#include <cstdint>
#include <string>

#include <patick/clock.hpp>
#include <patick/fingerprint.hpp>
#include <patick/scope.hpp>

#include "env.hpp"

namespace patick::tools {

struct drift_probe {
    bool measured = false;
    double ppm = -1.0;
};

/// Ten windows of 20 ms: the spread of tsc-per-reference-nanosecond is the drift.
drift_probe measure_drift(const clock_pair& tsc, const reference_clock& wall);

/// The chosen reference decides whether a drift comparison against it can prove anything.
std::string drift_check_name(const clock_info& clock, const platform_environment& environment);

/// The window whose CPU time and switches the fingerprint carries: the doctor's own, or the children's.
struct fingerprint_observations {
    std::string drift_check = "not_applicable";
    bool drift_measured = false;
    double drift_ppm = -1.0;
    bool cpu_time_readable = false;
    std::uint64_t cpu_time_ns = 0;
    std::uint64_t wall_ns = 0;
    std::uint64_t cpu_time_resolution_ns = 0;
    unsigned cpu_time_windows = 1;  // how many coarse windows the CPU time sums
    bool switches_readable = false;
    std::uint64_t involuntary_context_switches = UINT64_MAX;
};

/// The doctor's window is its own process, so the platform collector has already filled it.
fingerprint_observations observations_of(const platform_environment& environment);

/// A counter that truncates both ends of every window is carried to its upper limit.
double cpu_time_ratio_of(const fingerprint_observations& observations);

fingerprint build_fingerprint(const platform_environment& environment,
                              const fingerprint_observations& observations);

/// ISO-8601 UTC, the only shape the documents carry: 2026-12-01T14:35:20Z.
std::string utc_timestamp();

}  // namespace patick::tools
