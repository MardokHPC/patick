#pragma once
// The closed set of five reason codes, the fix each one carries, and the next action.

namespace patick {

enum class reason_code {
    none,
    tsc_drift,
    governor_not_performance,
    spread_too_wide,
    baseline_fingerprint_mismatch,
    noisy_neighbor,
};

enum class next_action { stop, fix_environment, recapture_baseline, report_regression, report_pass };

/// The report spelling; null for none, which writes a JSON null.
inline const char* reason_code_name(reason_code code) noexcept {
    switch (code) {
        case reason_code::none: return nullptr;
        case reason_code::tsc_drift: return "TSC_DRIFT";
        case reason_code::governor_not_performance: return "GOVERNOR_NOT_PERFORMANCE";
        case reason_code::spread_too_wide: return "SPREAD_TOO_WIDE";
        case reason_code::baseline_fingerprint_mismatch: return "BASELINE_FINGERPRINT_MISMATCH";
        case reason_code::noisy_neighbor: return "NOISY_NEIGHBOR";
    }
    return nullptr;
}

/// What the user can do about it; null for none.
inline const char* reason_code_fix(reason_code code) noexcept {
    switch (code) {
        case reason_code::none: return nullptr;
        case reason_code::tsc_drift:
            return "the TSC does not advance like the independent reference beyond 100 ppm: check "
                   "with `patick doctor --json` and use bare metal (on Linux try clock source hpet "
                   "to confirm)";
        case reason_code::governor_not_performance: return "sudo cpupower frequency-set -g performance";
        case reason_code::spread_too_wide:
            return "close the processes, pin the run (`taskset -c <cpu>` on Linux, `start /affinity` "
                   "on Windows), use an exclusive runner";
        case reason_code::baseline_fingerprint_mismatch:
            return "recapture the baseline on this machine: `patick run --json -- <bench> > "
                   "baseline.json`";
        case reason_code::noisy_neighbor:
            return "stop the process holding the CPU; isolated core (`isolcpus`/`nohz_full`) or a "
                   "dedicated runner";
    }
    return nullptr;
}

inline const char* next_action_name(next_action action) noexcept {
    switch (action) {
        case next_action::stop: return "stop";
        case next_action::fix_environment: return "fix-environment";
        case next_action::recapture_baseline: return "recapture-baseline";
        case next_action::report_regression: return "report-regression";
        case next_action::report_pass: return "report-pass";
    }
    return "stop";
}

/// The action a report tells the agent to take; `none` means the measurement stands.
inline next_action next_action_for(reason_code code) noexcept {
    switch (code) {
        case reason_code::none: return next_action::report_pass;
        case reason_code::baseline_fingerprint_mismatch: return next_action::recapture_baseline;
        case reason_code::tsc_drift:
        case reason_code::governor_not_performance:
        case reason_code::spread_too_wide:
        case reason_code::noisy_neighbor: return next_action::fix_environment;
    }
    return next_action::report_pass;
}

struct evaluation {
    bool trusted = true;
    reason_code reason = reason_code::none;
    next_action next = next_action::report_pass;

    friend bool operator==(const evaluation&, const evaluation&) = default;
};

}  // namespace patick
