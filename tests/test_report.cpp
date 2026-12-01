// Schema patick/1: the measurement writer and its strict reader, plus the doctor writer.
// No test here asserts a duration: the numbers are synthetic.

#include <gtest/gtest.h>

#include <patick/report.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>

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
    record.hard.virt = patick::virtualization::host_hypervisor;
    record.soft.logical_cpus = 16;
    record.soft.physical_cores = 8;
    record.soft.os_version = "10.0.26100";
    record.soft.reference_source = "qpc";
    record.soft.hypervisor = true;
    record.soft.hypervisor_vendor = "Microsoft Hv";
    record.soft.affinity = "0-15";
    record.soft.priority = "normal";
    record.soft.power_plan_guid = "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c";
    record.soft.reference_hz = 10'000'000ull;
    record.soft.drift_check = "unknown_or_same_source";
    record.soft.tsc_drift_ppm = 12.5;
    record.soft.involuntary_context_switches = 0;  // a real zero has to survive the round trip
    record.soft.cpu_time_ratio = 0.99;
    return record;
}

patick::measurement_report sample_report() {
    patick::measurement_report report;
    report.date = "2026-05-01T10:00:00Z";
    report.label = "parse";
    report.fingerprint_value = sample_fingerprint();

    patick::run_report run;
    run.run = 1;
    run.samples = 1200;
    run.dropped = 3;
    run.zeros = 1;
    run.elapsed_ns = 250'000'000;
    run.min_ns = 8.0;
    run.p10_ns = 9.0;
    run.median_ns = 10.0;
    run.p90_ns = 12.0;
    run.max_ns = 4096.0;
    run.mean_ns = 10.5;
    run.variance_ns = 0.25;
    run.histogram.push_back({8.0, 9.0, 1200});
    run.histogram.push_back({4096.0, 4608.0, 3});
    report.runs.push_back(run);

    report.summary.runs = 1;
    report.summary.samples = 1200;
    report.summary.dropped = 3;
    report.summary.clock_readable = true;
    report.summary.protocol_ok = false;
    report.summary.protocol_field = "max_run_ns";
    report.summary.median_ns = 10.0;
    return report;
}

std::string valid_text() {
    const patick::measurement_report report = sample_report();
    std::ostringstream out;
    EXPECT_EQ(patick::write_measurement(out, report), patick::report_error::none);
    return out.str();
}

std::string replaced(std::string text, std::string_view from, std::string_view to) {
    const std::size_t position = text.find(from);
    EXPECT_NE(position, std::string::npos) << from;
    if (position != std::string::npos) text.replace(position, from.size(), to);
    return text;
}

std::string without(std::string text, std::string_view from) {
    const std::size_t position = text.find(from);
    EXPECT_NE(position, std::string::npos) << from;
    if (position != std::string::npos) text.erase(position, from.size());
    return text;
}

void expect_error(std::string_view text, patick::report_error expected) {
    const patick::measurement_parse_result parsed = patick::parse_measurement(text);
    EXPECT_FALSE(static_cast<bool>(parsed)) << text;
    EXPECT_TRUE(parsed.error == expected) << text;
}

}  // namespace

TEST(Report, WriterThenReaderRoundTripsAFullReport) {
    const patick::measurement_report original = sample_report();
    std::ostringstream out;
    ASSERT_EQ(patick::write_measurement(out, original), patick::report_error::none);

    const std::string text = out.str();
    EXPECT_NE(text.find("\"schema\":\"patick/1\""), std::string::npos);
    EXPECT_NE(text.find("\"kind\":\"measurement\""), std::string::npos);
    EXPECT_NE(text.find("\"protocol_field\":\"max_run_ns\""), std::string::npos);
    EXPECT_NE(text.find("\"histogram\":[{\"from_ns\":8,\"to_ns\":9,\"count\":1200}"),
              std::string::npos);
    EXPECT_NE(text.find("\"involuntary_context_switches\":0"), std::string::npos);

    const patick::measurement_parse_result parsed = patick::parse_measurement(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == original);
}

TEST(Report, AReportWithoutDateAndFingerprintRoundTrips) {
    patick::measurement_report report = sample_report();
    report.date.clear();
    report.fingerprint_value.reset();
    report.summary.protocol_ok = true;
    report.summary.protocol_field.clear();

    std::ostringstream out;
    ASSERT_EQ(patick::write_measurement(out, report), patick::report_error::none);
    const std::string text = out.str();
    EXPECT_NE(text.find("\"date\":null"), std::string::npos);
    EXPECT_NE(text.find("\"fingerprint\":null"), std::string::npos);
    EXPECT_NE(text.find("\"protocol_field\":null"), std::string::npos);

    const patick::measurement_parse_result parsed = patick::parse_measurement(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == report);
    EXPECT_FALSE(parsed.report.fingerprint_value.has_value());
}

TEST(Report, TheSummaryNullsAreWrittenAndReadBack) {
    patick::measurement_report report = sample_report();
    report.summary.spread = 0.05;
    report.summary.spread_measured = true;

    std::ostringstream out;
    ASSERT_EQ(patick::write_measurement(out, report), patick::report_error::none);
    const std::string text = out.str();
    EXPECT_NE(text.find("\"spread\":0.05"), std::string::npos);
    EXPECT_NE(text.find("\"noise_ns\":null"), std::string::npos);
    EXPECT_NE(text.find("\"effective_threshold\":null"), std::string::npos);

    const patick::measurement_parse_result parsed = patick::parse_measurement(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report.summary.spread_measured);
    EXPECT_DOUBLE_EQ(parsed.report.summary.spread, 0.05);
    EXPECT_FALSE(parsed.report.summary.noise_measured);
    EXPECT_FALSE(parsed.report.summary.effective_threshold_measured);
}

TEST(Report, ASchemaThatIsNotPatickOneIsRejected) {
    expect_error(replaced(valid_text(), "\"patick/1\"", "\"patick/2\""),
                 patick::report_error::schema_mismatch);
}

TEST(Report, AKindTheMeasurementReaderDoesNotKnowIsRejected) {
    expect_error(replaced(valid_text(), "\"kind\":\"measurement\"", "\"kind\":\"verdict\""),
                 patick::report_error::kind_mismatch);
    expect_error(replaced(valid_text(), "\"kind\":\"measurement\"", "\"kind\":\"doctor\""),
                 patick::report_error::kind_mismatch);
}

TEST(Report, AnUnknownKeyAtAnyLevelIsRejected) {
    std::string text = valid_text();
    text.insert(1, "\"extra\":1,");
    expect_error(text, patick::report_error::unknown_key);

    expect_error(replaced(valid_text(), "\"threshold\":0.05", "\"threshold\":0.05,\"x\":1"),
                 patick::report_error::unknown_key);
    expect_error(replaced(valid_text(), "\"from_ns\":8", "\"from_ns\":8,\"color\":\"red\""),
                 patick::report_error::unknown_key);
    expect_error(replaced(valid_text(), "\"cpu_vendor\":\"GenuineIntel\"",
                          "\"cpu_vendor\":\"GenuineIntel\",\"brand\":\"x\""),
                 patick::report_error::unknown_key);
}

TEST(Report, AMissingKeyIsRejected) {
    expect_error(without(valid_text(), "\"label\":\"parse\","), patick::report_error::missing_field);
    expect_error(without(valid_text(), "\"date\":\"2026-05-01T10:00:00Z\","),
                 patick::report_error::missing_field);
    expect_error(without(valid_text(), "\"cpu_vendor\":\"GenuineIntel\","),
                 patick::report_error::missing_field);
}

TEST(Report, AWrongTypeIsRejected) {
    expect_error(replaced(valid_text(), "\"label\":\"parse\"", "\"label\":1"),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"samples\":1200", "\"samples\":\"1200\""),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"clock_readable\":true", "\"clock_readable\":null"),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"protocol_ok\":false", "\"protocol_ok\":0"),
                 patick::report_error::wrong_type);
}

TEST(Report, AnInvalidValueIsRejected) {
    expect_error(replaced(valid_text(), "\"samples\":1200", "\"samples\":-1"),
                 patick::report_error::invalid_value);
    expect_error(replaced(valid_text(), "\"run\":1", "\"run\":0.5"),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"virtualization\":\"host_hypervisor\"",
                          "\"virtualization\":\"hypervisor\""),
                 patick::report_error::invalid_value);
}

TEST(Report, AProtocolThatIsNotTheContractIsRejected) {
    expect_error(replaced(valid_text(), "\"threshold\":0.05", "\"threshold\":0.1"),
                 patick::report_error::protocol_not_contract);
    expect_error(replaced(valid_text(), "\"max_spread\":0.02", "\"max_spread\":0.03"),
                 patick::report_error::protocol_not_contract);
    expect_error(replaced(valid_text(), "\"runs\":7", "\"runs\":5"),
                 patick::report_error::protocol_not_contract);
}

TEST(Report, AMalformedDocumentIsAJsonError) {
    expect_error("not json", patick::report_error::json_error);
    expect_error("{\"schema\":", patick::report_error::json_error);
    expect_error("", patick::report_error::json_error);
    expect_error("[]", patick::report_error::wrong_type);
}

TEST(Report, TheWriterRefusesWhatItCannotWriteHonestly) {
    std::ostringstream out;

    patick::measurement_report wrong_protocol = sample_report();
    wrong_protocol.protocol_config.threshold = 0.1;
    EXPECT_TRUE(patick::write_measurement(out, wrong_protocol) ==
                patick::report_error::protocol_not_contract);

    patick::measurement_report no_runs = sample_report();
    no_runs.runs.clear();
    EXPECT_TRUE(patick::write_measurement(out, no_runs) == patick::report_error::invalid_report);

    patick::measurement_report unnamed_field = sample_report();
    unnamed_field.summary.protocol_field.clear();
    EXPECT_TRUE(patick::write_measurement(out, unnamed_field) ==
                patick::report_error::invalid_report);

    patick::measurement_report ok_run_with_field = sample_report();
    ok_run_with_field.summary.protocol_ok = true;
    EXPECT_TRUE(patick::write_measurement(out, ok_run_with_field) ==
                patick::report_error::invalid_report);
}

TEST(Report, TheReaderRejectsWhatTheWriterWouldNotProduce) {
    std::string no_runs = valid_text();
    const std::size_t start = no_runs.find("\"runs\":[");
    const std::size_t end = no_runs.find("],\"summary\"");
    ASSERT_NE(start, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    no_runs.replace(start, end + 1 - start, "\"runs\":[]");
    expect_error(no_runs, patick::report_error::invalid_value);

    expect_error(replaced(valid_text(), "\"protocol_ok\":false", "\"protocol_ok\":true"),
                 patick::report_error::invalid_value);
    expect_error(replaced(valid_text(), "\"protocol_field\":\"max_run_ns\"",
                          "\"protocol_field\":null"),
                 patick::report_error::invalid_value);
}

// A non-finite double is written as null, which the reader then refuses: the writer has to say no.
TEST(Report, TheWriterRefusesANonFiniteDoubleItWouldWriteAsNull) {
    std::ostringstream out;

    patick::measurement_report median = sample_report();
    median.runs[0].median_ns = std::nan("");
    EXPECT_TRUE(patick::write_measurement(out, median) == patick::report_error::invalid_report);

    patick::measurement_report maximum = sample_report();
    maximum.runs[0].max_ns = HUGE_VAL;
    EXPECT_TRUE(patick::write_measurement(out, maximum) == patick::report_error::invalid_report);

    patick::measurement_report summary = sample_report();
    summary.summary.median_ns = -HUGE_VAL;
    EXPECT_TRUE(patick::write_measurement(out, summary) == patick::report_error::invalid_report);
}

TEST(Report, TheWriterRefusesANonFiniteBucketItWouldWrite) {
    std::ostringstream out;

    patick::measurement_report written = sample_report();
    written.runs[0].histogram.push_back({std::nan(""), 9.0, 5});
    EXPECT_TRUE(patick::write_measurement(out, written) == patick::report_error::invalid_report);

    // A bucket with no count is skipped before it reaches the document, so its edges do not matter.
    patick::measurement_report skipped = sample_report();
    skipped.runs[0].histogram.push_back({std::nan(""), HUGE_VAL, 0});
    EXPECT_EQ(patick::write_measurement(out, skipped), patick::report_error::none);
}

TEST(Report, TheWriterRefusesAMeasuredNumberItWouldWriteAsNull) {
    std::ostringstream out;

    patick::measurement_report spread = sample_report();
    spread.summary.spread_measured = true;
    spread.summary.spread = HUGE_VAL;
    EXPECT_TRUE(patick::write_measurement(out, spread) == patick::report_error::invalid_report);

    patick::measurement_report noise = sample_report();
    noise.summary.noise_measured = true;
    noise.summary.noise_ns = std::nan("");
    EXPECT_TRUE(patick::write_measurement(out, noise) == patick::report_error::invalid_report);

    // An unmeasured number is written as null on purpose, so its value is never looked at.
    patick::measurement_report unmeasured = sample_report();
    unmeasured.summary.spread_measured = false;
    unmeasured.summary.spread = HUGE_VAL;
    EXPECT_EQ(patick::write_measurement(out, unmeasured), patick::report_error::none);
}

TEST(Report, TheWriterRefusesACountPastInt64AndKeepsTheLargestOne) {
    std::ostringstream out;

    patick::measurement_report too_large = sample_report();
    too_large.runs[0].elapsed_ns = UINT64_MAX;
    EXPECT_TRUE(patick::write_measurement(out, too_large) == patick::report_error::invalid_report);

    patick::measurement_report bucket = sample_report();
    bucket.runs[0].histogram[0].count = UINT64_MAX;
    EXPECT_TRUE(patick::write_measurement(out, bucket) == patick::report_error::invalid_report);

    std::ostringstream largest;
    patick::measurement_report kept = sample_report();
    kept.runs[0].elapsed_ns = static_cast<std::uint64_t>(INT64_MAX);
    ASSERT_EQ(patick::write_measurement(largest, kept), patick::report_error::none);
    const patick::measurement_parse_result parsed = patick::parse_measurement(largest.str());
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_EQ(parsed.report.runs[0].elapsed_ns, static_cast<std::uint64_t>(INT64_MAX));
}

TEST(Report, TheWriterRefusesAFingerprintItCannotReread) {
    std::ostringstream out;

    patick::measurement_report measurement = sample_report();
    ASSERT_TRUE(measurement.fingerprint_value.has_value());
    measurement.fingerprint_value->soft.tsc_drift_ppm = std::nan("");
    EXPECT_TRUE(patick::write_measurement(out, measurement) == patick::report_error::invalid_report);

    patick::doctor_report doctor;
    doctor.checks = {
        {"clock", patick::check_status::pass, "tsc"},
        {"drift", patick::check_status::pass, "10 ppm"},
        {"governor", patick::check_status::pass, "performance"},
        {"spread", patick::check_status::not_evaluated, "a run produces it"},
        {"noisy", patick::check_status::pass, "0 involuntary context switches"},
    };
    doctor.fingerprint_value = sample_fingerprint();
    doctor.fingerprint_value->soft.cpu_time_ratio = HUGE_VAL;
    EXPECT_TRUE(patick::write_doctor(out, doctor) == patick::report_error::invalid_report);
}

TEST(Report, FromMeasurementBuildsOneRunAndKeepsTheProtocolField) {
    patick::Measurement measurement;
    measurement.label = "parse";
    measurement.samples = 100;
    measurement.dropped = 2;
    measurement.zeros = 1;
    measurement.elapsed_ns = 150'000'000;
    measurement.min_ns = 5.0;
    measurement.p10_ns = 8.0;
    measurement.median_ns = 9.0;
    measurement.p90_ns = 30.0;
    measurement.max_ns = 40.0;
    measurement.mean_ns = 10.0;
    measurement.variance_ns = 1.0;
    measurement.protocol = {patick::protocol_error::max_run_ns};
    measurement.buckets[static_cast<std::size_t>(patick::stats::bucket_index(9))] = 100;

    const patick::measurement_report report = patick::from_measurement(measurement);
    ASSERT_EQ(report.runs.size(), 1u);
    EXPECT_EQ(report.runs[0].run, 1);
    EXPECT_EQ(report.runs[0].samples, 100ull);
    EXPECT_EQ(report.runs[0].dropped, 2ull);
    EXPECT_EQ(report.runs[0].elapsed_ns, 150'000'000ull);
    EXPECT_DOUBLE_EQ(report.runs[0].median_ns, 9.0);

    ASSERT_EQ(report.runs[0].histogram.size(), 1u);
    const int index = patick::stats::bucket_index(9);
    EXPECT_DOUBLE_EQ(report.runs[0].histogram[0].from_ns, patick::stats::bucket_edge(index));
    EXPECT_DOUBLE_EQ(report.runs[0].histogram[0].to_ns, patick::stats::bucket_edge(index + 1));
    EXPECT_EQ(report.runs[0].histogram[0].count, 100ull);

    EXPECT_TRUE(report.date.empty());
    EXPECT_FALSE(report.fingerprint_value.has_value());
    EXPECT_EQ(report.label, "parse");
    EXPECT_FALSE(report.summary.protocol_ok);
    EXPECT_EQ(report.summary.protocol_field, "max_run_ns");
    EXPECT_EQ(report.summary.runs, 1);
    EXPECT_EQ(report.summary.samples, 100ull);

    std::ostringstream out;
    ASSERT_EQ(patick::write_measurement(out, report), patick::report_error::none);
    const patick::measurement_parse_result parsed = patick::parse_measurement(out.str());
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == report);
}

TEST(Report, FromMeasurementWithADateAndAFingerprintCompletesTheDocument) {
    patick::Measurement measurement;
    measurement.label = "baseline";
    measurement.samples = 100;
    measurement.median_ns = 9.0;

    const patick::measurement_report report =
        patick::from_measurement(measurement, "2026-05-01T10:00:00Z", sample_fingerprint());
    EXPECT_EQ(report.date, "2026-05-01T10:00:00Z");
    ASSERT_TRUE(report.fingerprint_value.has_value());
    EXPECT_TRUE(*report.fingerprint_value == sample_fingerprint());
    EXPECT_TRUE(report.summary.protocol_ok);
    EXPECT_TRUE(report.summary.protocol_field.empty());
}

TEST(Doctor, TheWriterNamesItsKindAndItsFiveChecks) {
    patick::doctor_report doctor;
    doctor.date = "2026-05-01T10:00:00Z";
    doctor.fingerprint_value = sample_fingerprint();
    doctor.checks = {
        {"clock", patick::check_status::pass, "tsc 2.592 GHz calibrated against qpc"},
        {"drift", patick::check_status::not_evaluated, "qpc may be tsc based"},
        {"governor", patick::check_status::not_applicable, "Windows reports a power plan"},
        {"spread", patick::check_status::not_evaluated, "a run produces it"},
        {"noisy", patick::check_status::pass, "0 involuntary context switches"},
    };
    doctor.verdict = {true, patick::reason_code::none,
                      patick::next_action_for(patick::reason_code::none)};

    std::ostringstream out;
    ASSERT_EQ(patick::write_doctor(out, doctor), patick::report_error::none);
    const std::string text = out.str();
    EXPECT_NE(text.find("\"schema\":\"patick/1\""), std::string::npos);
    EXPECT_NE(text.find("\"kind\":\"doctor\""), std::string::npos);
    EXPECT_NE(text.find("\"trusted\":true"), std::string::npos);
    EXPECT_NE(text.find("\"reason_code\":null"), std::string::npos);
    EXPECT_NE(text.find("\"fix\":null"), std::string::npos);
    EXPECT_NE(text.find("\"next_action\":\"report-pass\""), std::string::npos);
    EXPECT_NE(text.find("\"status\":\"not_evaluated\""), std::string::npos);

    const patick::json::parse_result parsed = patick::json::parse(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    const patick::json::value* checks = patick::json::member(parsed.document, "checks");
    ASSERT_NE(checks, nullptr);
    EXPECT_EQ(checks->items().size(), 5u);
}

TEST(Doctor, ARefusalCarriesTheReasonTheFixAndTheAction) {
    patick::doctor_report doctor;
    doctor.checks = {
        {"clock", patick::check_status::pass, "tsc"},
        {"drift", patick::check_status::fail, "1400 ppm against qpc"},
        {"governor", patick::check_status::not_applicable, "Windows"},
        {"spread", patick::check_status::not_evaluated, "a run produces it"},
        {"noisy", patick::check_status::pass, "0 involuntary context switches"},
    };
    doctor.verdict = {false, patick::reason_code::tsc_drift,
                      patick::next_action_for(patick::reason_code::tsc_drift)};

    std::ostringstream out;
    ASSERT_EQ(patick::write_doctor(out, doctor), patick::report_error::none);
    const std::string text = out.str();
    EXPECT_NE(text.find("\"trusted\":false"), std::string::npos);
    EXPECT_NE(text.find("\"reason_code\":\"TSC_DRIFT\""), std::string::npos);
    EXPECT_NE(text.find("\"next_action\":\"fix-environment\""), std::string::npos);
    EXPECT_EQ(text.find("\"fix\":null"), std::string::npos) << "a refusal always says what to do";
}

// The one refusal with no reason code has no useful action: the machine cannot be measured.
TEST(Doctor, ARefusalWithoutAClockStops) {
    patick::doctor_report doctor;
    doctor.checks = {
        {"clock", patick::check_status::fail, "no clock source advanced"},
        {"drift", patick::check_status::not_evaluated, "no clock"},
        {"governor", patick::check_status::not_evaluated, "no clock"},
        {"spread", patick::check_status::not_evaluated, "no clock"},
        {"noisy", patick::check_status::not_evaluated, "no clock"},
    };
    doctor.verdict = {false, patick::reason_code::none, patick::next_action::stop};

    std::ostringstream out;
    ASSERT_EQ(patick::write_doctor(out, doctor), patick::report_error::none);
    const std::string text = out.str();
    EXPECT_NE(text.find("\"trusted\":false"), std::string::npos);
    EXPECT_NE(text.find("\"reason_code\":null"), std::string::npos);
    EXPECT_NE(text.find("\"fix\":null"), std::string::npos);
    EXPECT_NE(text.find("\"next_action\":\"stop\""), std::string::npos);
}

TEST(Doctor, TheWriterRefusesAnActionTheReasonDoesNotImply) {
    const auto doctor_with = [](bool trusted, patick::reason_code reason, patick::next_action next) {
        patick::doctor_report doctor;
        doctor.checks = {
            {"clock", patick::check_status::pass, "tsc"},
            {"drift", patick::check_status::pass, "10 ppm"},
            {"governor", patick::check_status::pass, "performance"},
            {"spread", patick::check_status::not_evaluated, "a run produces it"},
            {"noisy", patick::check_status::pass, "0 involuntary context switches"},
        };
        doctor.verdict = {trusted, reason, next};
        return doctor;
    };
    std::ostringstream out;

    // A drift refuses with fix-environment, not with stop.
    EXPECT_TRUE(patick::write_doctor(out, doctor_with(false, patick::reason_code::tsc_drift,
                                                      patick::next_action::stop)) ==
                patick::report_error::invalid_report);
    // A mismatch asks for the baseline again, not for an environment fix.
    EXPECT_TRUE(patick::write_doctor(out, doctor_with(false,
                                                      patick::reason_code::baseline_fingerprint_mismatch,
                                                      patick::next_action::fix_environment)) ==
                patick::report_error::invalid_report);
    // A trusted document passes and cannot stop.
    EXPECT_TRUE(patick::write_doctor(out, doctor_with(true, patick::reason_code::none,
                                                      patick::next_action::stop)) ==
                patick::report_error::invalid_report);
    // The refusal without a reason code is the only one that stops, and it must.
    EXPECT_EQ(patick::write_doctor(out, doctor_with(false, patick::reason_code::none,
                                                    patick::next_action::report_pass)),
              patick::report_error::invalid_report);
    EXPECT_EQ(patick::write_doctor(out, doctor_with(false, patick::reason_code::none,
                                                    patick::next_action::stop)),
              patick::report_error::none);
}

TEST(Doctor, TheWriterRefusesWhatIsNotTheSchema) {
    patick::doctor_report four_checks;
    four_checks.checks = {
        {"clock", patick::check_status::pass, ""},
        {"drift", patick::check_status::pass, ""},
        {"governor", patick::check_status::pass, ""},
        {"spread", patick::check_status::pass, ""},
    };
    std::ostringstream out;
    EXPECT_TRUE(patick::write_doctor(out, four_checks) == patick::report_error::invalid_report);

    patick::doctor_report wrong_order;
    wrong_order.checks = {
        {"drift", patick::check_status::pass, ""},
        {"clock", patick::check_status::pass, ""},
        {"governor", patick::check_status::pass, ""},
        {"spread", patick::check_status::pass, ""},
        {"noisy", patick::check_status::pass, ""},
    };
    EXPECT_TRUE(patick::write_doctor(out, wrong_order) == patick::report_error::invalid_report);

    patick::doctor_report trusted_with_a_reason;
    trusted_with_a_reason.checks = {
        {"clock", patick::check_status::pass, ""},
        {"drift", patick::check_status::fail, ""},
        {"governor", patick::check_status::pass, ""},
        {"spread", patick::check_status::pass, ""},
        {"noisy", patick::check_status::pass, ""},
    };
    trusted_with_a_reason.verdict = {true, patick::reason_code::noisy_neighbor,
                                     patick::next_action::report_pass};
    EXPECT_TRUE(patick::write_doctor(out, trusted_with_a_reason) ==
                patick::report_error::invalid_report);
}
