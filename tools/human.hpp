#pragma once
// The human lines both commands write to stderr: the number first, the verdict second.

#include <cstdio>
#include <string>

#include <patick/verdict.hpp>
#include <patick/verdict_report.hpp>

#include "verdict_rules.hpp"

namespace patick::tools {

inline std::string ns_text(double nanoseconds) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.1f ns", nanoseconds);
    return buffer;
}

inline std::string percent_text(double ratio) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.1f%%", ratio * 100.0);
    return buffer;
}

inline std::string signed_percent_text(double ratio) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%+.1f%%", ratio * 100.0);
    return buffer;
}

/// Two lines: the measurement, then the verdict; a refusal carries the sentence that fixes it.
inline std::string human_text(const verdict_outcome& verdict) {
    std::string text = ns_text(verdict.current_median_ns) + " median";
    if (verdict.spread_measured) text += ", spread " + percent_text(verdict.current_spread);
    text += '\n';

    if (verdict.kind == verdict_kind::suspect) {
        const char* reason = reason_code_name(verdict.env.reason);
        text += "suspect: ";
        text += reason == nullptr ? "no reason code" : reason;
        const char* fix = reason_code_fix(verdict.env.reason);
        if (fix != nullptr) text += std::string(" - ") + fix;
        text += '\n';
        return text;
    }
    if (verdict.kind == verdict_kind::baseline) {
        return text + "baseline: " + ns_text(verdict.current_median_ns) + " median, no comparison\n";
    }
    text += verdict_kind_name(verdict.kind);
    text += ": " + ns_text(verdict.current_median_ns) + " vs " +
            ns_text(verdict.baseline.median_ns);
    text += " (" + signed_percent_text(verdict.delta_ratio) + ")";
    text += ", threshold " + percent_text(verdict.effective_threshold) + '\n';
    return text;
}

}  // namespace patick::tools
