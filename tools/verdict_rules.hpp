#pragma once
// The verdict rules: pure, no OS call, no clock, so a test can drive every branch.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <patick/fingerprint.hpp>
#include <patick/protocol.hpp>
#include <patick/report.hpp>
#include <patick/verdict.hpp>
#include <patick/verdict_report.hpp>

#include "evaluate.hpp"

namespace patick::tools {

namespace detail {

/// Twice a ceiling: a zero median has no ratio, and the refusal has to stay finite.
inline constexpr double kUnresolvable = 2.0;

/// The middle of an ascending vector; the mean of the two middles for an even count.
inline double middle_of(const std::vector<double>& ascending) {
    if (ascending.empty()) return 0.0;
    const std::size_t half = ascending.size() / 2;
    if (ascending.size() % 2 != 0) return ascending[half];
    return (ascending[half - 1] + ascending[half]) / 2.0;
}

/// The run medians in ascending order: the truth of a document is its runs, not its summary.
inline std::vector<double> run_medians(const measurement_report& report) {
    std::vector<double> medians;
    medians.reserve(report.runs.size());
    for (const run_report& run : report.runs) medians.push_back(run.median_ns);
    std::sort(medians.begin(), medians.end());
    return medians;
}

}  // namespace detail

struct verdict_outcome {
    evaluation env;  // trusted/reason/next; a regression asks for report-regression
    verdict_kind kind = verdict_kind::baseline;
    int exit_code = 0;
    bool baseline_present = false;
    baseline_block baseline;
    bool delta_measured = false;
    double delta_ns = 0.0, delta_ratio = 0.0;
    double current_median_ns = 0.0, current_spread = 0.0;
    bool spread_measured = false, threshold_measured = false;
    double noise_ns = 0.0, effective_threshold = 0.0;
};

/// The fingerprint's soft fields as the observation evaluate reads: same code for run and compare.
inline environment_observation observation_from(const fingerprint& record) {
    environment_observation observation;
    observation.drift_measured = record.soft.tsc_drift_ppm >= 0.0;
    observation.drift_ppm = record.soft.tsc_drift_ppm < 0.0 ? 0.0 : record.soft.tsc_drift_ppm;
    observation.drift_check = record.soft.drift_check;
    observation.governor_visible =
        !record.soft.scaling_driver.empty() && !record.soft.governor.empty();
    observation.scaling_driver = record.soft.scaling_driver;
    observation.governor = record.soft.governor;
    observation.cpu_time_measured = record.soft.cpu_time_ratio >= 0.0;
    observation.cpu_time_ratio = record.soft.cpu_time_ratio;
    observation.involuntary_context_switches = record.soft.involuntary_context_switches;
    return observation;
}

/// The protocol's per-run floor; a document can carry `protocol_ok` and still hold a one-sample run.
inline const char* run_protocol_field(const measurement_report& report) {
    const protocol contract = protocol::defaults();
    for (const run_report& run : report.runs) {
        if (run.samples < contract.min_samples) return "min_samples";
        if (run.elapsed_ns < contract.min_run_ns) return "min_run_ns";
        if (run.elapsed_ns > contract.max_run_ns) return "max_run_ns";
    }
    return "";
}

/// Drift, governor, spread, noisy, fingerprint, medians; it never throws and never mutates.
inline verdict_outcome judge(const measurement_report& current,
                             const measurement_report* baseline) {
    verdict_outcome outcome;
    // A baseline without runs is not one; the reader refuses it and a division has to be safe.
    const measurement_report* reference =
        baseline != nullptr && !baseline->runs.empty() ? baseline : nullptr;

    const std::vector<double> medians = detail::run_medians(current);
    outcome.current_median_ns = detail::middle_of(medians);
    outcome.spread_measured = medians.size() >= 2;
    if (outcome.spread_measured) {
        outcome.current_spread =
            medians.front() > 0.0
                ? medians.back() / medians.front() - 1.0
                : detail::kUnresolvable * protocol::defaults().max_spread;
    }

    // The noise is the widest band inside a run or between the run medians.
    for (const run_report& run : current.runs) {
        outcome.noise_ns = std::max(outcome.noise_ns, run.p90_ns - run.p10_ns);
    }
    if (!medians.empty()) {
        outcome.noise_ns = std::max(outcome.noise_ns, medians.back() - medians.front());
    }

    double baseline_median = 0.0;
    if (reference != nullptr) {
        baseline_median = detail::middle_of(detail::run_medians(*reference));
        outcome.baseline_present = true;
        outcome.baseline.label = reference->label;
        outcome.baseline.date = reference->date;
        outcome.baseline.median_ns = baseline_median;
        outcome.threshold_measured = true;
        outcome.effective_threshold =
            baseline_median > 0.0
                ? std::max(protocol::defaults().threshold, 3.0 * outcome.noise_ns / baseline_median)
                : detail::kUnresolvable * kEffectiveThresholdCeiling;
    }

    environment_observation observation;
    if (current.fingerprint_value) observation = observation_from(*current.fingerprint_value);
    // The count sums seven children and includes their execs: the CPU time is the supervisor's gate.
    observation.involuntary_context_switches = UINT64_MAX;
    observation.spread_measured = outcome.spread_measured;
    observation.spread = outcome.current_spread;
    observation.threshold_measured = outcome.threshold_measured;
    observation.effective_threshold = outcome.effective_threshold;
    outcome.env = evaluate(observation);
    if (!outcome.env.trusted) {
        outcome.kind = verdict_kind::suspect;
        outcome.exit_code = 2;
        return outcome;
    }

    if (reference == nullptr) {
        outcome.kind = verdict_kind::baseline;
        outcome.exit_code = 0;
        return outcome;
    }

    // Without a fingerprint on either side the machine cannot be certified against a baseline.
    if (!current.fingerprint_value || !reference->fingerprint_value) {
        outcome.env = detail::refusal(reason_code::baseline_fingerprint_mismatch);
        outcome.kind = verdict_kind::suspect;
        outcome.exit_code = 2;
        return outcome;
    }
    const evaluation match =
        compare_fingerprints(*reference->fingerprint_value, *current.fingerprint_value);
    if (!match.trusted) {
        outcome.env = match;
        outcome.kind = verdict_kind::suspect;
        outcome.exit_code = 2;
        return outcome;
    }

    const double delta = outcome.current_median_ns - baseline_median;
    outcome.delta_measured = true;
    outcome.delta_ns = delta;
    outcome.delta_ratio = delta / baseline_median;  // a zero baseline was refused just above
    // An improvement past the same threshold is still a pass; the numbers say which direction.
    if (delta > outcome.effective_threshold * baseline_median) {
        outcome.kind = verdict_kind::regression;
        outcome.exit_code = 1;
        outcome.env.next = next_action::report_regression;
    } else {
        outcome.kind = verdict_kind::pass;
        outcome.exit_code = 0;
        outcome.env.next = next_action::report_pass;
    }
    return outcome;
}

}  // namespace patick::tools
