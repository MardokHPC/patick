// A benchmark the supervisor owns: one patick/1 measurement with one run, on stdout, per invocation.

#include <cstddef>
#include <cstdint>
#include <iostream>

#include <patick/patick.hpp>

namespace {

constexpr std::size_t kElements = 4096;

// The input is filled at run time and the result is read back, so nothing folds away.
std::uint64_t sum_of(const std::uint64_t* values, std::size_t count) {
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < count; ++i) total += values[i];
    return total;
}

}  // namespace

int main() {
    std::uint64_t values[kElements];
    for (std::size_t i = 0; i < kElements; ++i) values[i] = i * 2654435761ull;
    volatile std::uint64_t sink = 0;
    const patick::Measurement measurement =
        patick::bench("bench_sum", [&sink, &values] { sink = sum_of(values, kElements); });
    const patick::measurement_report report = patick::from_measurement(measurement);
    return patick::write_measurement(std::cout, report) == patick::report_error::none ? 0 : 3;
}
