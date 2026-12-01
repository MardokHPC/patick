#pragma once
// Schema patick/1: the measurement document (writer and strict reader) and the doctor writer.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <patick/fingerprint.hpp>
#include <patick/json.hpp>
#include <patick/protocol.hpp>
#include <patick/scope.hpp>
#include <patick/stats.hpp>
#include <patick/verdict.hpp>

namespace patick {

inline constexpr std::string_view kReportSchema = "patick/1";
inline constexpr std::string_view kMeasurementKind = "measurement";
inline constexpr std::string_view kDoctorKind = "doctor";

enum class report_error {
    none,
    schema_mismatch,
    kind_mismatch,
    missing_field,
    wrong_type,
    unknown_key,
    invalid_value,
    json_error,
    protocol_not_contract,
    invalid_report,
};

struct histogram_bucket {
    double from_ns = 0.0;
    double to_ns = 0.0;
    std::uint64_t count = 0;

    friend bool operator==(const histogram_bucket&, const histogram_bucket&) = default;
};

struct run_report {
    std::int32_t run = 0;
    std::uint64_t samples = 0;
    std::uint64_t dropped = 0;
    std::uint64_t zeros = 0;
    std::uint64_t elapsed_ns = 0;
    double min_ns = 0.0;
    double p10_ns = 0.0;
    double median_ns = 0.0;
    double p90_ns = 0.0;
    double max_ns = 0.0;
    double mean_ns = 0.0;
    double variance_ns = 0.0;
    std::vector<histogram_bucket> histogram;

    friend bool operator==(const run_report&, const run_report&) = default;
};

struct summary_report {
    std::int32_t runs = 0;
    std::uint64_t samples = 0;
    std::uint64_t dropped = 0;
    bool clock_readable = true;
    bool protocol_ok = true;
    std::string protocol_field;  // empty writes null
    double median_ns = 0.0;
    double spread = 0.0;  // spread_measured false writes null
    bool spread_measured = false;
    double noise_ns = 0.0;
    bool noise_measured = false;
    double effective_threshold = 0.0;
    bool effective_threshold_measured = false;

    friend bool operator==(const summary_report&, const summary_report&) = default;
};

struct measurement_report {
    std::string date;  // empty writes null
    std::string label;
    protocol protocol_config = protocol::defaults();
    std::optional<fingerprint> fingerprint_value;  // absent writes null
    std::vector<run_report> runs;
    summary_report summary;

    friend bool operator==(const measurement_report&, const measurement_report&) = default;
};

namespace detail {

using shape_buckets = decltype(Measurement::buckets);

inline std::vector<histogram_bucket> histogram_from(const shape_buckets& counts) {
    std::vector<histogram_bucket> buckets;
    for (int index = 0; index < stats::kShapeBuckets; ++index) {
        const std::uint64_t count = counts[static_cast<std::size_t>(index)];
        if (count == 0) continue;
        buckets.push_back({stats::bucket_edge(index), stats::bucket_edge(index + 1), count});
    }
    return buckets;
}

inline run_report run_from(const Measurement& measurement) {
    run_report run;
    run.run = 1;
    run.samples = measurement.samples;
    run.dropped = measurement.dropped;
    run.zeros = measurement.zeros;
    run.elapsed_ns = measurement.elapsed_ns;
    run.min_ns = measurement.min_ns;
    run.p10_ns = measurement.p10_ns;
    run.median_ns = measurement.median_ns;
    run.p90_ns = measurement.p90_ns;
    run.max_ns = measurement.max_ns;
    run.mean_ns = measurement.mean_ns;
    run.variance_ns = measurement.variance_ns;
    run.histogram = histogram_from(measurement.buckets);
    return run;
}

}  // namespace detail

/// One run, no date and no fingerprint: the supervisor adds both once it knows them.
inline measurement_report from_measurement(const Measurement& measurement) {
    measurement_report report;
    report.label = measurement.label == nullptr ? "" : measurement.label;
    // A Measurement carries the protocol check, not the record: only a contract run exists here.
    report.protocol_config = protocol::defaults();
    report.runs.push_back(detail::run_from(measurement));
    report.summary.runs = 1;
    report.summary.samples = measurement.samples;
    report.summary.dropped = measurement.dropped;
    report.summary.clock_readable = measurement.clock_readable;
    report.summary.protocol_ok = measurement.protocol.ok();
    report.summary.protocol_field = measurement.protocol.ok() ? "" : measurement.protocol.field();
    report.summary.median_ns = measurement.median_ns;
    return report;
}

inline measurement_report from_measurement(const Measurement& measurement, std::string date,
                                           std::optional<fingerprint> record) {
    measurement_report report = from_measurement(measurement);
    report.date = std::move(date);
    report.fingerprint_value = std::move(record);
    return report;
}

namespace detail {

inline json::value text_or_null(std::string_view text) {
    if (text.empty()) return json::value();
    return json::value(text);
}

/// Null unless measured; the summary keeps the flag next to the number.
inline json::value measured_or_null(bool measured, double number) {
    if (!measured) return json::value();
    return json::value(number);
}

/// A count of zero means "unknown"; an observation like context switches writes its zero.
inline json::value count_or_null(std::uint64_t count) {
    if (count == 0) return json::value();
    return json::value(count);
}

inline json::value not_max_or_null(std::uint64_t count) {
    if (count == UINT64_MAX) return json::value();
    return json::value(count);
}

inline json::value negative_or_null(double number) {
    if (number < 0.0) return json::value();
    return json::value(number);
}

inline json::value fingerprint_json(const fingerprint& record) {
    const json::object hard{
        {"cpu_vendor", record.hard.cpu_vendor},
        {"cpu_family", record.hard.cpu_family},
        {"cpu_model", record.hard.cpu_model},
        {"cpu_stepping", record.hard.cpu_stepping},
        {"arch", record.hard.arch},
        {"os", record.hard.os},
        {"clock_source", record.hard.clock_source},
        {"tsc_hz", record.hard.tsc_hz},
        {"virtualization", virtualization_name(record.hard.virt)},
    };
    const json::object soft{
        {"logical_cpus", count_or_null(record.soft.logical_cpus)},
        {"physical_cores", count_or_null(record.soft.physical_cores)},
        {"os_version", text_or_null(record.soft.os_version)},
        {"scaling_driver", text_or_null(record.soft.scaling_driver)},
        {"governor", text_or_null(record.soft.governor)},
        {"reference_source", text_or_null(record.soft.reference_source)},
        {"hypervisor", record.soft.hypervisor},
        {"hypervisor_vendor", text_or_null(record.soft.hypervisor_vendor)},
        {"affinity", text_or_null(record.soft.affinity)},
        {"priority", text_or_null(record.soft.priority)},
        {"power_plan_guid", text_or_null(record.soft.power_plan_guid)},
        {"reference_hz", count_or_null(record.soft.reference_hz)},
        {"drift_check", text_or_null(record.soft.drift_check)},
        {"tsc_drift_ppm", negative_or_null(record.soft.tsc_drift_ppm)},
        {"involuntary_context_switches", not_max_or_null(record.soft.involuntary_context_switches)},
        {"cpu_time_ratio", negative_or_null(record.soft.cpu_time_ratio)},
    };
    return json::value(json::object{
        {"hard", json::value(hard)},
        {"soft", json::value(soft)},
    });
}

inline json::value protocol_json(const protocol& record) {
    return json::value(json::object{
        {"warmup", record.warmup},
        {"runs", record.runs},
        {"min_samples", record.min_samples},
        {"min_run_ns", record.min_run_ns},
        {"max_run_ns", record.max_run_ns},
        {"max_total_ns", record.max_total_ns},
        {"max_spread", record.max_spread},
        {"threshold", record.threshold},
    });
}

inline json::value run_json(const run_report& run) {
    json::array histogram;
    histogram.reserve(run.histogram.size());
    for (const histogram_bucket& bucket : run.histogram) {
        if (bucket.count == 0) continue;
        histogram.emplace_back(json::object{
            {"from_ns", bucket.from_ns},
            {"to_ns", bucket.to_ns},
            {"count", bucket.count},
        });
    }
    return json::value(json::object{
        {"run", run.run},
        {"samples", run.samples},
        {"dropped", run.dropped},
        {"zeros", run.zeros},
        {"elapsed_ns", run.elapsed_ns},
        {"min_ns", run.min_ns},
        {"p10_ns", run.p10_ns},
        {"median_ns", run.median_ns},
        {"p90_ns", run.p90_ns},
        {"max_ns", run.max_ns},
        {"mean_ns", run.mean_ns},
        {"variance_ns", run.variance_ns},
        {"histogram", std::move(histogram)},
    });
}

inline json::value summary_json(const summary_report& summary) {
    return json::value(json::object{
        {"runs", summary.runs},
        {"samples", summary.samples},
        {"dropped", summary.dropped},
        {"clock_readable", summary.clock_readable},
        {"protocol_ok", summary.protocol_ok},
        {"protocol_field", text_or_null(summary.protocol_field)},
        {"median_ns", summary.median_ns},
        {"spread", measured_or_null(summary.spread_measured, summary.spread)},
        {"noise_ns", measured_or_null(summary.noise_measured, summary.noise_ns)},
        {"effective_threshold",
         measured_or_null(summary.effective_threshold_measured, summary.effective_threshold)},
    });
}

inline json::value measurement_json(const measurement_report& report) {
    json::array runs;
    runs.reserve(report.runs.size());
    for (const run_report& run : report.runs) runs.emplace_back(run_json(run));
    return json::value(json::object{
        {"schema", kReportSchema},
        {"kind", kMeasurementKind},
        {"date", text_or_null(report.date)},
        {"label", report.label},
        {"protocol", protocol_json(report.protocol_config)},
        {"fingerprint", report.fingerprint_value ? fingerprint_json(*report.fingerprint_value)
                                                 : json::value()},
        {"runs", std::move(runs)},
        {"summary", summary_json(report.summary)},
    });
}

// A non-finite double is written as null and a uint64 past int64 as a real: the reader rejects both.
inline bool representable(double number) noexcept { return std::isfinite(number); }

inline bool representable(std::uint64_t count) noexcept {
    return count <= static_cast<std::uint64_t>(INT64_MAX);
}

inline bool valid_run(const run_report& run) {
    if (!representable(run.min_ns) || !representable(run.p10_ns) ||
        !representable(run.median_ns) || !representable(run.p90_ns) || !representable(run.max_ns) ||
        !representable(run.mean_ns) || !representable(run.variance_ns)) {
        return false;
    }
    if (!representable(run.samples) || !representable(run.dropped) || !representable(run.zeros) ||
        !representable(run.elapsed_ns)) {
        return false;
    }
    for (const histogram_bucket& bucket : run.histogram) {
        if (bucket.count == 0) continue;  // run_json skips an empty bucket
        if (!representable(bucket.from_ns) || !representable(bucket.to_ns)) return false;
        if (!representable(bucket.count)) return false;
    }
    return true;
}

inline bool valid_summary(const summary_report& summary) {
    if (!representable(summary.median_ns)) return false;
    // An unmeasured number is written as null, so only a measured one has to be representable.
    if (summary.spread_measured && !representable(summary.spread)) return false;
    if (summary.noise_measured && !representable(summary.noise_ns)) return false;
    if (summary.effective_threshold_measured && !representable(summary.effective_threshold)) {
        return false;
    }
    return representable(summary.samples) && representable(summary.dropped);
}

inline bool valid_fingerprint(const fingerprint& record) {
    if (!representable(record.hard.tsc_hz) || !representable(record.soft.reference_hz)) return false;
    if (!representable(record.soft.tsc_drift_ppm) || !representable(record.soft.cpu_time_ratio)) {
        return false;
    }
    if (record.soft.involuntary_context_switches != UINT64_MAX &&
        !representable(record.soft.involuntary_context_switches)) {
        return false;
    }
    return true;
}

inline bool valid_measurement(const measurement_report& report) {
    if (report.fingerprint_value && !valid_fingerprint(*report.fingerprint_value)) return false;
    for (const run_report& run : report.runs) {
        if (!valid_run(run)) return false;
    }
    return valid_summary(report.summary);
}

/// Every refusal the measurement writer makes, in one place: the verdict writer embeds a measurement.
inline report_error measurement_error(const measurement_report& report) {
    if (!report.protocol_config.validate().ok()) return report_error::protocol_not_contract;
    if (report.runs.empty() || !valid_measurement(report)) return report_error::invalid_report;
    if (report.summary.protocol_ok != report.summary.protocol_field.empty()) {
        return report_error::invalid_report;
    }
    return report_error::none;
}

}  // namespace detail

/// Compact, deterministic, one trailing newline; refuses what it cannot write honestly.
inline report_error write_measurement(std::ostream& out, const measurement_report& report) {
    const report_error error = detail::measurement_error(report);
    if (error != report_error::none) return error;
    out << json::dump(detail::measurement_json(report)) << '\n';
    return report_error::none;
}

struct measurement_parse_result {
    report_error error = report_error::none;
    measurement_report report;
    std::size_t offset = 0;

    explicit operator bool() const noexcept { return error == report_error::none; }
};

namespace detail {

inline const json::value* find(const json::object& members, std::string_view key) {
    for (const auto& entry : members) {
        if (std::string_view(entry.first) == key) return &entry.second;
    }
    return nullptr;
}

inline bool only_keys(const json::object& members, std::initializer_list<std::string_view> known) {
    for (const auto& entry : members) {
        bool found = false;
        for (const std::string_view candidate : known) {
            if (std::string_view(entry.first) == candidate) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

inline bool read_object(const json::object& members, std::string_view key, const json::object*& out,
                        report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!item->is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    out = &item->members();
    return true;
}

inline bool read_array(const json::object& members, std::string_view key, const json::array*& out,
                       report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!item->is_array()) {
        error = report_error::wrong_type;
        return false;
    }
    out = &item->items();
    return true;
}

inline bool read_string(const json::object& members, std::string_view key, std::string& out,
                        report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!json::as_string(*item, out)) {
        error = report_error::wrong_type;
        return false;
    }
    return true;
}

inline bool read_nullable_string(const json::object& members, std::string_view key,
                                 std::string& out, report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (item->is_null()) {
        out.clear();
        return true;
    }
    if (!json::as_string(*item, out)) {
        error = report_error::wrong_type;
        return false;
    }
    return true;
}

inline bool read_bool(const json::object& members, std::string_view key, bool& out,
                      report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!json::as_boolean(*item, out)) {
        error = report_error::wrong_type;
        return false;
    }
    return true;
}

inline bool read_count(const json::object& members, std::string_view key, std::uint64_t& out,
                       report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    json::integer parsed = 0;
    if (!json::as_integer(*item, parsed)) {
        error = report_error::wrong_type;
        return false;
    }
    if (parsed < 0) {
        error = report_error::invalid_value;
        return false;
    }
    out = static_cast<std::uint64_t>(parsed);
    return true;
}

inline bool read_unsigned(const json::object& members, std::string_view key, unsigned& out,
                          report_error& error) {
    std::uint64_t parsed = 0;
    if (!read_count(members, key, parsed, error)) return false;
    if (parsed > UINT32_MAX) {
        error = report_error::invalid_value;
        return false;
    }
    out = static_cast<unsigned>(parsed);
    return true;
}

inline bool read_int32(const json::object& members, std::string_view key, std::int32_t& out,
                       report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    json::integer parsed = 0;
    if (!json::as_integer(*item, parsed)) {
        error = report_error::wrong_type;
        return false;
    }
    if (parsed < INT32_MIN || parsed > INT32_MAX) {
        error = report_error::invalid_value;
        return false;
    }
    out = static_cast<std::int32_t>(parsed);
    return true;
}

inline bool read_double(const json::object& members, std::string_view key, double& out,
                        report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!json::as_double(*item, out)) {
        error = report_error::wrong_type;
        return false;
    }
    return true;
}

/// A null keeps the caller's "not measured" flag instead of a made-up number.
inline bool read_measure(const json::object& members, std::string_view key, double& out,
                         bool& measured, report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    measured = !item->is_null();
    if (!measured) {
        out = 0.0;
        return true;
    }
    if (!json::as_double(*item, out)) {
        error = report_error::wrong_type;
        return false;
    }
    return true;
}

/// A null is the struct's -1.0 sentinel.
inline bool read_unknown_negative(const json::object& members, std::string_view key, double& out,
                                  report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (item->is_null()) {
        out = -1.0;
        return true;
    }
    return read_double(members, key, out, error);
}

/// A null is the struct's UINT64_MAX sentinel.
inline bool read_unknown_max(const json::object& members, std::string_view key, std::uint64_t& out,
                             report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (item->is_null()) {
        out = UINT64_MAX;
        return true;
    }
    return read_count(members, key, out, error);
}

/// A null is the struct's zero "unknown" for a count, on both the reader and the writer side.
inline bool read_unknown_zero(const json::object& members, std::string_view key,
                              std::uint64_t& out, report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (item->is_null()) {
        out = 0;
        return true;
    }
    return read_count(members, key, out, error);
}

inline bool read_unknown_unsigned(const json::object& members, std::string_view key, unsigned& out,
                                  report_error& error) {
    const json::value* item = find(members, key);
    if (item == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (item->is_null()) {
        out = 0;
        return true;
    }
    return read_unsigned(members, key, out, error);
}

inline bool read_fingerprint(const json::value& node, fingerprint& record, report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"hard", "soft"})) {
        error = report_error::unknown_key;
        return false;
    }
    const json::object* hard = nullptr;
    if (!read_object(members, "hard", hard, error)) return false;
    if (!only_keys(*hard, {"cpu_vendor", "cpu_family", "cpu_model", "cpu_stepping", "arch", "os",
                           "clock_source", "tsc_hz", "virtualization"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_string(*hard, "cpu_vendor", record.hard.cpu_vendor, error)) return false;
    if (!read_unsigned(*hard, "cpu_family", record.hard.cpu_family, error)) return false;
    if (!read_unsigned(*hard, "cpu_model", record.hard.cpu_model, error)) return false;
    if (!read_unsigned(*hard, "cpu_stepping", record.hard.cpu_stepping, error)) return false;
    if (!read_string(*hard, "arch", record.hard.arch, error)) return false;
    if (!read_string(*hard, "os", record.hard.os, error)) return false;
    if (!read_string(*hard, "clock_source", record.hard.clock_source, error)) return false;
    if (!read_count(*hard, "tsc_hz", record.hard.tsc_hz, error)) return false;
    std::string virtualization_text;
    if (!read_string(*hard, "virtualization", virtualization_text, error)) return false;
    if (!virtualization_from_name(virtualization_text, record.hard.virt)) {
        error = report_error::invalid_value;
        return false;
    }

    const json::object* soft = nullptr;
    if (!read_object(members, "soft", soft, error)) return false;
    if (!only_keys(*soft,
                   {"logical_cpus", "physical_cores", "os_version", "scaling_driver", "governor",
                    "reference_source", "hypervisor", "hypervisor_vendor", "affinity", "priority",
                    "power_plan_guid", "reference_hz", "drift_check", "tsc_drift_ppm",
                    "involuntary_context_switches", "cpu_time_ratio"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_unknown_unsigned(*soft, "logical_cpus", record.soft.logical_cpus, error)) {
        return false;
    }
    if (!read_unknown_unsigned(*soft, "physical_cores", record.soft.physical_cores, error)) {
        return false;
    }
    if (!read_nullable_string(*soft, "os_version", record.soft.os_version, error)) return false;
    if (!read_nullable_string(*soft, "scaling_driver", record.soft.scaling_driver, error)) {
        return false;
    }
    if (!read_nullable_string(*soft, "governor", record.soft.governor, error)) return false;
    if (!read_nullable_string(*soft, "reference_source", record.soft.reference_source, error)) {
        return false;
    }
    if (!read_bool(*soft, "hypervisor", record.soft.hypervisor, error)) return false;
    if (!read_nullable_string(*soft, "hypervisor_vendor", record.soft.hypervisor_vendor, error)) {
        return false;
    }
    if (!read_nullable_string(*soft, "affinity", record.soft.affinity, error)) return false;
    if (!read_nullable_string(*soft, "priority", record.soft.priority, error)) return false;
    if (!read_nullable_string(*soft, "power_plan_guid", record.soft.power_plan_guid, error)) {
        return false;
    }
    if (!read_unknown_zero(*soft, "reference_hz", record.soft.reference_hz, error)) return false;
    if (!read_nullable_string(*soft, "drift_check", record.soft.drift_check, error)) return false;
    if (!read_unknown_negative(*soft, "tsc_drift_ppm", record.soft.tsc_drift_ppm, error)) {
        return false;
    }
    if (!read_unknown_max(*soft, "involuntary_context_switches",
                          record.soft.involuntary_context_switches, error)) {
        return false;
    }
    if (!read_unknown_negative(*soft, "cpu_time_ratio", record.soft.cpu_time_ratio, error)) {
        return false;
    }
    return true;
}

inline bool read_protocol(const json::value& node, protocol& record, report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"warmup", "runs", "min_samples", "min_run_ns", "max_run_ns",
                             "max_total_ns", "max_spread", "threshold"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_int32(members, "warmup", record.warmup, error)) return false;
    if (!read_int32(members, "runs", record.runs, error)) return false;
    unsigned min_samples = 0;
    if (!read_unsigned(members, "min_samples", min_samples, error)) return false;
    record.min_samples = min_samples;
    if (!read_count(members, "min_run_ns", record.min_run_ns, error)) return false;
    if (!read_count(members, "max_run_ns", record.max_run_ns, error)) return false;
    if (!read_count(members, "max_total_ns", record.max_total_ns, error)) return false;
    if (!read_double(members, "max_spread", record.max_spread, error)) return false;
    if (!read_double(members, "threshold", record.threshold, error)) return false;
    return true;
}

inline bool read_run(const json::value& node, run_report& run, report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"run", "samples", "dropped", "zeros", "elapsed_ns", "min_ns", "p10_ns",
                             "median_ns", "p90_ns", "max_ns", "mean_ns", "variance_ns",
                             "histogram"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_int32(members, "run", run.run, error)) return false;
    if (!read_count(members, "samples", run.samples, error)) return false;
    if (!read_count(members, "dropped", run.dropped, error)) return false;
    if (!read_count(members, "zeros", run.zeros, error)) return false;
    if (!read_count(members, "elapsed_ns", run.elapsed_ns, error)) return false;
    if (!read_double(members, "min_ns", run.min_ns, error)) return false;
    if (!read_double(members, "p10_ns", run.p10_ns, error)) return false;
    if (!read_double(members, "median_ns", run.median_ns, error)) return false;
    if (!read_double(members, "p90_ns", run.p90_ns, error)) return false;
    if (!read_double(members, "max_ns", run.max_ns, error)) return false;
    if (!read_double(members, "mean_ns", run.mean_ns, error)) return false;
    if (!read_double(members, "variance_ns", run.variance_ns, error)) return false;

    const json::array* histogram = nullptr;
    if (!read_array(members, "histogram", histogram, error)) return false;
    for (const json::value& item : *histogram) {
        if (!item.is_object()) {
            error = report_error::wrong_type;
            return false;
        }
        const json::object& bucket = item.members();
        if (!only_keys(bucket, {"from_ns", "to_ns", "count"})) {
            error = report_error::unknown_key;
            return false;
        }
        histogram_bucket parsed;
        if (!read_double(bucket, "from_ns", parsed.from_ns, error)) return false;
        if (!read_double(bucket, "to_ns", parsed.to_ns, error)) return false;
        if (!read_count(bucket, "count", parsed.count, error)) return false;
        run.histogram.push_back(parsed);
    }
    return true;
}

inline bool read_summary(const json::value& node, summary_report& summary, report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"runs", "samples", "dropped", "clock_readable", "protocol_ok",
                             "protocol_field", "median_ns", "spread", "noise_ns",
                             "effective_threshold"})) {
        error = report_error::unknown_key;
        return false;
    }
    if (!read_int32(members, "runs", summary.runs, error)) return false;
    if (!read_count(members, "samples", summary.samples, error)) return false;
    if (!read_count(members, "dropped", summary.dropped, error)) return false;
    if (!read_bool(members, "clock_readable", summary.clock_readable, error)) return false;
    if (!read_bool(members, "protocol_ok", summary.protocol_ok, error)) return false;
    if (!read_nullable_string(members, "protocol_field", summary.protocol_field, error)) {
        return false;
    }
    if (!read_double(members, "median_ns", summary.median_ns, error)) return false;
    if (!read_measure(members, "spread", summary.spread, summary.spread_measured, error)) {
        return false;
    }
    if (!read_measure(members, "noise_ns", summary.noise_ns, summary.noise_measured, error)) {
        return false;
    }
    if (!read_measure(members, "effective_threshold", summary.effective_threshold,
                      summary.effective_threshold_measured, error)) {
        return false;
    }
    return true;
}

/// The whole measurement document: the verdict document nests one, so both readers share it.
inline bool read_measurement_document(const json::value& node, measurement_report& out,
                                      report_error& error) {
    if (!node.is_object()) {
        error = report_error::wrong_type;
        return false;
    }
    const json::object& members = node.members();
    if (!only_keys(members, {"schema", "kind", "date", "label", "protocol", "fingerprint", "runs",
                             "summary"})) {
        error = report_error::unknown_key;
        return false;
    }
    std::string schema;
    if (!read_string(members, "schema", schema, error)) return false;
    if (std::string_view(schema) != kReportSchema) {
        error = report_error::schema_mismatch;
        return false;
    }
    std::string kind;
    if (!read_string(members, "kind", kind, error)) return false;
    if (std::string_view(kind) != kMeasurementKind) {
        error = report_error::kind_mismatch;
        return false;
    }
    if (!read_nullable_string(members, "date", out.date, error)) return false;
    if (!read_string(members, "label", out.label, error)) return false;

    const json::value* protocol_node = find(members, "protocol");
    if (protocol_node == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!read_protocol(*protocol_node, out.protocol_config, error)) return false;
    if (!out.protocol_config.validate().ok()) {
        error = report_error::protocol_not_contract;
        return false;
    }

    const json::value* fingerprint_node = find(members, "fingerprint");
    if (fingerprint_node == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!fingerprint_node->is_null()) {
        fingerprint record;
        if (!read_fingerprint(*fingerprint_node, record, error)) return false;
        out.fingerprint_value = std::move(record);
    }

    const json::array* runs = nullptr;
    if (!read_array(members, "runs", runs, error)) return false;
    for (const json::value& item : *runs) {
        run_report run;
        if (!read_run(item, run, error)) return false;
        out.runs.push_back(std::move(run));
    }
    if (out.runs.empty()) {
        error = report_error::invalid_value;
        return false;
    }

    const json::value* summary_node = find(members, "summary");
    if (summary_node == nullptr) {
        error = report_error::missing_field;
        return false;
    }
    if (!read_summary(*summary_node, out.summary, error)) return false;
    if (out.summary.protocol_ok != out.summary.protocol_field.empty()) {
        error = report_error::invalid_value;
        return false;
    }
    return true;
}

}  // namespace detail

/// Strict: one schema, one kind, every key known and present, the protocol is the contract.
inline measurement_parse_result parse_measurement(std::string_view text) {
    measurement_parse_result result;
    const json::parse_result parsed = json::parse(text);
    if (!parsed) {
        result.error = report_error::json_error;
        result.offset = parsed.offset;
        return result;
    }
    detail::read_measurement_document(parsed.document, result.report, result.error);
    return result;
}

enum class check_status { pass, fail, not_evaluated, not_applicable };

inline const char* check_status_name(check_status status) noexcept {
    switch (status) {
        case check_status::pass: return "pass";
        case check_status::fail: return "fail";
        case check_status::not_evaluated: return "not_evaluated";
        case check_status::not_applicable: return "not_applicable";
    }
    return "not_evaluated";
}

struct doctor_check {
    std::string name;
    check_status status = check_status::not_evaluated;
    std::string detail;
};

struct doctor_report {
    std::string date;  // empty writes null
    std::optional<fingerprint> fingerprint_value;  // absent writes null
    std::vector<doctor_check> checks;              // clock, drift, governor, spread, noisy
    evaluation verdict;
};

inline constexpr std::size_t kDoctorCheckCount = 5;

/// Schema order is part of the document.
inline report_error write_doctor(std::ostream& out, const doctor_report& report) {
    static constexpr std::string_view order[kDoctorCheckCount] = {"clock", "drift", "governor",
                                                                 "spread", "noisy"};
    if (report.checks.size() != kDoctorCheckCount) return report_error::invalid_report;
    for (std::size_t i = 0; i < kDoctorCheckCount; ++i) {
        if (std::string_view(report.checks[i].name) != order[i]) return report_error::invalid_report;
    }
    if (report.verdict.trusted && report.verdict.reason != reason_code::none) {
        return report_error::invalid_report;
    }
    if (report.fingerprint_value && !detail::valid_fingerprint(*report.fingerprint_value)) {
        return report_error::invalid_report;
    }
    // The action has to be the one the reason code implies; only the no-clock refusal stops.
    const next_action expected =
        report.verdict.reason != reason_code::none
            ? next_action_for(report.verdict.reason)
            : (report.verdict.trusted ? next_action::report_pass : next_action::stop);
    if (report.verdict.next != expected) return report_error::invalid_report;

    json::array checks;
    checks.reserve(report.checks.size());
    for (const doctor_check& check : report.checks) {
        checks.emplace_back(json::object{
            {"name", check.name},
            {"status", check_status_name(check.status)},
            {"detail", check.detail},
        });
    }
    const char* reason = reason_code_name(report.verdict.reason);
    const char* fix = reason_code_fix(report.verdict.reason);
    const json::value document(json::object{
        {"schema", kReportSchema},
        {"kind", kDoctorKind},
        {"date", detail::text_or_null(report.date)},
        {"fingerprint", report.fingerprint_value
                            ? detail::fingerprint_json(*report.fingerprint_value)
                            : json::value()},
        {"checks", std::move(checks)},
        {"trusted", report.verdict.trusted},
        {"reason_code", reason == nullptr ? json::value() : json::value(std::string_view(reason))},
        {"fix", fix == nullptr ? json::value() : json::value(std::string_view(fix))},
        {"next_action", next_action_name(report.verdict.next)},
    });
    out << json::dump(document) << '\n';
    return report_error::none;
}

}  // namespace patick
