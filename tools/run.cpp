// The supervisor: the machine, then three warmups and seven runs, then the verdict.

#include "run.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <patick/clock.hpp>
#include <patick/protocol.hpp>
#include <patick/report.hpp>
#include <patick/scope.hpp>
#include <patick/verdict_report.hpp>

#include "document.hpp"
#include "environment.hpp"
#include "human.hpp"
#include "process.hpp"
#include "verdict_rules.hpp"

namespace patick::tools {
namespace {

constexpr int kWarmups = 3;
constexpr int kRuns = 7;

std::string error_line(error_code code, const std::string& detail) {
    const char* name = error_code_name(code);
    return std::string("error: ") + (name == nullptr ? "" : name) + " - " + detail + "\n";
}

/// The last path component: the name a benchmark gives itself when the caller gives none.
std::string file_name_of(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string exit_detail(const std::string& what, const process_result& child) {
    if (!child.exited) return what + " was killed by a signal";
    return what + " exited " + std::to_string(child.exit_code);
}

}  // namespace

run_parsed parse_run(const std::vector<std::string>& arguments) {
    run_parsed parsed;
    // The flag is read before parsing so an error after it still answers with a document.
    for (const std::string& argument : arguments) {
        if (argument == "--") break;
        if (argument == "--json") parsed.json = true;
    }
    parsed.options.json = parsed.json;

    std::size_t index = 0;
    for (; index < arguments.size(); ++index) {
        const std::string& argument = arguments[index];
        if (argument == "--") {
            ++index;
            break;
        }
        if (argument == "--json") continue;
        if (argument == "--label") {
            if (index + 1 >= arguments.size()) {
                parsed.usage_error = "--label needs a name";
                return parsed;
            }
            parsed.options.label = arguments[++index];
            continue;
        }
        if (argument == "--baseline") {
            if (index + 1 >= arguments.size()) {
                parsed.usage_error = "--baseline needs a file";
                return parsed;
            }
            parsed.options.baseline_path = arguments[++index];
            continue;
        }
        parsed.usage_error = "run does not take '" + argument + "'";
        return parsed;
    }
    if (index >= arguments.size()) {
        parsed.usage_error = "run needs -- then the benchmark command";
        return parsed;
    }
    parsed.options.command.assign(arguments.begin() + static_cast<std::ptrdiff_t>(index),
                                  arguments.end());
    // The recovery command a refusal prints carries no label; the benchmark's own name is enough.
    if (parsed.options.label.empty()) {
        parsed.options.label = file_name_of(parsed.options.command.front());
    }
    return parsed;
}

command_result run_supervisor(const run_options& options) {
    command_result result;
    result.json = options.json;
    result.document.date = utc_timestamp();

    const auto fail = [&result](error_code code, const std::string& detail) {
        result.document = error_document(code, result.document.date);
        result.text = error_line(code, detail);
        result.exit_code = 3;
        return result;
    };

    measurement_report baseline;
    bool have_baseline = false;
    if (!options.baseline_path.empty()) {
        const document_read read = read_measurement_file(options.baseline_path);
        if (read.error == report_error::protocol_not_contract) {
            return fail(error_code::protocol_mismatch,
                        "the baseline was measured under another protocol");
        }
        if (!read) {
            const std::string why =
                read.file_error.empty() ? "is not a patick/1 measurement" : read.file_error;
            return fail(error_code::baseline_unreadable, options.baseline_path + " " + why);
        }
        if (!read.measurement.fingerprint_value) {
            return fail(error_code::baseline_unreadable,
                        options.baseline_path + " carries no fingerprint");
        }
        baseline = read.measurement;
        have_baseline = true;
    }

    const platform_environment environment = collect_platform_environment();
    const clock_info& clock = patick::clock::init();

    fingerprint_observations observed;
    observed.drift_check = drift_check_name(clock, environment);
    drift_probe probe;
    if (observed.drift_check == "independent") {
        probe = measure_drift(selected_clock(), reference());
    }
    if (probe.measured) {
        observed.drift_ppm = probe.ppm;
        observed.drift_measured = true;
    }

    process_request request;
    request.argv = options.command;
    for (int warmup = 0; warmup < kWarmups; ++warmup) {
        const process_result child = run_process(request);
        if (!child.spawned) return fail(error_code::usage, child.spawn_error);
        if (child.timed_out) {
            return fail(error_code::protocol_violation, "a warmup invocation ran past 15 s");
        }
        if (!child.exited || child.exit_code != 0) {
            return fail(error_code::benchmark_output_invalid,
                        "warmup " + std::to_string(warmup + 1) + ": " +
                            exit_detail("the benchmark", child));
        }
    }

    std::vector<run_report> runs;
    runs.reserve(kRuns);
    std::uint64_t samples = 0;
    std::uint64_t dropped = 0;
    std::uint64_t wall_ns = 0;
    std::uint64_t cpu_time_ns = 0;
    std::uint64_t resolution_ns = 0;
    std::uint64_t switches = 0;
    bool cpu_time_readable = true;
    bool switches_readable = true;

    for (int index = 0; index < kRuns; ++index) {
        const int number = index + 1;
        const process_result child = run_process(request);
        if (!child.spawned) return fail(error_code::usage, child.spawn_error);
        if (child.timed_out) {
            return fail(error_code::protocol_violation,
                        "run " + std::to_string(number) + " ran past the 15 s timeout");
        }
        if (!child.exited || child.exit_code != 0) {
            return fail(error_code::benchmark_output_invalid,
                        exit_detail("run " + std::to_string(number), child));
        }
        if (child.stdout_truncated) {
            return fail(error_code::benchmark_output_invalid,
                        "run " + std::to_string(number) + " wrote more than 1 MiB");
        }
        const measurement_parse_result parsed = parse_measurement(child.stdout_text);
        if (!parsed) {
            if (parsed.error == report_error::protocol_not_contract) {
                return fail(error_code::protocol_mismatch,
                            "run " + std::to_string(number) +
                                " was measured under another protocol");
            }
            return fail(error_code::benchmark_output_invalid,
                        "run " + std::to_string(number) + " printed no patick/1 measurement");
        }
        if (parsed.report.runs.size() != 1) {
            return fail(error_code::protocol_violation,
                        "run " + std::to_string(number) + " printed " +
                            std::to_string(parsed.report.runs.size()) +
                            " runs; one invocation is one run");
        }
        if (!parsed.report.summary.protocol_ok) {
            return fail(error_code::protocol_violation,
                        "run " + std::to_string(number) + " broke the protocol at " +
                            parsed.report.summary.protocol_field);
        }
        if (!parsed.report.summary.clock_readable) {
            return fail(error_code::protocol_violation,
                        "run " + std::to_string(number) + " had no clock to read");
        }
        // The child's own `protocol_ok` is a claim; the numbers under it are what the protocol bounds.
        const char* broken = run_protocol_field(parsed.report);
        if (*broken != '\0') {
            return fail(error_code::protocol_violation,
                        "run " + std::to_string(number) + " broke the protocol at " + broken);
        }

        run_report run = parsed.report.runs.front();
        run.run = number;
        samples += run.samples;
        dropped += run.dropped;
        // The run's own window is the wall its CPU time belongs to: the spawn is the method's cost.
        wall_ns += run.elapsed_ns;
        runs.push_back(std::move(run));

        resolution_ns = std::max(resolution_ns, child.cpu_time_resolution_ns);
        if (child.cpu_time_readable) {
            cpu_time_ns += child.cpu_time_ns;
        } else {
            cpu_time_readable = false;
        }
        if (child.switches_readable) {
            switches += child.involuntary_switches;
        } else {
            switches_readable = false;
        }
    }

    if (wall_ns > protocol::defaults().max_total_ns) {
        return fail(error_code::protocol_violation, "the seven runs took longer than 60 s");
    }

    observed.cpu_time_readable = cpu_time_readable;
    observed.cpu_time_ns = cpu_time_ns;
    observed.wall_ns = wall_ns;
    observed.cpu_time_resolution_ns = resolution_ns;
    observed.cpu_time_windows = static_cast<unsigned>(kRuns);
    observed.switches_readable = switches_readable && switches != UINT64_MAX;
    observed.involuntary_context_switches =
        observed.switches_readable ? switches : UINT64_MAX;

    measurement_report measurement;
    measurement.date = result.document.date;
    measurement.label = options.label;
    measurement.protocol_config = protocol::defaults();
    measurement.fingerprint_value = build_fingerprint(environment, observed);
    measurement.runs = std::move(runs);
    measurement.summary.runs = kRuns;
    measurement.summary.samples = samples;
    measurement.summary.dropped = dropped;
    measurement.summary.clock_readable = true;
    measurement.summary.protocol_ok = true;

    const verdict_outcome verdict = judge(measurement, have_baseline ? &baseline : nullptr);
    // One copy of the arithmetic: the summary is filled from the rule that decided, not beside it.
    measurement.summary.median_ns = verdict.current_median_ns;
    measurement.summary.spread_measured = verdict.spread_measured;
    measurement.summary.spread = verdict.current_spread;
    measurement.summary.noise_ns = verdict.noise_ns;
    measurement.summary.noise_measured = true;
    if (verdict.threshold_measured) {
        measurement.summary.effective_threshold = verdict.effective_threshold;
        measurement.summary.effective_threshold_measured = true;
    }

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
    result.document.measurement = std::move(measurement);
    result.exit_code = verdict.exit_code;
    result.text = human_text(verdict);
    return result;
}

}  // namespace patick::tools
