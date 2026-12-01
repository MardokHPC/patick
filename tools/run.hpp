#pragma once
// The supervisor: three warmups, seven runs, one child each, then the verdict.

#include <string>
#include <vector>

#include "command.hpp"

namespace patick::tools {

struct run_options {
    std::string label;
    std::string baseline_path;  // empty when there is none
    std::vector<std::string> command;
    bool json = false;
};

struct run_parsed {
    run_options options;
    std::string dispatch_error;  // the line never reached run: usage text, nothing on stdout
    std::string usage_error;     // run was reached: a USAGE document when --json is given
    bool json = false;
};

run_parsed parse_run(const std::vector<std::string>& arguments);

/// Spawns, validates, aggregates and judges; it never exits the process.
command_result run_supervisor(const run_options& options);

}  // namespace patick::tools
