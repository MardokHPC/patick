#pragma once
// What every command hands back: one verdict document, the human lines, the exit code.

#include <ostream>
#include <string>
#include <utility>

#include <patick/verdict_report.hpp>

namespace patick::tools {

struct command_result {
    verdict_report document;
    std::string text;  // the human lines, always to stderr
    int exit_code = 3;
    bool json = false;
};

/// A command that never measured: the schema refuses a next action next to an error code.
inline verdict_report error_document(error_code code, std::string date) {
    verdict_report document;
    document.date = std::move(date);
    document.error = code;
    return document;
}

/// stdout gets the document only with --json; stderr always gets the human lines.
inline int emit(const command_result& result, std::ostream& out, std::ostream& err) {
    if (!result.text.empty()) err << result.text;
    if (result.json && write_verdict(out, result.document) != report_error::none) {
        err << "patick: the verdict document could not be written\n";
        return 3;
    }
    return result.exit_code;
}

}  // namespace patick::tools
