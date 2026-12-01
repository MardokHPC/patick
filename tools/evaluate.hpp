#pragma once
// The verdict rules: pure, no OS call, no clock, so a test can drive every branch.

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <patick/fingerprint.hpp>
#include <patick/protocol.hpp>
#include <patick/verdict.hpp>

namespace patick::tools {

/// What the doctor observed about the machine around the run, as opposed to what it recorded.
struct environment_observation {
    bool drift_measured = false;
    double drift_ppm = 0.0;
    std::string drift_check;  // independent | same_source | unknown_or_same_source | not_applicable
    bool governor_visible = false;
    std::string scaling_driver;
    std::string governor;
    bool cpu_time_measured = false;
    double cpu_time_ratio = -1.0;
    std::uint64_t involuntary_context_switches = UINT64_MAX;
    bool spread_measured = false;
    double spread = -1.0;
    bool threshold_measured = false;
    double effective_threshold = -1.0;
};

/// 100 ppm, the tolerance the contract gives both to the drift and to the hard `tsc_hz` field.
inline constexpr double kPpmTolerance = 100.0;
/// Below this share of wall time the CPU was taken away from the process.
inline constexpr double kCpuTimeRatioFloor = 0.95;
/// Past this the machine cannot resolve better than the noise, so the run is suspect.
inline constexpr double kEffectiveThresholdCeiling = 0.20;

namespace detail {

// A difference exactly at the tolerance still matches; integer-exact on both sides.
inline bool tsc_hz_matches(std::uint64_t baseline, std::uint64_t current) {
    if (baseline == 0 && current == 0) return true;
    if (baseline == 0 || current == 0) return false;
    const double difference =
        std::fabs(static_cast<double>(current) - static_cast<double>(baseline));
    return difference * 1'000'000.0 <= static_cast<double>(baseline) * kPpmTolerance;
}

inline bool generic_scaling_driver(const std::string& driver) {
    return driver == "acpi-cpufreq" || driver == "intel_cpufreq";
}

inline evaluation refusal(reason_code code) {
    return {false, code, next_action_for(code)};
}

}  // namespace detail

/// The tsc-per-reference-nanosecond spread over the windows: a constant bias cancels.
inline double drift_ppm(const std::vector<double>& ratios) {
    if (ratios.size() < 2) return -1.0;  // one window has no spread
    double lowest = ratios.front();
    double highest = ratios.front();
    double total = 0.0;
    for (const double ratio : ratios) {
        if (ratio < lowest) lowest = ratio;
        if (ratio > highest) highest = ratio;
        total += ratio;
    }
    const double mean = total / static_cast<double>(ratios.size());
    if (!(mean > 0.0)) return -1.0;
    return (highest - lowest) / mean * 1e6;
}

/// The first of drift, governor, spread, noisy that refuses, in that order.
inline evaluation evaluate(const environment_observation& observation) {
    // Only an independent reference can certify the TSC, and only a real number can exceed it.
    if (observation.drift_measured && observation.drift_check == "independent" &&
        observation.drift_ppm > kPpmTolerance) {
        return detail::refusal(reason_code::tsc_drift);
    }

    // intel_pstate never decides, and a governor we could not read is not evidence either.
    if (observation.governor_visible && detail::generic_scaling_driver(observation.scaling_driver) &&
        !observation.governor.empty() && observation.governor != "performance") {
        return detail::refusal(reason_code::governor_not_performance);
    }

    const double max_spread = protocol::defaults().max_spread;
    if ((observation.spread_measured && observation.spread > max_spread) ||
        (observation.threshold_measured &&
         observation.effective_threshold > kEffectiveThresholdCeiling)) {
        return detail::refusal(reason_code::spread_too_wide);
    }

    const bool switches_refuse = observation.involuntary_context_switches != UINT64_MAX &&
                                 observation.involuntary_context_switches > 0;
    const bool cpu_time_refuses =
        observation.cpu_time_measured && observation.cpu_time_ratio < kCpuTimeRatioFloor;
    if (switches_refuse || cpu_time_refuses) {
        return detail::refusal(reason_code::noisy_neighbor);
    }

    return {};
}

/// The hard fields of two fingerprints, one by one; `tsc_hz` within the ppm tolerance.
inline evaluation compare_fingerprints(const fingerprint& baseline, const fingerprint& current) {
    const bool mismatch = baseline.hard.cpu_vendor != current.hard.cpu_vendor ||
                          baseline.hard.cpu_family != current.hard.cpu_family ||
                          baseline.hard.cpu_model != current.hard.cpu_model ||
                          baseline.hard.cpu_stepping != current.hard.cpu_stepping ||
                          baseline.hard.arch != current.hard.arch ||
                          baseline.hard.os != current.hard.os ||
                          baseline.hard.clock_source != current.hard.clock_source ||
                          baseline.hard.virt != current.hard.virt ||
                          !detail::tsc_hz_matches(baseline.hard.tsc_hz, current.hard.tsc_hz);
    if (mismatch) return detail::refusal(reason_code::baseline_fingerprint_mismatch);
    return {};
}

}  // namespace patick::tools
