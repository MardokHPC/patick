// The verdict rules: every branch of evaluate, compare_fingerprints and the drift formula.
// No OS call, no clock, no duration.

#include <gtest/gtest.h>

#include "evaluate.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace tools = patick::tools;

namespace {

patick::fingerprint sample_fingerprint() {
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
    return record;
}

/// Every observation measured and every one of them benign.
tools::environment_observation clean_observation() {
    tools::environment_observation observation;
    observation.drift_measured = true;
    observation.drift_ppm = 10.0;
    observation.drift_check = "independent";
    observation.governor_visible = true;
    observation.scaling_driver = "acpi-cpufreq";
    observation.governor = "performance";
    observation.cpu_time_measured = true;
    observation.cpu_time_ratio = 0.99;
    observation.involuntary_context_switches = 0;
    observation.spread_measured = true;
    observation.spread = 0.01;
    observation.threshold_measured = true;
    observation.effective_threshold = 0.05;
    return observation;
}

bool refused_with(const patick::evaluation& result, patick::reason_code reason,
                  patick::next_action next) {
    return !result.trusted && result.reason == reason && result.next == next;
}

/// Ten windows with the given extremes around a mean of one.
std::vector<double> ratios_with_extremes(double low_ppm, double high_ppm) {
    std::vector<double> ratios(8, 1.0);
    ratios.push_back(1.0 + high_ppm * 1e-6);
    ratios.push_back(1.0 + low_ppm * 1e-6);
    return ratios;
}

}  // namespace

TEST(Evaluate, ACleanMachineIsTrustedAndPasses) {
    const patick::evaluation result = tools::evaluate(clean_observation());
    EXPECT_TRUE(result.trusted);
    EXPECT_TRUE(result.reason == patick::reason_code::none);
    EXPECT_TRUE(result.next == patick::next_action::report_pass);
}

TEST(Evaluate, EveryReasonCodeTellsTheAgentWhatToDo) {
    struct row {
        patick::reason_code code;
        patick::next_action next;
    };
    const row table[] = {
        {patick::reason_code::none, patick::next_action::report_pass},
        {patick::reason_code::tsc_drift, patick::next_action::fix_environment},
        {patick::reason_code::governor_not_performance, patick::next_action::fix_environment},
        {patick::reason_code::spread_too_wide, patick::next_action::fix_environment},
        {patick::reason_code::baseline_fingerprint_mismatch,
         patick::next_action::recapture_baseline},
        {patick::reason_code::noisy_neighbor, patick::next_action::fix_environment},
    };
    for (std::size_t i = 0; i < std::size(table); ++i) {
        EXPECT_TRUE(patick::next_action_for(table[i].code) == table[i].next) << "row " << i;
    }
}

TEST(Evaluate, DriftPastTheToleranceRefuses) {
    tools::environment_observation observed = clean_observation();
    observed.drift_ppm = 101.0;
    EXPECT_TRUE(refused_with(tools::evaluate(observed), patick::reason_code::tsc_drift,
                             patick::next_action::fix_environment));

    observed.drift_ppm = 100.0;
    EXPECT_TRUE(tools::evaluate(observed).trusted) << "exactly at the tolerance";
}

TEST(Evaluate, OnlyAnIndependentReferenceCanRefuseForDrift) {
    const char* checks[] = {"same_source", "unknown_or_same_source", "not_applicable", ""};
    for (const char* check : checks) {
        tools::environment_observation observed = clean_observation();
        observed.drift_check = check;
        observed.drift_ppm = 5000.0;
        EXPECT_TRUE(tools::evaluate(observed).trusted) << check;
    }
}

TEST(Evaluate, AnUnmeasuredDriftDoesNotRefuse) {
    tools::environment_observation observed = clean_observation();
    observed.drift_measured = false;
    observed.drift_ppm = 5000.0;
    EXPECT_TRUE(tools::evaluate(observed).trusted);
}

TEST(Evaluate, AGenericDriverOutsidePerformanceRefuses) {
    tools::environment_observation observed = clean_observation();
    observed.scaling_driver = "acpi-cpufreq";
    observed.governor = "powersave";
    EXPECT_TRUE(refused_with(tools::evaluate(observed),
                             patick::reason_code::governor_not_performance,
                             patick::next_action::fix_environment));

    observed.scaling_driver = "intel_cpufreq";
    observed.governor = "schedutil";
    EXPECT_TRUE(refused_with(tools::evaluate(observed),
                             patick::reason_code::governor_not_performance,
                             patick::next_action::fix_environment));
}

TEST(Evaluate, IntelPstateNeverDecides) {
    tools::environment_observation observed = clean_observation();
    observed.scaling_driver = "intel_pstate";
    observed.governor = "powersave";
    EXPECT_TRUE(tools::evaluate(observed).trusted);
}

TEST(Evaluate, AnInvisibleOrUnreadableGovernorIsNotEvidence) {
    tools::environment_observation invisible = clean_observation();
    invisible.governor_visible = false;
    invisible.scaling_driver = "acpi-cpufreq";
    invisible.governor = "powersave";
    EXPECT_TRUE(tools::evaluate(invisible).trusted);

    tools::environment_observation unreadable = clean_observation();
    unreadable.scaling_driver = "acpi-cpufreq";
    unreadable.governor.clear();
    EXPECT_TRUE(tools::evaluate(unreadable).trusted) << "an empty governor is unknown";
}

TEST(Evaluate, SpreadOrAThresholdPastTheCeilingRefuses) {
    tools::environment_observation wide = clean_observation();
    wide.spread = 0.021;
    EXPECT_TRUE(refused_with(tools::evaluate(wide), patick::reason_code::spread_too_wide,
                             patick::next_action::fix_environment));

    tools::environment_observation coarse = clean_observation();
    coarse.effective_threshold = 0.21;
    EXPECT_TRUE(refused_with(tools::evaluate(coarse), patick::reason_code::spread_too_wide,
                             patick::next_action::fix_environment));

    tools::environment_observation at_the_edge = clean_observation();
    at_the_edge.spread = 0.02;
    at_the_edge.effective_threshold = 0.20;
    EXPECT_TRUE(tools::evaluate(at_the_edge).trusted) << "both are inclusive";

    tools::environment_observation unmeasured = clean_observation();
    unmeasured.spread_measured = false;
    unmeasured.spread = 0.5;
    unmeasured.threshold_measured = false;
    unmeasured.effective_threshold = 0.5;
    EXPECT_TRUE(tools::evaluate(unmeasured).trusted);
}

TEST(Evaluate, AStolenCpuRefuses) {
    tools::environment_observation switched = clean_observation();
    switched.involuntary_context_switches = 3;
    EXPECT_TRUE(refused_with(tools::evaluate(switched), patick::reason_code::noisy_neighbor,
                             patick::next_action::fix_environment));

    tools::environment_observation unreadable = clean_observation();
    unreadable.involuntary_context_switches = UINT64_MAX;
    EXPECT_TRUE(tools::evaluate(unreadable).trusted) << "no counter is not a busy machine";

    tools::environment_observation starved = clean_observation();
    starved.cpu_time_ratio = 0.94;
    EXPECT_TRUE(refused_with(tools::evaluate(starved), patick::reason_code::noisy_neighbor,
                             patick::next_action::fix_environment));

    starved.cpu_time_ratio = 0.95;
    EXPECT_TRUE(tools::evaluate(starved).trusted) << "the floor is inclusive";

    starved.cpu_time_measured = false;
    starved.cpu_time_ratio = 0.1;
    EXPECT_TRUE(tools::evaluate(starved).trusted) << "an unmeasured ratio says nothing";
}

TEST(Evaluate, PrecedenceIsDriftThenGovernorThenSpreadThenNoisy) {
    tools::environment_observation everything = clean_observation();
    everything.drift_ppm = 500.0;
    everything.governor = "powersave";
    everything.spread = 0.5;
    everything.involuntary_context_switches = 7;
    EXPECT_TRUE(refused_with(tools::evaluate(everything), patick::reason_code::tsc_drift,
                             patick::next_action::fix_environment));

    everything.drift_ppm = 10.0;
    EXPECT_TRUE(refused_with(tools::evaluate(everything),
                             patick::reason_code::governor_not_performance,
                             patick::next_action::fix_environment));

    everything.governor = "performance";
    EXPECT_TRUE(refused_with(tools::evaluate(everything), patick::reason_code::spread_too_wide,
                             patick::next_action::fix_environment));

    everything.spread = 0.0;
    EXPECT_TRUE(refused_with(tools::evaluate(everything), patick::reason_code::noisy_neighbor,
                             patick::next_action::fix_environment));
}

TEST(Drift, TenIdenticalWindowsHaveNoSpread) {
    EXPECT_DOUBLE_EQ(tools::drift_ppm(std::vector<double>(10, 1.2345)), 0.0);
}

// The spread is the whole band over the mean, so the extremes sit half a tolerance out.
TEST(Drift, ExtremesOfHundredPpmAroundTheMeanAreTwoHundredPartsWide) {
    EXPECT_NEAR(tools::drift_ppm(ratios_with_extremes(-100.0, 100.0)), 200.0, 1e-9);
    EXPECT_NEAR(tools::drift_ppm(ratios_with_extremes(-50.0, 50.0)), 100.0, 1e-9);
}

TEST(Drift, OneWindowOrAZeroMeanIsNotAMeasurement) {
    EXPECT_EQ(tools::drift_ppm({}), -1.0);
    EXPECT_EQ(tools::drift_ppm({1.0}), -1.0);
    EXPECT_EQ(tools::drift_ppm({0.0, 0.0}), -1.0);
}

TEST(Compare, TheSameFingerprintMatches) {
    const patick::fingerprint record = sample_fingerprint();
    const patick::evaluation result = tools::compare_fingerprints(record, record);
    EXPECT_TRUE(result.trusted);
    EXPECT_TRUE(result.next == patick::next_action::report_pass);
}

TEST(Compare, SoftFieldsDoNotRefuseOnTheirOwn) {
    const patick::fingerprint baseline = sample_fingerprint();
    patick::fingerprint current = baseline;
    current.soft.governor = "powersave";
    current.soft.tsc_drift_ppm = 900.0;
    current.soft.logical_cpus = 64;
    EXPECT_TRUE(tools::compare_fingerprints(baseline, current).trusted);
}

TEST(Compare, EveryHardFieldIsCompared) {
    const patick::fingerprint baseline = sample_fingerprint();
    const auto mismatches = [&baseline](void (*mutate)(patick::fingerprint&)) {
        patick::fingerprint current = baseline;
        mutate(current);
        const patick::evaluation result = tools::compare_fingerprints(baseline, current);
        return !result.trusted &&
               result.reason == patick::reason_code::baseline_fingerprint_mismatch &&
               result.next == patick::next_action::recapture_baseline;
    };

    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.cpu_vendor = "AuthenticAMD"; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.cpu_family = 0x19; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.cpu_model = 155; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.cpu_stepping = 2; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.arch = "aarch64"; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.os = "Linux"; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.clock_source = "qpc"; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.virt = patick::virtualization::guest; }));
    EXPECT_TRUE(mismatches([](patick::fingerprint& f) { f.hard.tsc_hz += 1'000'000; }));
}

TEST(Compare, TheTscRateToleranceIsOneHundredPpm) {
    const patick::fingerprint baseline = sample_fingerprint();

    patick::fingerprint at_the_edge = baseline;
    at_the_edge.hard.tsc_hz = baseline.hard.tsc_hz + baseline.hard.tsc_hz / 10'000;
    EXPECT_TRUE(tools::compare_fingerprints(baseline, at_the_edge).trusted)
        << "exactly 100 ppm still matches";

    patick::fingerprint past_the_edge = baseline;
    past_the_edge.hard.tsc_hz = baseline.hard.tsc_hz + baseline.hard.tsc_hz / 10'000 + 1;
    EXPECT_FALSE(tools::compare_fingerprints(baseline, past_the_edge).trusted);
}

TEST(Compare, TwoZeroTscRatesMatchAndOneZeroDoesNot) {
    patick::fingerprint zero = sample_fingerprint();
    zero.hard.tsc_hz = 0;
    EXPECT_TRUE(tools::compare_fingerprints(zero, zero).trusted);

    const patick::fingerprint measured = sample_fingerprint();
    EXPECT_FALSE(tools::compare_fingerprints(measured, zero).trusted);
    EXPECT_FALSE(tools::compare_fingerprints(zero, measured).trusted);
}
