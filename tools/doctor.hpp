#pragma once
// The doctor command: one fingerprint, one drift probe, five checks, two output shapes.

#include <iosfwd>

#include <patick/report.hpp>

namespace patick::tools {

struct doctor_outcome {
    doctor_report document;
    int exit_code = 2;  // 0 trusted, 2 refused; 3 is the command line's own usage error
};

/// Collects the platform, probes, evaluates; it never exits the process.
doctor_outcome run_doctor();

/// One line per check and the verdict at the end, no colour.
void write_doctor_text(std::ostream& out, const doctor_report& document);

}  // namespace patick::tools
