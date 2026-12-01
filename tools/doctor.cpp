// The doctor: fingerprint, drift probe, evaluation, five checks in schema order.

#include "doctor.hpp"

#include <cstdint>
#include <cstdio>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "env.hpp"
#include "environment.hpp"
#include "evaluate.hpp"
#include "human.hpp"
#include "verdict_rules.hpp"

#include <patick/clock.hpp>
#include <patick/scope.hpp>
#include <patick/tsc.hpp>
#include <patick/verdict.hpp>

namespace patick::tools {
namespace {

std::string frequency_text(std::uint64_t hz) {
    char buffer[64];
    if (hz >= 1'000'000'000ull) {
        std::snprintf(buffer, sizeof buffer, "%.3f GHz", static_cast<double>(hz) / 1e9);
    } else {
        std::snprintf(buffer, sizeof buffer, "%.3f MHz", static_cast<double>(hz) / 1e6);
    }
    return buffer;
}

std::string ppm_text(double ppm) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.1f ppm", ppm);
    return buffer;
}

std::string resolution_text(std::uint64_t nanoseconds) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.1f ms", static_cast<double>(nanoseconds) / 1e6);
    return buffer;
}

doctor_check clock_check(const clock_info& clock) {
    doctor_check check;
    check.name = "clock";
    if (clock.hz == 0) {
        check.status = check_status::fail;
        check.detail = "no clock source advanced";
        return check;
    }
    check.status = check_status::pass;
    check.detail = std::string(clock.name) + " " + frequency_text(clock.hz);
    return check;
}

doctor_check drift_check(const clock_info& clock, const platform_environment& environment,
                         const drift_probe& probe) {
    doctor_check check;
    check.name = "drift";
    if (clock.source != clock_source::tsc) {
        check.status = check_status::not_applicable;
        check.detail = "the selected clock is not the tsc";
        return check;
    }
    if (environment.os == "Windows") {
        check.status = check_status::not_evaluated;
        check.detail = "qpc may be the tsc, so a drift against it proves nothing";
        return check;
    }
    if (environment.clocksource.find("tsc") != std::string::npos) {
        check.status = check_status::not_evaluated;
        check.detail = "the kernel clocksource is " + environment.clocksource +
                       ", so the reference is the tsc";
        return check;
    }
    if (environment.clocksource.empty()) {
        check.status = check_status::not_evaluated;
        check.detail = "the kernel clocksource is unreadable, so the reference is unproven";
        return check;
    }
    if (!probe.measured) {
        check.status = check_status::not_evaluated;
        check.detail = "the drift probe could not run";
        return check;
    }
    check.status = probe.ppm > kPpmTolerance ? check_status::fail : check_status::pass;
    check.detail = ppm_text(probe.ppm) + " over ten windows of 20 ms against " +
                   environment.clocksource;
    return check;
}

doctor_check governor_check(const platform_environment& environment) {
    doctor_check check;
    check.name = "governor";
    if (environment.os == "Windows") {
        check.status = check_status::not_applicable;
        check.detail = "Windows reports a power plan, not a governor";
        return check;
    }
    if (environment.scaling_driver.empty()) {
        check.status = check_status::not_evaluated;
        check.detail = "no cpufreq driver under /sys";
        return check;
    }
    if (environment.governor.empty()) {
        check.status = check_status::not_evaluated;
        check.detail = "the governor is unreadable";
        return check;
    }
    if (!detail::generic_scaling_driver(environment.scaling_driver)) {
        check.status = check_status::not_applicable;
        check.detail = environment.scaling_driver + " does not decide the verdict";
        return check;
    }
    check.status = environment.governor == "performance" ? check_status::pass : check_status::fail;
    check.detail = environment.scaling_driver + " running " + environment.governor;
    return check;
}

doctor_check spread_check() {
    doctor_check check;
    check.name = "spread";
    check.status = check_status::not_evaluated;
    check.detail = "a run of seven produces the spread, and the doctor has no run";
    return check;
}

doctor_check noisy_check(const platform_environment& environment,
                         const environment_observation& observation) {
    doctor_check check;
    check.name = "noisy";
    const bool switches = environment.context_switches_readable;
    const bool cpu_time = observation.cpu_time_measured;
    if (!switches && !cpu_time) {
        check.status = check_status::not_evaluated;
        check.detail = "no involuntary switches and no process cpu time on this platform";
        return check;
    }
    const bool stolen = (switches && environment.involuntary_context_switches > 0) ||
                        (cpu_time && observation.cpu_time_ratio < kCpuTimeRatioFloor);
    check.status = stolen ? check_status::fail : check_status::pass;
    std::string detail;
    if (switches) {
        detail = std::to_string(environment.involuntary_context_switches) +
                 " involuntary context switches";
    }
    if (cpu_time) {
        if (!detail.empty()) detail += ", ";
        detail += "cpu " + percent_text(observation.cpu_time_ratio) + " of wall";
    }
    const std::uint64_t window_ms = environment.wall_ns / 1'000'000;
    if (window_ms != 0) detail += " over " + std::to_string(window_ms) + " ms";
    if (environment.cpu_time_resolution_ns != 0) {
        detail += " (" + resolution_text(environment.cpu_time_resolution_ns) + " resolution)";
    }
    check.detail = detail;
    return check;
}

void pad(std::ostream& out, std::string_view text, std::size_t width) {
    out << text;
    for (std::size_t i = text.size(); i < width; ++i) out << ' ';
}

}  // namespace

doctor_outcome run_doctor() {
    const platform_environment environment = collect_platform_environment();
    const clock_info& clock = patick::clock::init();

    fingerprint_observations observed = observations_of(environment);
    observed.drift_check = drift_check_name(clock, environment);
    drift_probe probe;
    if (observed.drift_check == "independent") {
        probe = measure_drift(selected_clock(), reference());
    }
    if (probe.measured) {
        observed.drift_ppm = probe.ppm;
        observed.drift_measured = true;
    }
    const fingerprint record = build_fingerprint(environment, observed);

    // spread and the effective threshold need the seven runs of a run, which the doctor has not.
    const environment_observation observation = observation_from(record);
    evaluation verdict = evaluate(observation);
    // No clock is a refusal without a reason code: the platform cannot be measured at all.
    if (clock.hz == 0) verdict = {false, reason_code::none, next_action::stop};

    doctor_report document;
    document.fingerprint_value = record;
    document.checks = {clock_check(clock), drift_check(clock, environment, probe),
                       governor_check(environment), spread_check(),
                       noisy_check(environment, observation)};
    document.verdict = verdict;

    doctor_outcome outcome;
    outcome.document = std::move(document);
    outcome.exit_code = verdict.trusted ? 0 : 2;
    return outcome;
}

void write_doctor_text(std::ostream& out, const doctor_report& document) {
    for (const doctor_check& check : document.checks) {
        pad(out, check.name, 12);
        pad(out, check_status_name(check.status), 15);
        out << check.detail << '\n';
    }
    pad(out, "trusted", 12);
    out << (document.verdict.trusted ? "yes" : "no") << '\n';

    const char* reason = reason_code_name(document.verdict.reason);
    if (reason != nullptr) {
        pad(out, "reason", 12);
        out << reason << '\n';
    }
    const char* fix = reason_code_fix(document.verdict.reason);
    if (fix != nullptr) {
        pad(out, "fix", 12);
        out << fix << '\n';
    } else if (!document.verdict.trusted) {
        pad(out, "fix", 12);
        out << "the platform exposes no advancing clock, so no number here is credible\n";
    }
    pad(out, "next", 12);
    out << next_action_name(document.verdict.next) << '\n';
}

}  // namespace patick::tools
