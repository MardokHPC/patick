// The command line: doctor, run and compare; one document on stdout, the human lines on stderr.

#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <patick/report.hpp>

#include "command.hpp"
#include "compare.hpp"
#include "doctor.hpp"
#include "environment.hpp"
#include "run.hpp"

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

namespace {

constexpr int kUsageError = 3;

void usage(std::ostream& out) {
    out << "patick - measure a C++ function on the CPU and return a verdict, or refuse\n"
           "usage: patick doctor [--json]\n"
           "       patick run [--label NAME] [--baseline FILE] [--json] -- COMMAND [ARG...]\n"
           "       patick compare --baseline FILE --current FILE [--json]\n";
}

/// The line never reached the command: the usage text, and nothing on stdout.
int dispatch_error(std::string_view message) {
    std::cerr << "patick: " << message << '\n';
    usage(std::cerr);
    return kUsageError;
}

/// A usage error after dispatch: with --json the agent still gets a document, never broken JSON.
int usage_error(std::string_view message, bool json) {
    patick::tools::command_result failure;
    failure.document =
        patick::tools::error_document(patick::error_code::usage, patick::tools::utc_timestamp());
    failure.text = "patick: " + std::string(message) + "\n";
    failure.exit_code = kUsageError;
    failure.json = json;
    return patick::tools::emit(failure, std::cout, std::cerr);
}

int run_cli(const std::vector<std::string>& arguments) {
    if (arguments.size() < 2) {
        usage(std::cerr);
        return kUsageError;
    }

    const std::string_view command = arguments[1];
    if (command == "--help" || command == "-h") {
        usage(std::cout);
        return 0;
    }

    const std::vector<std::string> rest(arguments.begin() + 2, arguments.end());
    if (command == "doctor") {
        bool json = false;
        for (const std::string& argument : rest) {
            if (argument != "--json") {
                std::cerr << "patick: doctor does not take '" << argument << "'\n";
                usage(std::cerr);
                return kUsageError;
            }
            json = true;
        }
        const patick::tools::doctor_outcome outcome = patick::tools::run_doctor();
        if (json) {
            if (patick::write_doctor(std::cout, outcome.document) != patick::report_error::none) {
                std::cerr << "patick: the doctor document could not be written\n";
                return kUsageError;
            }
        } else {
            patick::tools::write_doctor_text(std::cerr, outcome.document);
        }
        return outcome.exit_code;
    }

    if (command == "run") {
        const patick::tools::run_parsed parsed = patick::tools::parse_run(rest);
        if (!parsed.dispatch_error.empty()) return dispatch_error(parsed.dispatch_error);
        if (!parsed.usage_error.empty()) return usage_error(parsed.usage_error, parsed.json);
        return patick::tools::emit(patick::tools::run_supervisor(parsed.options), std::cout,
                                   std::cerr);
    }

    if (command == "compare") {
        const patick::tools::compare_parsed parsed = patick::tools::parse_compare(rest);
        if (!parsed.usage_error.empty()) return usage_error(parsed.usage_error, parsed.json);
        return patick::tools::emit(patick::tools::compare_documents(parsed.options), std::cout,
                                   std::cerr);
    }

    std::cerr << "patick: unknown command '" << command << "'\n";
    usage(std::cerr);
    return kUsageError;
}

#if defined(_WIN32)
/// The console hands wmain UTF-16; the rest of the program, the documents and the child commands
/// are UTF-8, so one bad byte here would turn a path with an accent into U+FFFD.
std::string utf8_of(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::vector<char> buffer(static_cast<std::size_t>(size));
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer.data(), size, nullptr, nullptr);
    return std::string(buffer.data(), static_cast<std::size_t>(size - 1));
}
#endif

}  // namespace

#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int index = 0; index < argc; ++index) arguments.push_back(utf8_of(argv[index]));
    return run_cli(arguments);
}
#else
int main(int argc, char** argv) {
    return run_cli(std::vector<std::string>(argv, argv + argc));
}
#endif
