#pragma once
// Compare: two documents and no machine; the current one carries the measurement.

#include <string>
#include <vector>

#include "command.hpp"

namespace patick::tools {

struct compare_options {
    std::string baseline_path;
    std::string current_path;
    bool json = false;
};

struct compare_parsed {
    compare_options options;
    std::string usage_error;  // empty when the command line is usable
    bool json = false;
};

compare_parsed parse_compare(const std::vector<std::string>& arguments);

/// Reads both documents, judges the second against the first; it never touches the machine.
command_result compare_documents(const compare_options& options);

}  // namespace patick::tools
