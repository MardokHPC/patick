// The machine reading shared by the doctor and the supervisor: fingerprint, drift probe, date.

#include "environment.hpp"

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include <patick/clock.hpp>
#include <patick/scope.hpp>
#include <patick/tsc.hpp>

#include "evaluate.hpp"

namespace patick::tools {
namespace {

constexpr int kDriftWindows = 10;
constexpr std::uint64_t kDriftWindowNs = 20'000'000;
constexpr int kDriftWindowAttempts = 2'000'000;

}  // namespace

drift_probe measure_drift(const clock_pair& tsc, const reference_clock& wall) {
    drift_probe probe;
    if (tsc.begin == nullptr || tsc.end == nullptr || tsc.hz == 0) return probe;
    if (wall.now == nullptr || wall.hz == 0) return probe;

    std::vector<double> ratios;
    ratios.reserve(kDriftWindows);
    for (int window = 0; window < kDriftWindows; ++window) {
        const std::uint64_t wall_start = wall.now();
        const std::uint64_t tsc_start = tsc.begin();
        std::uint64_t wall_end = wall_start;
        bool reached = false;
        for (int attempt = 0; attempt < kDriftWindowAttempts; ++attempt) {
            wall_end = wall.now();
            if (wall_end < wall_start) return {};  // a backwards reference is not a measurement
            if (ticks_to_ns(wall_end - wall_start, wall.hz) >= kDriftWindowNs) {
                reached = true;
                break;
            }
        }
        if (!reached) return {};
        const std::uint64_t tsc_stop = tsc.end();
        const std::uint64_t wall_stop = wall.now();
        if (tsc_stop <= tsc_start || wall_stop <= wall_start) continue;
        const std::uint64_t wall_ns = ticks_to_ns(wall_stop - wall_start, wall.hz);
        if (wall_ns == 0) continue;
        ratios.push_back(static_cast<double>(tsc_stop - tsc_start) / static_cast<double>(wall_ns));
    }
    probe.ppm = drift_ppm(ratios);
    probe.measured = probe.ppm >= 0.0;
    return probe;
}

std::string drift_check_name(const clock_info& clock, const platform_environment& environment) {
    if (clock.source != clock_source::tsc) return "not_applicable";
    if (environment.os == "Windows") return "unknown_or_same_source";
    if (environment.clocksource.empty()) return "unknown_or_same_source";
    // hyperv_clocksource_tsc_page reads the tsc too: a name that contains tsc is not independent.
    if (environment.clocksource.find("tsc") != std::string::npos) return "same_source";
    return "independent";
}

fingerprint_observations observations_of(const platform_environment& environment) {
    fingerprint_observations observations;
    observations.cpu_time_readable = environment.cpu_time_readable;
    observations.cpu_time_ns = environment.cpu_time_ns;
    observations.wall_ns = environment.wall_ns;
    observations.cpu_time_resolution_ns = environment.cpu_time_resolution_ns;
    observations.switches_readable = environment.context_switches_readable;
    observations.involuntary_context_switches = environment.involuntary_context_switches;
    return observations;
}

double cpu_time_ratio_of(const fingerprint_observations& observations) {
    if (!observations.cpu_time_readable || observations.wall_ns == 0) return -1.0;
    const unsigned windows = observations.cpu_time_windows == 0 ? 1u : observations.cpu_time_windows;
    // The counter truncates both ends of every window, so it is carried to its upper limit.
    const double truncated = 2.0 * static_cast<double>(observations.cpu_time_resolution_ns) *
                             static_cast<double>(windows);
    double ratio = (static_cast<double>(observations.cpu_time_ns) + truncated) /
                   static_cast<double>(observations.wall_ns);
    // Two clocks bracket the window, so the share can read a hair over one; it cannot be one.
    if (ratio > 1.0) ratio = 1.0;
    return ratio;
}

fingerprint build_fingerprint(const platform_environment& environment,
                              const fingerprint_observations& observations) {
    fingerprint record;
    record.hard.cpu_vendor = environment.cpu_vendor;
    record.hard.cpu_family = environment.cpu_family;
    record.hard.cpu_model = environment.cpu_model;
    record.hard.cpu_stepping = environment.cpu_stepping;
    record.hard.arch = environment.arch;
    record.hard.os = environment.os;

    const clock_info& clock = patick::clock::init();
    const reference_clock wall = reference();
    record.hard.clock_source = clock.name;
    record.hard.tsc_hz = clock.source == clock_source::tsc ? clock.hz : 0;
    record.hard.virt = classify_virtualization(environment.hypervisor,
                                               environment.system_manufacturer,
                                               environment.system_product);

    record.soft.logical_cpus = environment.logical_cpus;
    record.soft.physical_cores = environment.physical_cores;
    record.soft.os_version = environment.os_version;
    record.soft.scaling_driver = environment.scaling_driver;
    record.soft.governor = environment.governor;
    record.soft.reference_source = wall.name == nullptr ? "" : wall.name;
    record.soft.hypervisor = environment.hypervisor;
    record.soft.hypervisor_vendor = environment.hypervisor_vendor;
    record.soft.affinity = environment.affinity;
    record.soft.priority = environment.priority;
    record.soft.power_plan_guid = environment.power_plan_guid;
    record.soft.reference_hz = wall.hz;
    record.soft.drift_check = observations.drift_check;
    record.soft.tsc_drift_ppm = observations.drift_measured ? observations.drift_ppm : -1.0;
    record.soft.involuntary_context_switches =
        observations.switches_readable ? observations.involuntary_context_switches : UINT64_MAX;
    record.soft.cpu_time_ratio = cpu_time_ratio_of(observations);
    return record;
}

std::string utc_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#if defined(_MSC_VER)
    if (gmtime_s(&utc, &now) != 0) return {};
#else
    if (gmtime_r(&now, &utc) == nullptr) return {};
#endif
    // Wide enough for the worst an int field can print: the format's range is not bounded by the tm.
    char buffer[80];
    std::snprintf(buffer, sizeof buffer, "%04d-%02d-%02dT%02d:%02d:%02dZ", utc.tm_year + 1900,
                  utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
    return buffer;
}

}  // namespace patick::tools
