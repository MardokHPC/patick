// Schema patick/1: the verdict document, its writer and its strict reader.
// No test here asserts a duration: the numbers are synthetic.

#include <gtest/gtest.h>

#include <patick/verdict_report.hpp>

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
    record.hard.virt = patick::virtualization::none;
    record.soft.logical_cpus = 16;
    record.soft.drift_check = "independent";
    record.soft.tsc_drift_ppm = 10.0;
    record.soft.involuntary_context_switches = 0;
    return record;
}

/// Two runs and nothing else: the nested document is a full patick/1 measurement.
patick::measurement_report sample_measurement() {
    patick::measurement_report report;
    report.date = "2026-12-01T14:30:00Z";
    report.label = "parse";
    report.fingerprint_value = sample_fingerprint();
    for (std::int32_t index = 1; index <= 2; ++index) {
        patick::run_report run;
        run.run = index;
        run.samples = 1200;
        run.elapsed_ns = 250'000'000;
        run.min_ns = 990.0;
        run.p10_ns = 995.0;
        run.median_ns = 1000.0 + static_cast<double>(index);
        run.p90_ns = 1010.0;
        run.max_ns = 1024.0;
        run.mean_ns = 1005.0;
        run.histogram.push_back({1000.0, 1008.0, 1200});
        report.runs.push_back(run);
    }
    report.summary.runs = 2;
    report.summary.samples = 2400;
    report.summary.median_ns = 1001.5;
    report.summary.spread = 0.001;
    report.summary.spread_measured = true;
    return report;
}

patick::verdict_report sample_pass() {
    patick::verdict_report report;
    report.date = "2026-12-01T14:35:20Z";
    report.verdict = patick::verdict_kind::pass;
    report.next_present = true;
    report.next = patick::next_action::report_pass;
    report.baseline = patick::baseline_block{"baseline-parse", "2026-11-30T09:00:00Z", 1000.0};
    report.measurement = sample_measurement();
    report.delta_ns = 1.5;
    report.delta_measured = true;
    report.delta_ratio = 0.0015;
    report.ratio_measured = true;
    return report;
}

patick::verdict_report sample_suspect(patick::reason_code reason) {
    patick::verdict_report report;
    report.date = "2026-12-01T14:35:20Z";
    report.verdict = patick::verdict_kind::suspect;
    report.reason = reason;
    report.next_present = true;
    report.next = patick::next_action_for(reason);
    report.measurement = sample_measurement();
    return report;
}

patick::verdict_report sample_baseline_document() {
    patick::verdict_report report;
    report.date = "2026-12-01T14:35:20Z";
    report.verdict = patick::verdict_kind::baseline;
    report.next_present = true;
    report.next = patick::next_action::report_pass;
    report.measurement = sample_measurement();
    return report;
}

patick::verdict_report sample_error() {
    patick::verdict_report report;
    report.date = "2026-12-01T14:35:20Z";
    report.error = patick::error_code::usage;
    return report;
}

std::string text_of(const patick::verdict_report& report) {
    std::ostringstream out;
    EXPECT_EQ(patick::write_verdict(out, report), patick::report_error::none);
    return out.str();
}

std::string valid_text() { return text_of(sample_pass()); }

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

/// The baseline block cut out, the deltas left in place: the reader has to refuse.
std::string without_baseline(std::string text) {
    const std::size_t start = text.find("\"baseline\":");
    const std::size_t end = text.find(",\"measurement\":");
    EXPECT_NE(start, std::string::npos);
    EXPECT_NE(end, std::string::npos);
    if (start == std::string::npos || end == std::string::npos) return text;
    text.replace(start, end - start, "\"baseline\":null");
    return text;
}

void expect_error(std::string_view text, patick::report_error expected) {
    const patick::verdict_parse_result parsed = patick::parse_verdict(text);
    EXPECT_FALSE(static_cast<bool>(parsed)) << text;
    EXPECT_TRUE(parsed.error == expected) << text;
}

}  // namespace

TEST(VerdictReport, WriterThenReaderRoundTripsAPassDocument) {
    const patick::verdict_report original = sample_pass();
    const std::string text = text_of(original);
    EXPECT_NE(text.find("\"schema\":\"patick/1\",\"kind\":\"verdict\""), std::string::npos);
    EXPECT_NE(text.find("\"verdict\":\"pass\""), std::string::npos);
    EXPECT_NE(text.find("\"error_code\":null"), std::string::npos);
    EXPECT_NE(text.find("\"reason_code\":null"), std::string::npos);
    EXPECT_NE(text.find("\"fix\":null"), std::string::npos);
    EXPECT_NE(text.find("\"next_action\":\"report-pass\""), std::string::npos);
    EXPECT_NE(text.find("\"baseline\":{\"label\":\"baseline-parse\",\"date\":\"2026-11-30T09:00:00Z\","
                        "\"median_ns\":1000}"),
              std::string::npos);
    EXPECT_NE(text.find("\"measurement\":{\"schema\":\"patick/1\",\"kind\":\"measurement\""),
              std::string::npos);
    EXPECT_NE(text.find("\"delta_ns\":1.5"), std::string::npos);
    EXPECT_NE(text.find("\"delta_ratio\":0.0015"), std::string::npos);

    const patick::verdict_parse_result parsed = patick::parse_verdict(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == original);
}

TEST(VerdictReport, ABaselineDocumentCarriesNoBaselineBlock) {
    const patick::verdict_report original = sample_baseline_document();
    const std::string text = text_of(original);
    EXPECT_NE(text.find("\"verdict\":\"baseline\""), std::string::npos);
    EXPECT_NE(text.find("\"baseline\":null"), std::string::npos);
    EXPECT_NE(text.find("\"delta_ns\":null"), std::string::npos);
    EXPECT_NE(text.find("\"delta_ratio\":null"), std::string::npos);

    const patick::verdict_parse_result parsed = patick::parse_verdict(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == original);
}

TEST(VerdictReport, AnErrorDocumentCarriesACodeAndNoVerdict) {
    const patick::verdict_report original = sample_error();
    const std::string text = text_of(original);
    EXPECT_NE(text.find("\"verdict\":null"), std::string::npos);
    EXPECT_NE(text.find("\"error_code\":\"USAGE\""), std::string::npos);
    EXPECT_NE(text.find("\"measurement\":null"), std::string::npos);
    EXPECT_NE(text.find("\"next_action\":null"), std::string::npos);

    const patick::verdict_parse_result parsed = patick::parse_verdict(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == original);
    EXPECT_FALSE(parsed.report.verdict.has_value());
    EXPECT_FALSE(parsed.report.measurement.has_value());
}

TEST(VerdictReport, ASuspectDocumentKeepsItsBaselineAndItsFix) {
    patick::verdict_report original = sample_suspect(patick::reason_code::noisy_neighbor);
    original.baseline = patick::baseline_block{"baseline-parse", "", 1000.0};
    const std::string text = text_of(original);
    EXPECT_NE(text.find("\"reason_code\":\"NOISY_NEIGHBOR\""), std::string::npos);
    EXPECT_NE(text.find(patick::reason_code_fix(patick::reason_code::noisy_neighbor)),
              std::string::npos);
    EXPECT_EQ(text.find("\"fix\":null"), std::string::npos) << "a refusal always says what to do";
    EXPECT_NE(text.find("\"next_action\":\"fix-environment\""), std::string::npos);
    EXPECT_NE(text.find("\"baseline\":{\"label\":\"baseline-parse\",\"date\":null,\"median_ns\":1000}"),
              std::string::npos);
    EXPECT_NE(text.find("\"delta_ns\":null"), std::string::npos);

    const patick::verdict_parse_result parsed = patick::parse_verdict(text);
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.report == original);
}

TEST(VerdictReport, EveryNameThisSchemaSpellsHasItsInverse) {
    const patick::verdict_kind kinds[] = {patick::verdict_kind::pass,
                                          patick::verdict_kind::regression,
                                          patick::verdict_kind::suspect,
                                          patick::verdict_kind::baseline};
    for (const patick::verdict_kind kind : kinds) {
        const char* name = patick::verdict_kind_name(kind);
        ASSERT_NE(name, nullptr);
        patick::verdict_kind parsed = patick::verdict_kind::pass;
        EXPECT_TRUE(patick::verdict_kind_from_name(name, parsed)) << name;
        EXPECT_TRUE(parsed == kind) << name;
    }
    EXPECT_TRUE(patick::error_code_name(patick::error_code::none) == nullptr);
    patick::verdict_kind unknown = patick::verdict_kind::pass;
    EXPECT_FALSE(patick::verdict_kind_from_name("slower", unknown)) << "no invented kind";
}

TEST(VerdictReport, EveryErrorCodeRoundTripsThroughTheReader) {
    const patick::error_code codes[] = {patick::error_code::protocol_mismatch,
                                        patick::error_code::protocol_violation,
                                        patick::error_code::benchmark_output_invalid,
                                        patick::error_code::baseline_unreadable,
                                        patick::error_code::usage};
    for (const patick::error_code code : codes) {
        patick::verdict_report report = sample_error();
        report.error = code;
        const std::string text = text_of(report);
        EXPECT_NE(text.find(patick::error_code_name(code)), std::string::npos);
        const patick::verdict_parse_result parsed = patick::parse_verdict(text);
        ASSERT_TRUE(static_cast<bool>(parsed)) << patick::error_code_name(code);
        EXPECT_TRUE(parsed.report.error == code);
    }
}

TEST(VerdictReport, ASchemaOrKindThatIsNotTheSchemaIsRejected) {
    expect_error(replaced(valid_text(), "\"patick/1\"", "\"patick/2\""),
                 patick::report_error::schema_mismatch);
    expect_error(replaced(valid_text(), "\"kind\":\"verdict\"", "\"kind\":\"measurement\""),
                 patick::report_error::kind_mismatch);
    expect_error(replaced(valid_text(), "\"kind\":\"verdict\"", "\"kind\":\"doctor\""),
                 patick::report_error::kind_mismatch);

    // The nested document has its own schema and kind, read by the same code.
    expect_error(replaced(valid_text(), "\"kind\":\"measurement\"", "\"kind\":\"verdict\""),
                 patick::report_error::kind_mismatch);
    std::string nested = valid_text();
    const std::size_t first = nested.find("\"patick/1\"");
    const std::size_t second = nested.find("\"patick/1\"", first + 1);
    ASSERT_NE(second, std::string::npos);
    nested.replace(second, 10, "\"patick/2\"");
    expect_error(nested, patick::report_error::schema_mismatch);
}

TEST(VerdictReport, AReasonCodeOnlyComesWithASuspectVerdict) {
    const std::string suspect = text_of(sample_suspect(patick::reason_code::tsc_drift));

    // A pass cannot carry a reason code.
    expect_error(replaced(suspect, "\"verdict\":\"suspect\"", "\"verdict\":\"pass\""),
                 patick::report_error::invalid_value);

    // A suspect cannot come without one, and the fix leaves with it.
    std::string silent = replaced(suspect, "\"reason_code\":\"TSC_DRIFT\"", "\"reason_code\":null");
    silent = replaced(silent, patick::reason_code_fix(patick::reason_code::tsc_drift), "");
    expect_error(silent, patick::report_error::invalid_value);
}

TEST(VerdictReport, TheFixIsTheReasonCodeSentenceNotAFreeString) {
    const std::string text = text_of(sample_suspect(patick::reason_code::noisy_neighbor));
    expect_error(replaced(text, patick::reason_code_fix(patick::reason_code::noisy_neighbor),
                          "close the window"),
                 patick::report_error::invalid_value);
}

TEST(VerdictReport, ADeltaNeedsABaselineAndAComparison) {
    const std::string text = without_baseline(valid_text());
    EXPECT_NE(text.find("\"delta_ns\":1.5"), std::string::npos) << "the delta is still there";
    expect_error(text, patick::report_error::invalid_value);
}

TEST(VerdictReport, ABaselineVerdictCarriesNoBaselineBlock) {
    expect_error(replaced(text_of(sample_baseline_document()), "\"baseline\":null",
                          "\"baseline\":{\"label\":\"parse\",\"date\":null,\"median_ns\":1000}"),
                 patick::report_error::invalid_value);
}

TEST(VerdictReport, ANullNextActionOnlyComesWithAnErrorCode) {
    expect_error(replaced(valid_text(), "\"next_action\":\"report-pass\"", "\"next_action\":null"),
                 patick::report_error::invalid_value);
    expect_error(replaced(text_of(sample_baseline_document()), "\"next_action\":\"report-pass\"",
                          "\"next_action\":null"),
                 patick::report_error::invalid_value);
}

TEST(VerdictReport, AnUnknownKeyAtAnyLevelIsRejected) {
    std::string text = valid_text();
    text.insert(1, "\"extra\":1,");
    expect_error(text, patick::report_error::unknown_key);

    expect_error(replaced(valid_text(), "\"median_ns\":1000}", "\"median_ns\":1000,\"spread\":1}"),
                 patick::report_error::unknown_key);
    expect_error(replaced(valid_text(), "\"label\":\"parse\"",
                          "\"label\":\"parse\",\"color\":\"red\""),
                 patick::report_error::unknown_key);
}

TEST(VerdictReport, AMissingKeyIsRejected) {
    expect_error(without(valid_text(), "\"schema\":\"patick/1\","),
                 patick::report_error::missing_field);
    expect_error(without(valid_text(), "\"verdict\":\"pass\","),
                 patick::report_error::missing_field);
    expect_error(without(valid_text(), "\"delta_ns\":1.5,"), patick::report_error::missing_field);
    expect_error(without(valid_text(), "\"label\":\"parse\","),
                 patick::report_error::missing_field);
}

TEST(VerdictReport, AWrongTypeIsRejected) {
    expect_error(replaced(valid_text(), "\"verdict\":\"pass\"", "\"verdict\":1"),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"error_code\":null", "\"error_code\":0"),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"delta_ns\":1.5", "\"delta_ns\":\"1.5\""),
                 patick::report_error::wrong_type);
    expect_error(replaced(valid_text(), "\"median_ns\":1000", "\"median_ns\":\"1000\""),
                 patick::report_error::wrong_type);
}

TEST(VerdictReport, AnInvalidNameOrAMalformedDocumentIsRejected) {
    expect_error(replaced(valid_text(), "\"verdict\":\"pass\"", "\"verdict\":\"slower\""),
                 patick::report_error::invalid_value);
    expect_error(replaced(valid_text(), "\"next_action\":\"report-pass\"",
                          "\"next_action\":\"ignore\""),
                 patick::report_error::invalid_value);
    expect_error(replaced(text_of(sample_error()), "\"USAGE\"", "\"usage\""),
                 patick::report_error::invalid_value);

    expect_error("not json", patick::report_error::json_error);
    expect_error("{\"schema\":", patick::report_error::json_error);
    expect_error("", patick::report_error::json_error);
    expect_error("[]", patick::report_error::wrong_type);
}

TEST(VerdictReport, TheWriterRefusesWhatTheReaderWouldNotRead) {
    std::ostringstream out;
    const auto refused = [&out](const patick::verdict_report& report) {
        return patick::write_verdict(out, report) == patick::report_error::invalid_report;
    };

    patick::verdict_report no_measurement = sample_pass();
    no_measurement.measurement.reset();
    EXPECT_TRUE(refused(no_measurement)) << "a verdict without its measurement";

    patick::verdict_report error_with_verdict = sample_error();
    error_with_verdict.verdict = patick::verdict_kind::pass;
    EXPECT_TRUE(refused(error_with_verdict));

    patick::verdict_report error_with_measurement = sample_error();
    error_with_measurement.measurement = sample_measurement();
    EXPECT_TRUE(refused(error_with_measurement));

    EXPECT_TRUE(refused(sample_suspect(patick::reason_code::none))) << "a suspect without a reason";

    patick::verdict_report pass_with_reason = sample_pass();
    pass_with_reason.reason = patick::reason_code::tsc_drift;
    EXPECT_TRUE(refused(pass_with_reason));

    patick::verdict_report silent = sample_pass();
    silent.next_present = false;
    EXPECT_TRUE(refused(silent));

    // The action must follow the verdict: a pass that asks for a regression sends the agent to the wrong job.
    patick::verdict_report wrong_action = sample_pass();
    wrong_action.next = patick::next_action::report_regression;
    EXPECT_TRUE(refused(wrong_action));
    expect_error(replaced(valid_text(), "\"next_action\":\"report-pass\"",
                          "\"next_action\":\"report-regression\""),
                 patick::report_error::invalid_value);

    patick::verdict_report wrong_fix = sample_suspect(patick::reason_code::spread_too_wide);
    wrong_fix.next = patick::next_action::recapture_baseline;
    EXPECT_TRUE(refused(wrong_fix));

    patick::verdict_report baseline_with_block = sample_baseline_document();
    baseline_with_block.baseline = patick::baseline_block{"parse", "", 1000.0};
    EXPECT_TRUE(refused(baseline_with_block));

    patick::verdict_report pass_without_baseline = sample_pass();
    pass_without_baseline.baseline.reset();
    EXPECT_TRUE(refused(pass_without_baseline));

    patick::verdict_report pass_without_delta = sample_pass();
    pass_without_delta.delta_measured = false;
    EXPECT_TRUE(refused(pass_without_delta));

    patick::verdict_report pass_with_one_delta = sample_pass();
    pass_with_one_delta.ratio_measured = false;
    EXPECT_TRUE(refused(pass_with_one_delta));

    patick::verdict_report suspect_with_delta = sample_suspect(patick::reason_code::tsc_drift);
    suspect_with_delta.delta_ns = 10.0;
    suspect_with_delta.delta_measured = true;
    suspect_with_delta.delta_ratio = 0.01;
    suspect_with_delta.ratio_measured = true;
    EXPECT_TRUE(refused(suspect_with_delta));

    // An error document carries no action: an agent must not act on a machine over a command typo.
    patick::verdict_report error_with_action = sample_error();
    error_with_action.next_present = true;
    error_with_action.next = patick::next_action::stop;
    EXPECT_TRUE(refused(error_with_action));

    // And the reader refuses it too, so the writer and the reader agree on the same document.
    const std::string acting = text_of(sample_error());
    expect_error(replaced(acting, "\"next_action\":null", "\"next_action\":\"stop\""),
                 patick::report_error::invalid_value);
}

TEST(VerdictReport, TheWriterRefusesANonFiniteNumberItWouldWriteAsNull) {
    std::ostringstream out;

    patick::verdict_report delta = sample_pass();
    delta.delta_ns = std::nan("");
    EXPECT_TRUE(patick::write_verdict(out, delta) == patick::report_error::invalid_report);

    patick::verdict_report ratio = sample_pass();
    ratio.delta_ratio = HUGE_VAL;
    EXPECT_TRUE(patick::write_verdict(out, ratio) == patick::report_error::invalid_report);

    patick::verdict_report baseline = sample_pass();
    ASSERT_TRUE(baseline.baseline.has_value());
    baseline.baseline->median_ns = -HUGE_VAL;
    EXPECT_TRUE(patick::write_verdict(out, baseline) == patick::report_error::invalid_report);

    // A number the document does not write is never looked at.
    patick::verdict_report unmeasured = sample_baseline_document();
    unmeasured.delta_ns = HUGE_VAL;
    unmeasured.delta_ratio = std::nan("");
    EXPECT_EQ(patick::write_verdict(out, unmeasured), patick::report_error::none);
}

TEST(VerdictReport, TheWriterRefusesAMeasurementItCouldNotWrite) {
    std::ostringstream out;

    patick::verdict_report counts = sample_pass();
    counts.measurement->runs[0].elapsed_ns = UINT64_MAX;
    EXPECT_TRUE(patick::write_verdict(out, counts) == patick::report_error::invalid_report);

    patick::verdict_report no_runs = sample_pass();
    no_runs.measurement->runs.clear();
    EXPECT_TRUE(patick::write_verdict(out, no_runs) == patick::report_error::invalid_report);

    patick::verdict_report protocol = sample_pass();
    protocol.measurement->protocol_config.threshold = 0.1;
    EXPECT_TRUE(patick::write_verdict(out, protocol) ==
                patick::report_error::protocol_not_contract);

    patick::verdict_report field = sample_pass();
    field.measurement->summary.protocol_ok = false;
    EXPECT_TRUE(patick::write_verdict(out, field) == patick::report_error::invalid_report);
}
