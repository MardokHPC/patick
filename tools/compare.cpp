// Compare: two documents, no clock and no child; the verdict is arithmetic on what they carry.

#include "compare.hpp"

#include <string>
#include <utility>
#include <vector>

#include <patick/report.hpp>
#include <patick/verdict_report.hpp>

#include "document.hpp"
#include "environment.hpp"
#include "human.hpp"
#include "verdict_rules.hpp"

namespace patick::tools {
namespace {

std::string error_line(error_code code, const std::string& detail) {
    const char* name = error_code_name(code);
    return std::string("error: ") + (name == nullptr ? "" : name) + " - " + detail + "\n";
}

std::string unreadable_detail(const document_read& read, const std::string& path) {
    if (!read.file_error.empty()) return path + " " + read.file_error;
    return path + " is not a patick/1 measurement";
}

/// The document-level protocol refusals, as the rest of the sentence a PROTOCOL_VIOLATION carries.
std::string protocol_problem(const measurement_report& document) {
    if (!document.summary.protocol_ok) return " holds a run that broke the protocol";
    if (!document.summary.clock_readable) return " holds a run with no clock to read";
    const char* field = run_protocol_field(document);
    if (*field != '\0') return std::string(" holds a run that breaks the protocol at ") + field;
    return {};
}

}  // namespace

compare_parsed parse_compare(const std::vector<std::string>& arguments) {
    compare_parsed parsed;
    for (const std::string& argument : arguments) {
        if (argument == "--json") parsed.json = true;
    }
    parsed.options.json = parsed.json;

    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::string& argument = arguments[index];
        if (argument == "--json") continue;
        if (argument == "--baseline") {
            if (index + 1 >= arguments.size()) {
                parsed.usage_error = "--baseline needs a file";
                return parsed;
            }
            parsed.options.baseline_path = arguments[++index];
            continue;
        }
        if (argument == "--current") {
            if (index + 1 >= arguments.size()) {
                parsed.usage_error = "--current needs a file";
                return parsed;
            }
            parsed.options.current_path = arguments[++index];
            continue;
        }
        parsed.usage_error = "compare does not take '" + argument + "'";
        return parsed;
    }
    if (parsed.options.baseline_path.empty()) {
        parsed.usage_error = "compare needs --baseline FILE";
    } else if (parsed.options.current_path.empty()) {
        parsed.usage_error = "compare needs --current FILE";
    }
    return parsed;
}

command_result compare_documents(const compare_options& options) {
    command_result result;
    result.json = options.json;
    result.document.date = utc_timestamp();

    const auto fail = [&result](error_code code, const std::string& detail) {
        result.document = error_document(code, result.document.date);
        result.text = error_line(code, detail);
        result.exit_code = 3;
        return result;
    };

    const document_read baseline_read = read_measurement_file(options.baseline_path);
    if (baseline_read.error == report_error::protocol_not_contract) {
        return fail(error_code::protocol_mismatch,
                    "the baseline was measured under another protocol");
    }
    if (!baseline_read) {
        return fail(error_code::baseline_unreadable,
                    unreadable_detail(baseline_read, options.baseline_path));
    }
    const measurement_report baseline = baseline_read.measurement;
    if (!baseline.fingerprint_value) {
        return fail(error_code::baseline_unreadable,
                    options.baseline_path + " carries no fingerprint");
    }

    const document_read current_read = read_measurement_file(options.current_path);
    if (current_read.error == report_error::protocol_not_contract) {
        return fail(error_code::protocol_mismatch,
                    "the current document was measured under another protocol");
    }
    if (!current_read) {
        return fail(error_code::benchmark_output_invalid,
                    unreadable_detail(current_read, options.current_path));
    }
    const measurement_report current = current_read.measurement;
    // A missing "fingerprint" key is a reader error; a null one is readable and judge refuses it.

    const std::string baseline_problem = protocol_problem(baseline);
    if (!baseline_problem.empty()) {
        return fail(error_code::protocol_violation, options.baseline_path + baseline_problem);
    }
    const std::string current_problem = protocol_problem(current);
    if (!current_problem.empty()) {
        return fail(error_code::protocol_violation, options.current_path + current_problem);
    }

    const verdict_outcome verdict = judge(current, &baseline);
    result.document.verdict = verdict.kind;
    result.document.reason = verdict.env.reason;
    result.document.next_present = true;
    result.document.next = verdict.env.next;
    if (verdict.baseline_present) result.document.baseline = verdict.baseline;
    if (verdict.delta_measured) {
        result.document.delta_measured = true;
        result.document.delta_ns = verdict.delta_ns;
        result.document.ratio_measured = true;
        result.document.delta_ratio = verdict.delta_ratio;
    }
    result.document.measurement = current;
    result.exit_code = verdict.exit_code;
    result.text = human_text(verdict);
    return result;
}

}  // namespace patick::tools
