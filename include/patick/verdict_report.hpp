#pragma once
// Schema patick/1: the verdict document (writer and strict reader) that carries one measurement.

#include <cstddef>
#include <initializer_list>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

#include <patick/json.hpp>
#include <patick/report.hpp>
#include <patick/verdict.hpp>

namespace patick {

inline constexpr std::string_view kVerdictKind = "verdict";

enum class verdict_kind { pass, regression, suspect, baseline };

inline const char* verdict_kind_name(verdict_kind kind) noexcept {
    switch (kind) {
        case verdict_kind::pass: return "pass";
        case verdict_kind::regression: return "regression";
        case verdict_kind::suspect: return "suspect";
        case verdict_kind::baseline: return "baseline";
    }
    return "suspect";
}

inline bool verdict_kind_from_name(std::string_view name, verdict_kind& out) noexcept {
    if (name == "pass") {
        out = verdict_kind::pass;
        return true;
    }
    if (name == "regression") {
        out = verdict_kind::regression;
        return true;
    }
    if (name == "suspect") {
        out = verdict_kind::suspect;
        return true;
    }
    if (name == "baseline") {
        out = verdict_kind::baseline;
        return true;
    }
    return false;
}

/// The closed set of command and configuration errors; only exit 3 carries one.
enum class error_code {
    none,
    protocol_mismatch,
    protocol_violation,
    benchmark_output_invalid,
    baseline_unreadable,
    usage,
};

/// The report spelling; null for none, which writes a JSON null.
inline const char* error_code_name(error_code code) noexcept {
    switch (code) {
        case error_code::none: return nullptr;
        case error_code::protocol_mismatch: return "PROTOCOL_MISMATCH";
        case error_code::protocol_violation: return "PROTOCOL_VIOLATION";
        case error_code::benchmark_output_invalid: return "BENCHMARK_OUTPUT_INVALID";
        case error_code::baseline_unreadable: return "BASELINE_UNREADABLE";
        case error_code::usage: return "USAGE";
    }
    return nullptr;
}

struct baseline_block {
    std::string label;
    std::string date;  // empty writes null
    double median_ns = 0.0;

    friend bool operator==(const baseline_block&, const baseline_block&) = default;
};

struct verdict_report {
    std::string date;                     // empty writes null
    std::optional<verdict_kind> verdict;  // absent writes null (error document)
    error_code error = error_code::none;
    reason_code reason = reason_code::none;  // fix derived, not stored
    bool next_present = false;               // absent writes null
    next_action next = next_action::report_pass;
    std::optional<baseline_block> baseline;
    std::optional<measurement_report> measurement;  // absent writes null
    double delta_ns = 0.0;
    bool delta_measured = false;
    double delta_ratio = 0.0;
    bool ratio_measured = false;

    friend bool operator==(const verdict_report&, const verdict_report&) = default;
};

namespace detail {

/// The reader's inverse of a name table: the set is closed, so a loop cannot drift from it.
inline bool error_code_from_name(std::string_view name, error_code& out) noexcept {
    for (int value = static_cast<int>(error_code::none);
         value <= static_cast<int>(error_code::usage); ++value) {
        const error_code candidate = static_cast<error_code>(value);
        const char* spelled = error_code_name(candidate);
        if (spelled != nullptr && name == spelled) {
            out = candidate;
            return true;
        }
    }
    return false;
}

inline bool reason_code_from_name(std::string_view name, reason_code& out) noexcept {
    for (int value = static_cast<int>(reason_code::none);
         value <= static_cast<int>(reason_code::noisy_neighbor); ++value) {
        const reason_code candidate = static_cast<reason_code>(value);
        const char* spelled = reason_code_name(candidate);
        if (spelled != nullptr && name == spelled) {
            out = candidate;
            return true;
        }
    }
    return false;
}

inline bool next_action_from_name(std::string_view name, next_action& out) noexcept {
    for (int value = static_cast<int>(next_action::stop);
         value <= static_cast<int>(next_action::report_pass); ++value) {
        const next_action candidate = static_cast<next_action>(value);
        if (name == next_action_name(candidate)) {
            out = candidate;
            return true;
        }
    }
    return false;
}

inline json::value baseline_json(const baseline_block& block) {
    return json::value(json::object{
        {"label", block.label},
        {"date", text_or_null(block.date)},
        {"median_ns", block.median_ns},
    });
}

inline bool read_baseline(const json::value& node, baseline_block& block, report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"label", "date", "median_ns"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_string(members, "label", block.label, error)) return false;
    if (!read_nullable_string(members, "date", block.date, error)) return false;
    if (!read_double(members, "median_ns", block.median_ns, error)) return false;
    return true;
}

/// Every invariant the writer imposes and the reader re-checks, in one predicate.
inline bool verdict_consistent(const verdict_report& report) {
    const bool has_verdict = report.verdict.has_value();
    if (has_verdict != report.measurement.has_value()) return false;
    if ((report.error == error_code::none) != has_verdict) return false;
    const bool suspect = has_verdict && *report.verdict == verdict_kind::suspect;
    if ((report.reason != reason_code::none) != suspect) return false;
    // A command error has no action to offer, so a document that carries one is a document that lies.
    if (report.next_present != has_verdict) return false;
    // The action follows the verdict: a pass that asks for a regression is a document that lies too.
    if (has_verdict) {
        const next_action expected = *report.verdict == verdict_kind::regression
                                         ? next_action::report_regression
                                         : next_action_for(report.reason);
        if (report.next != expected) return false;
    }
    if (!has_verdict) return !report.baseline && !report.delta_measured && !report.ratio_measured;
    // A baseline verdict is the capture itself; a suspect run without a baseline is still a refusal.
    if (*report.verdict == verdict_kind::baseline) {
        return !report.baseline && !report.delta_measured && !report.ratio_measured;
    }
    if (*report.verdict == verdict_kind::suspect) {
        return !report.delta_measured && !report.ratio_measured;
    }
    if (!report.baseline) return false;
    return report.delta_measured && report.ratio_measured;
}

/// A non-finite double would reach the reader as null, which then reads back as not measured.
inline bool verdict_numbers(const verdict_report& report) {
    if (report.baseline && !representable(report.baseline->median_ns)) return false;
    if (report.delta_measured && !representable(report.delta_ns)) return false;
    if (report.ratio_measured && !representable(report.delta_ratio)) return false;
    return true;
}

}  // namespace detail

/// Compact, deterministic, one trailing newline; refuses what it cannot write honestly.
inline report_error write_verdict(std::ostream& out, const verdict_report& report) {
    if (!detail::verdict_consistent(report)) return report_error::invalid_report;
    if (!detail::verdict_numbers(report)) return report_error::invalid_report;
    if (report.measurement) {
        const report_error nested = detail::measurement_error(*report.measurement);
        if (nested != report_error::none) return nested;
    }
    const char* code = error_code_name(report.error);
    const char* reason = reason_code_name(report.reason);
    const char* fix = reason_code_fix(report.reason);
    const json::value document(json::object{
        {"schema", kReportSchema},
        {"kind", kVerdictKind},
        {"date", detail::text_or_null(report.date)},
        {"verdict",
         report.verdict ? json::value(verdict_kind_name(*report.verdict)) : json::value()},
        {"error_code", code == nullptr ? json::value() : json::value(std::string_view(code))},
        {"reason_code", reason == nullptr ? json::value() : json::value(std::string_view(reason))},
        {"fix", fix == nullptr ? json::value() : json::value(std::string_view(fix))},
        {"next_action",
         report.next_present ? json::value(next_action_name(report.next)) : json::value()},
        {"baseline", report.baseline ? detail::baseline_json(*report.baseline) : json::value()},
        {"measurement",
         report.measurement ? detail::measurement_json(*report.measurement) : json::value()},
        {"delta_ns", detail::measured_or_null(report.delta_measured, report.delta_ns)},
        {"delta_ratio", detail::measured_or_null(report.ratio_measured, report.delta_ratio)},
    });
    out << json::dump(document) << '\n';
    return report_error::none;
}

struct verdict_parse_result {
    report_error error = report_error::none;
    verdict_report report;
    std::size_t offset = 0;

    explicit operator bool() const noexcept { return error == report_error::none; }
};

/// Strict: one schema, one kind, every key known and present, every invariant re-checked.
inline verdict_parse_result parse_verdict(std::string_view text) {
    verdict_parse_result result;
    const json::parse_result parsed = json::parse(text);
    if (!parsed) {
        result.error = report_error::json_error;
        result.offset = parsed.offset;
        return result;
    }
    const json::value& document = parsed.document;
    if (!document.is_object()) {
        result.error = report_error::wrong_type;
        return result;
    }
    const json::object& members = document.members();
    report_error& error = result.error;
    verdict_report& report = result.report;
    if (!detail::only_keys(members, {"schema", "kind", "date", "verdict", "error_code",
                                     "reason_code", "fix", "next_action", "baseline", "measurement",
                                     "delta_ns", "delta_ratio"})) {
        error = report_error::unknown_key;
        return result;
    }

    std::string schema;
    if (!detail::read_string(members, "schema", schema, error)) return result;
    if (std::string_view(schema) != kReportSchema) {
        error = report_error::schema_mismatch;
        return result;
    }
    std::string kind;
    if (!detail::read_string(members, "kind", kind, error)) return result;
    if (std::string_view(kind) != kVerdictKind) {
        error = report_error::kind_mismatch;
        return result;
    }
    if (!detail::read_nullable_string(members, "date", report.date, error)) return result;

    const json::value* verdict_node = detail::find(members, "verdict");
    if (verdict_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!verdict_node->is_null()) {
        std::string name;
        if (!json::as_string(*verdict_node, name)) {
            error = report_error::wrong_type;
            return result;
        }
        verdict_kind parsed_kind = verdict_kind::baseline;
        if (!verdict_kind_from_name(name, parsed_kind)) {
            error = report_error::invalid_value;
            return result;
        }
        report.verdict = parsed_kind;
    }

    const json::value* code_node = detail::find(members, "error_code");
    if (code_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!code_node->is_null()) {
        std::string name;
        if (!json::as_string(*code_node, name)) {
            error = report_error::wrong_type;
            return result;
        }
        if (!detail::error_code_from_name(name, report.error)) {
            error = report_error::invalid_value;
            return result;
        }
    }

    const json::value* reason_node = detail::find(members, "reason_code");
    if (reason_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!reason_node->is_null()) {
        std::string name;
        if (!json::as_string(*reason_node, name)) {
            error = report_error::wrong_type;
            return result;
        }
        if (!detail::reason_code_from_name(name, report.reason)) {
            error = report_error::invalid_value;
            return result;
        }
    }

    // The fix is the reason code's own sentence, never a free string.
    const json::value* fix_node = detail::find(members, "fix");
    if (fix_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    const char* expected_fix = reason_code_fix(report.reason);
    if (expected_fix == nullptr) {
        if (!fix_node->is_null()) {
            error = report_error::invalid_value;
            return result;
        }
    } else {
        if (fix_node->is_null()) {
            error = report_error::invalid_value;
            return result;
        }
        std::string fix;
        if (!json::as_string(*fix_node, fix)) {
            error = report_error::wrong_type;
            return result;
        }
        if (fix != expected_fix) {
            error = report_error::invalid_value;
            return result;
        }
    }

    const json::value* next_node = detail::find(members, "next_action");
    if (next_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!next_node->is_null()) {
        std::string name;
        if (!json::as_string(*next_node, name)) {
            error = report_error::wrong_type;
            return result;
        }
        if (!detail::next_action_from_name(name, report.next)) {
            error = report_error::invalid_value;
            return result;
        }
        report.next_present = true;
    }

    const json::value* baseline_node = detail::find(members, "baseline");
    if (baseline_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!baseline_node->is_null()) {
        baseline_block block;
        if (!detail::read_baseline(*baseline_node, block, error)) return result;
        report.baseline = std::move(block);
    }

    const json::value* measurement_node = detail::find(members, "measurement");
    if (measurement_node == nullptr) {
        error = report_error::missing_field;
        return result;
    }
    if (!measurement_node->is_null()) {
        measurement_report measurement;
        if (!detail::read_measurement_document(*measurement_node, measurement, error)) {
            return result;
        }
        report.measurement = std::move(measurement);
    }

    if (!detail::read_measure(members, "delta_ns", report.delta_ns, report.delta_measured, error)) {
        return result;
    }
    if (!detail::read_measure(members, "delta_ratio", report.delta_ratio, report.ratio_measured,
                              error)) {
        return result;
    }
    if (!detail::verdict_consistent(report)) {
        error = report_error::invalid_value;
        return result;
    }
    return result;
}

}  // namespace patick
