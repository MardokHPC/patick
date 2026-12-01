#pragma once
// Reading one measurement from disk: a measurement document, or the one nested in a verdict.

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>

#include <patick/report.hpp>
#include <patick/verdict_report.hpp>

namespace patick::tools {

/// Past this the file is not a baseline, it is something else.
inline constexpr std::uint64_t kMaxDocumentBytes = 8ull << 20;

struct document_read {
    std::string file_error;  // empty when the bytes were read; the reason otherwise
    report_error error = report_error::none;  // from the strict reader
    measurement_report measurement;

    explicit operator bool() const noexcept {
        return file_error.empty() && error == report_error::none;
    }
};

/// A measurement document, or the measurement a verdict document carries.
inline document_read read_measurement_file(const std::string& path) {
    document_read result;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        result.file_error = "cannot be opened";
        return result;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg(0, std::ios::beg);
    if (size < 0) {
        result.file_error = "is not a readable file";
        return result;
    }
    if (static_cast<std::uint64_t>(size) > kMaxDocumentBytes) {
        result.file_error = "is larger than 8 MiB";
        return result;
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    const measurement_parse_result direct = parse_measurement(text);
    if (direct) {
        result.measurement = direct.report;
        return result;
    }
    const verdict_parse_result nested = parse_verdict(text);
    if (nested) {
        if (!nested.report.measurement) {
            result.error = report_error::invalid_value;
            return result;
        }
        result.measurement = *nested.report.measurement;
        return result;
    }
    // A protocol that is not the contract is the same refusal whichever shape carried it.
    result.error =
        nested.error == report_error::protocol_not_contract ? nested.error : direct.error;
    return result;
}

}  // namespace patick::tools
