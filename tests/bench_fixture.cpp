// A real benchmark and the misbehaving children the process tests need; one mode per invocation.
// `ok` prints one patick/1 measurement with one run, which is the whole protocol a benchmark owes.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>

#include <patick/patick.hpp>

namespace {

constexpr std::size_t kHashBytes = 4096;

// Small enough to stay in L1, random enough that the compiler cannot fold it away.
std::uint64_t hash_block(const unsigned char* data, std::size_t size) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 0x100000001b3ull;
    }
    return hash;
}

patick::measurement_report measure() {
    unsigned char buffer[kHashBytes];
    for (std::size_t i = 0; i < kHashBytes; ++i) buffer[i] = static_cast<unsigned char>(i);
    volatile std::uint64_t sink = 0;
    const patick::Measurement measurement = patick::bench("bench_fixture", [&sink, &buffer] {
        sink = hash_block(buffer, kHashBytes);
    });
    return patick::from_measurement(measurement);
}

int print(const patick::measurement_report& report) {
    return patick::write_measurement(std::cout, report) == patick::report_error::none ? 0 : 3;
}

int measure_one() { return print(measure()); }

/// Two runs in one document: the supervisor owns the seven runs, so this is a protocol violation.
int measure_two() {
    patick::measurement_report report = measure();
    patick::run_report second = report.runs.front();
    second.run = 2;
    report.runs.push_back(second);
    report.summary.runs = 2;
    report.summary.samples = report.runs.front().samples * 2;
    return print(report);
}

/// One sample and one nanosecond in the run, with `protocol_ok` still true: a child can claim it.
int measure_one_sample() {
    patick::measurement_report report = measure();
    report.runs.front().samples = 1;
    report.runs.front().elapsed_ns = 1;
    report.summary.samples = 1;
    return print(report);
}

int long_line() {
    // Four times the 64 KiB pipe buffer: a read loop that stops at the buffer deadlocks here.
    const std::string text(200u * 1024u, 'x');
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 && argv[1] != nullptr ? argv[1] : "ok";
    if (mode == "exit7") return 7;
    if (mode == "notjson") {
        std::printf("this is not a patick document\n");
        return 0;
    }
    if (mode == "manyruns") return measure_two();
    if (mode == "onesample") return measure_one_sample();
    if (mode == "line") {
        std::printf("patick bench fixture\n");
        return 0;
    }
    if (mode == "sleep") {
        std::this_thread::sleep_for(std::chrono::milliseconds(2000));
        return 0;
    }
    if (mode == "long") return long_line();
    return measure_one();
}
