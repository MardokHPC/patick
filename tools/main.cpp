// The command line: doctor in this milestone, every other command refused with 3.

#include <iostream>
#include <string_view>

#include <patick/report.hpp>

#include "doctor.hpp"

namespace {

constexpr int kUsageError = 3;

void usage(std::ostream& out) {
    out << "patick - measure a C++ function on the CPU and return a verdict, or refuse\n"
           "usage: patick doctor [--json]\n"
           "       patick run, patick compare: not in this milestone\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage(std::cerr);
        return kUsageError;
    }

    const std::string_view command = argv[1];
    if (command == "--help" || command == "-h") {
        usage(std::cout);
        return 0;
    }

    if (command == "doctor") {
        bool json = false;
        for (int i = 2; i < argc; ++i) {
            const std::string_view option = argv[i];
            if (option != "--json") {
                std::cerr << "patick: doctor does not take '" << option << "'\n";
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

    if (command == "run" || command == "compare") {
        std::cerr << "patick: '" << command << "' is not in this milestone\n";
        return kUsageError;
    }

    std::cerr << "patick: unknown command '" << command << "'\n";
    usage(std::cerr);
    return kUsageError;
}
