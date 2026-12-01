// The verdict rules: baseline, pass, regression, improvement, every refusal, the run arithmetic.
// No OS call, no clock, no duration: the documents are synthetic.

#include <gtest/gtest.h>

#include "verdict_rules.hpp"

#include <cstdint>
#include <initializer_list>

namespace tools = patick::tools;

namespace {

patick::fingerprint clean_fingerprint() {
    patick::fingerprint record;
    record.hard.cpu_vendor = "GenuineIntel";
    record.hard.cpu_family = 6;
    record.hard.cpu_model = 154;
    record.hard.cpu_stepping = 1;
    record.hard.arch = "x86_64";
    record.hard.os = "Windows";
    record.hard.clock_source = "tsc";
    record.hard.tsc_hz = 2'592'000'000ull;
    record.hard.virt = patick::virtualization::none;
    record.soft.drift_check = "independent";
    record.soft.tsc_drift_ppm = 10.0;
    record.soft.involuntary_context_switches = 0;
    return record;
}

/// One run per median; the summary's median is a deliberate lie, `judge` must not read it.
patick::measurement_report document_with(std::initializer_list<double> medians,
                                         double band_ns = 1.0) {
    patick::measurement_report report;
    report.label = "parse";
    report.fingerprint_value = clean_fingerprint();
    for (const double median : medians) {
        patick::run_report run;
        run.run = static_cast<std::int32_t>(report.runs.size()) + 1;
        run.samples = 500;
        run.elapsed_ns = 150'000'000;
        run.min_ns = median - band_ns;
        run.p10_ns = median - band_ns;
        run.median_ns = median;
        run.p90_ns = median + band_ns;
        run.max_ns = median + band_ns;
        run.mean_ns = median;
        report.runs.push_back(run);
    }
    report.summary.runs = static_cast<std::int32_t>(report.runs.size());
    report.summary.samples = 500 * report.runs.size();
    report.summary.median_ns = 1.0;
    return report;
}

}  // namespace

TEST(VerdictRules, ACleanRunWithoutABaselineIsItselfTheBaseline) {
    const patick::measurement_report current = document_with({1000.0, 1000.0, 1000.0});
    const tools::verdict_outcome outcome = tools::judge(current, nullptr);

    EXPECT_TRUE(outcome.kind == patick::verdict_kind::baseline);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_TRUE(outcome.env.trusted);
    EXPECT_TRUE(outcome.env.next == patick::next_action::report_pass);
    EXPECT_FALSE(outcome.baseline_present);
    EXPECT_FALSE(outcome.delta_measured);
    EXPECT_FALSE(outcome.threshold_measured);
    EXPECT_TRUE(outcome.spread_measured);
    EXPECT_DOUBLE_EQ(outcome.current_median_ns, 1000.0);
    EXPECT_DOUBLE_EQ(outcome.current_spread, 0.0);
    EXPECT_DOUBLE_EQ(outcome.noise_ns, 2.0);
}

TEST(VerdictRules, TheMedianIsTheMedianOfTheRunMedians) {
    const tools::verdict_outcome even = tools::judge(document_with({1000.0, 1002.0}), nullptr);
    EXPECT_DOUBLE_EQ(even.current_median_ns, 1001.0);
    EXPECT_NEAR(even.current_spread, 0.002, 1e-12);

    const tools::verdict_outcome odd = tools::judge(document_with({10.0, 30.0, 20.0}), nullptr);
    EXPECT_DOUBLE_EQ(odd.current_median_ns, 20.0);
}

TEST(VerdictRules, APassWithinTheThreshold) {
    const patick::measurement_report baseline = document_with({1000.0, 1000.0, 1000.0});
    const patick::measurement_report current = document_with({1040.0, 1040.0, 1040.0});
    const tools::verdict_outcome outcome = tools::judge(current, &baseline);

    EXPECT_TRUE(outcome.kind == patick::verdict_kind::pass);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_TRUE(outcome.env.trusted);
    EXPECT_TRUE(outcome.env.next == patick::next_action::report_pass);
    EXPECT_TRUE(outcome.baseline_present);
    EXPECT_TRUE(outcome.delta_measured);
    EXPECT_DOUBLE_EQ(outcome.delta_ns, 40.0);
    EXPECT_NEAR(outcome.delta_ratio, 0.04, 1e-12);
    EXPECT_TRUE(outcome.threshold_measured);
    EXPECT_DOUBLE_EQ(outcome.effective_threshold, 0.05);
    EXPECT_DOUBLE_EQ(outcome.baseline.median_ns, 1000.0);
    EXPECT_DOUBLE_EQ(outcome.current_median_ns, 1040.0);
}

TEST(VerdictRules, ARegressionPastTheThresholdAsksForReportRegression) {
    const patick::measurement_report baseline = document_with({1000.0});
    const patick::measurement_report current = document_with({1060.0});
    const tools::verdict_outcome outcome = tools::judge(current, &baseline);

    EXPECT_TRUE(outcome.kind == patick::verdict_kind::regression);
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_TRUE(outcome.env.trusted);
    EXPECT_TRUE(outcome.env.next == patick::next_action::report_regression);
    EXPECT_DOUBLE_EQ(outcome.delta_ns, 60.0);
    EXPECT_NEAR(outcome.delta_ratio, 0.06, 1e-12);

    // The threshold is strict: exactly at it the run still passes.
    const tools::verdict_outcome at_the_edge = tools::judge(document_with({1050.0}), &baseline);
    EXPECT_TRUE(at_the_edge.kind == patick::verdict_kind::pass);
    EXPECT_DOUBLE_EQ(at_the_edge.delta_ns, 50.0);
}

TEST(VerdictRules, AnImprovementPastTheThresholdIsStillAPass) {
    const patick::measurement_report baseline = document_with({1000.0});
    const tools::verdict_outcome outcome = tools::judge(document_with({940.0}), &baseline);

    EXPECT_TRUE(outcome.kind == patick::verdict_kind::pass);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_DOUBLE_EQ(outcome.delta_ns, -60.0);
    EXPECT_NEAR(outcome.delta_ratio, -0.06, 1e-12);
}

TEST(VerdictRules, AFingerprintMismatchRefusesBeforeTheMedians) {
    const patick::measurement_report baseline = document_with({1000.0});
    patick::measurement_report current = document_with({1000.0});
    current.fingerprint_value->hard.cpu_model = 155;

    const tools::verdict_outcome outcome = tools::judge(current, &baseline);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::suspect);
    EXPECT_EQ(outcome.exit_code, 2);
    EXPECT_FALSE(outcome.env.trusted);
    EXPECT_TRUE(outcome.env.reason == patick::reason_code::baseline_fingerprint_mismatch);
    EXPECT_TRUE(outcome.env.next == patick::next_action::recapture_baseline);
    EXPECT_TRUE(outcome.baseline_present);
    EXPECT_FALSE(outcome.delta_measured) << "a refused comparison is not a delta";
}

TEST(VerdictRules, ASuspectRunWithoutABaselineStaysASuspect) {
    patick::measurement_report current = document_with({1000.0});
    // The supervisor's gate is the CPU share: a neighbour took a fifth of the window.
    current.fingerprint_value->soft.cpu_time_ratio = 0.80;

    const tools::verdict_outcome outcome = tools::judge(current, nullptr);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::suspect);
    EXPECT_EQ(outcome.exit_code, 2);
    EXPECT_TRUE(outcome.env.reason == patick::reason_code::noisy_neighbor);
    EXPECT_FALSE(outcome.baseline_present);
    EXPECT_FALSE(outcome.delta_measured);
}

TEST(VerdictRules, AChildsSwitchCountIsRecordedAndNotGated) {
    // Seven execs in the sum: on a quiet Linux VM the children still collect a switch or two.
    patick::measurement_report current = document_with({1000.0});
    current.fingerprint_value->soft.involuntary_context_switches = 3;
    current.fingerprint_value->soft.cpu_time_ratio = 1.0;
    EXPECT_TRUE(tools::judge(current, nullptr).kind == patick::verdict_kind::baseline);

    // Without a ratio the switch count is all there is, and it is not evidence of lost CPU.
    current.fingerprint_value->soft.cpu_time_ratio = -1.0;
    EXPECT_TRUE(tools::judge(current, nullptr).env.trusted);
}

TEST(VerdictRules, AOneSampleRunIsNotTheProtocol) {
    const patick::measurement_report good = document_with({1000.0, 1000.0});
    EXPECT_STREQ(tools::run_protocol_field(good), "");

    patick::measurement_report short_of_samples = document_with({1000.0, 1000.0});
    short_of_samples.runs.front().samples = 10;
    EXPECT_STREQ(tools::run_protocol_field(short_of_samples), "min_samples");

    patick::measurement_report too_quick = document_with({1000.0, 1000.0});
    too_quick.runs.back().elapsed_ns = 50'000'000;
    EXPECT_STREQ(tools::run_protocol_field(too_quick), "min_run_ns");

    patick::measurement_report too_slow = document_with({1000.0, 1000.0});
    too_slow.runs.front().elapsed_ns = 3'000'000'000;
    EXPECT_STREQ(tools::run_protocol_field(too_slow), "max_run_ns");
}

TEST(VerdictRules, TheSpreadComesFromTheRunsNotFromTheSummary) {
    patick::measurement_report current = document_with({1000.0, 1000.0, 1030.0});
    current.summary.spread = 0.0;
    current.summary.spread_measured = true;  // the summary says the runs agree, the runs do not

    const tools::verdict_outcome outcome = tools::judge(current, nullptr);
    EXPECT_TRUE(outcome.spread_measured);
    EXPECT_NEAR(outcome.current_spread, 0.03, 1e-12);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::suspect);
    EXPECT_TRUE(outcome.env.reason == patick::reason_code::spread_too_wide);
    EXPECT_TRUE(outcome.env.next == patick::next_action::fix_environment);
}

TEST(VerdictRules, TheEffectiveThresholdWidensWithTheNoise) {
    const patick::measurement_report baseline = document_with({1000.0, 1000.0, 1000.0});
    // A band of 10 ns per side is 20 ns of noise: 3 * 20 / 1000 widens the 5% threshold to 6%.
    const patick::measurement_report inside = document_with({1055.0, 1055.0, 1055.0}, 10.0);
    const tools::verdict_outcome widened = tools::judge(inside, &baseline);
    EXPECT_DOUBLE_EQ(widened.noise_ns, 20.0);
    EXPECT_DOUBLE_EQ(widened.effective_threshold, 0.06);
    EXPECT_TRUE(widened.kind == patick::verdict_kind::pass) << "5.5% fits in a 6% threshold";

    const patick::measurement_report beyond = document_with({1065.0, 1065.0, 1065.0}, 10.0);
    EXPECT_TRUE(tools::judge(beyond, &baseline).kind == patick::verdict_kind::regression);
}

TEST(VerdictRules, PastTwentyPercentTheMachineCannotResolveTheRun) {
    const patick::measurement_report baseline = document_with({1000.0});

    const tools::verdict_outcome under = tools::judge(document_with({1000.0}, 32.0), &baseline);
    EXPECT_NEAR(under.effective_threshold, 0.192, 1e-12);
    EXPECT_TRUE(under.env.trusted);

    const tools::verdict_outcome over = tools::judge(document_with({1000.0}, 34.0), &baseline);
    EXPECT_TRUE(over.kind == patick::verdict_kind::suspect);
    EXPECT_EQ(over.exit_code, 2);
    EXPECT_TRUE(over.env.reason == patick::reason_code::spread_too_wide);
    EXPECT_TRUE(over.threshold_measured);
    EXPECT_TRUE(over.effective_threshold > 0.20);
}

TEST(VerdictRules, AZeroBaselineMedianCannotBeResolved) {
    const patick::measurement_report baseline = document_with({0.0});
    const tools::verdict_outcome outcome = tools::judge(document_with({0.0}), &baseline);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::suspect);
    EXPECT_TRUE(outcome.env.reason == patick::reason_code::spread_too_wide);
    EXPECT_FALSE(outcome.delta_measured);
}

TEST(VerdictRules, AOneRunDocumentHasNoSpread) {
    const patick::measurement_report baseline = document_with({1000.0});
    const tools::verdict_outcome outcome = tools::judge(document_with({1040.0}), &baseline);
    EXPECT_FALSE(outcome.spread_measured);
    EXPECT_DOUBLE_EQ(outcome.current_spread, 0.0);
    EXPECT_TRUE(outcome.env.trusted);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::pass);
}

TEST(VerdictRules, TheBaselineBlockTakesItsMedianFromTheBaselineRuns) {
    patick::measurement_report baseline = document_with({1000.0, 1004.0});
    baseline.label = "parse";
    baseline.date = "2026-11-30T09:00:00Z";
    baseline.summary.median_ns = 9999.0;  // the runs are the truth here too

    const tools::verdict_outcome outcome = tools::judge(document_with({1010.0}), &baseline);
    EXPECT_TRUE(outcome.baseline_present);
    EXPECT_DOUBLE_EQ(outcome.baseline.median_ns, 1002.0);
    EXPECT_EQ(outcome.baseline.label, "parse");
    EXPECT_EQ(outcome.baseline.date, "2026-11-30T09:00:00Z");
    EXPECT_DOUBLE_EQ(outcome.delta_ns, 8.0);
}

TEST(VerdictRules, TheOrderIsDriftGovernorSpreadNoisyFingerprint) {
    const patick::measurement_report baseline = document_with({1000.0});
    patick::measurement_report everything = document_with({1000.0, 1030.0});
    everything.fingerprint_value->soft.drift_check = "independent";
    everything.fingerprint_value->soft.tsc_drift_ppm = 500.0;
    everything.fingerprint_value->soft.scaling_driver = "acpi-cpufreq";
    everything.fingerprint_value->soft.governor = "powersave";
    everything.fingerprint_value->soft.involuntary_context_switches = 3;
    everything.fingerprint_value->soft.cpu_time_ratio = 0.80;
    everything.fingerprint_value->hard.cpu_model = 155;

    EXPECT_TRUE(tools::judge(everything, &baseline).env.reason == patick::reason_code::tsc_drift);

    everything.fingerprint_value->soft.tsc_drift_ppm = 10.0;
    EXPECT_TRUE(tools::judge(everything, &baseline).env.reason ==
                patick::reason_code::governor_not_performance);

    everything.fingerprint_value->soft.governor = "performance";
    EXPECT_TRUE(tools::judge(everything, &baseline).env.reason ==
                patick::reason_code::spread_too_wide);

    everything.runs = document_with({1000.0, 1000.0}).runs;
    EXPECT_TRUE(tools::judge(everything, &baseline).env.reason ==
                patick::reason_code::noisy_neighbor);

    everything.fingerprint_value->soft.cpu_time_ratio = -1.0;
    EXPECT_TRUE(tools::judge(everything, &baseline).env.reason ==
                patick::reason_code::baseline_fingerprint_mismatch);

    everything.fingerprint_value->hard.cpu_model = 154;
    const tools::verdict_outcome settled = tools::judge(everything, &baseline);
    EXPECT_TRUE(settled.kind == patick::verdict_kind::pass);
    EXPECT_TRUE(settled.env.trusted);
}

TEST(VerdictRules, ObservationFromReadsEverySoftField) {
    patick::fingerprint record = clean_fingerprint();
    record.soft.scaling_driver = "acpi-cpufreq";
    record.soft.governor = "powersave";
    record.soft.tsc_drift_ppm = 150.0;
    record.soft.cpu_time_ratio = 0.9;
    record.soft.involuntary_context_switches = 7;

    const tools::environment_observation observation = tools::observation_from(record);
    EXPECT_TRUE(observation.drift_measured);
    EXPECT_DOUBLE_EQ(observation.drift_ppm, 150.0);
    EXPECT_EQ(observation.drift_check, "independent");
    EXPECT_TRUE(observation.governor_visible);
    EXPECT_EQ(observation.scaling_driver, "acpi-cpufreq");
    EXPECT_EQ(observation.governor, "powersave");
    EXPECT_TRUE(observation.cpu_time_measured);
    EXPECT_DOUBLE_EQ(observation.cpu_time_ratio, 0.9);
    EXPECT_EQ(observation.involuntary_context_switches, 7ull);
    EXPECT_FALSE(observation.spread_measured) << "the runs supply the spread";
    EXPECT_FALSE(observation.threshold_measured);

    // The unknown sentinels stay unmeasured: nobody observed them.
    patick::fingerprint unknown = clean_fingerprint();
    unknown.soft.tsc_drift_ppm = -1.0;
    unknown.soft.cpu_time_ratio = -1.0;
    unknown.soft.involuntary_context_switches = UINT64_MAX;
    const tools::environment_observation bare = tools::observation_from(unknown);
    EXPECT_FALSE(bare.drift_measured);
    EXPECT_FALSE(bare.cpu_time_measured);
    EXPECT_FALSE(bare.governor_visible);
    EXPECT_EQ(bare.involuntary_context_switches, UINT64_MAX);
}

TEST(VerdictRules, EveryDriftCheckValueReachesTheSameRule) {
    struct row {
        const char* check;
        bool refuses;
    };
    const row table[] = {{"independent", true},
                         {"same_source", false},
                         {"unknown_or_same_source", false},
                         {"not_applicable", false},
                         {"", false}};
    const patick::measurement_report baseline = document_with({1000.0});
    for (const row& entry : table) {
        patick::measurement_report current = document_with({1000.0});
        current.fingerprint_value->soft.drift_check = entry.check;
        current.fingerprint_value->soft.tsc_drift_ppm = 150.0;
        const tools::verdict_outcome outcome = tools::judge(current, &baseline);
        EXPECT_EQ(!outcome.env.trusted, entry.refuses) << entry.check;
        if (entry.refuses) {
            EXPECT_TRUE(outcome.env.reason == patick::reason_code::tsc_drift) << entry.check;
        } else {
            EXPECT_TRUE(outcome.kind == patick::verdict_kind::pass) << entry.check;
        }
    }

    // A drift nobody measured is not a drift, whatever the check says.
    patick::measurement_report unmeasured = document_with({1000.0});
    unmeasured.fingerprint_value->soft.drift_check = "independent";
    unmeasured.fingerprint_value->soft.tsc_drift_ppm = -1.0;
    EXPECT_TRUE(tools::judge(unmeasured, &baseline).env.trusted);
}

TEST(VerdictRules, AMissingFingerprintCannotBeCertified) {
    const patick::measurement_report baseline = document_with({1000.0});

    patick::measurement_report current = document_with({1000.0});
    current.fingerprint_value.reset();
    const tools::verdict_outcome outcome = tools::judge(current, &baseline);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::suspect);
    EXPECT_TRUE(outcome.env.reason == patick::reason_code::baseline_fingerprint_mismatch);
    EXPECT_TRUE(outcome.env.next == patick::next_action::recapture_baseline);

    patick::measurement_report bare_baseline = document_with({1000.0});
    bare_baseline.fingerprint_value.reset();
    EXPECT_TRUE(tools::judge(document_with({1000.0}), &bare_baseline).kind ==
                patick::verdict_kind::suspect);
}

TEST(VerdictRules, ABaselineWithoutRunsIsNotAComparison) {
    const patick::measurement_report empty;
    const tools::verdict_outcome outcome = tools::judge(document_with({1000.0}), &empty);
    EXPECT_TRUE(outcome.kind == patick::verdict_kind::baseline);
    EXPECT_FALSE(outcome.baseline_present);
    EXPECT_FALSE(outcome.threshold_measured);
}
