#pragma once
// Clock selection, calibration, conversion to nanoseconds, and the one record
// that says which clock this process is using and why.

#include <cmath>
#include <cstdint>
#include <cstring>

#include <patick/tsc.hpp>

namespace patick {

enum class clock_source { tsc, qpc, monotonic, cntvct, none };
enum class calibration_source { cpuid_15h, cpuid_16h, reference, none };

namespace detail {

// a * b / divisor through 128 bits, exact for every count whose nanosecond
// result fits in 64 bits (~584 years). A 64-bit product would be wrong much
// earlier: one hour at 4 GHz is 1.44e13 ticks and 1.44e13 * 1e9 exceeds 2^64.
//
// A quotient that does not fit saturates instead of trapping: _udiv128 is
// documented undefined when high >= divisor (in practice a #DE that kills a
// noexcept function), while the __int128 path would silently wrap. Same input,
// same answer on every platform.
inline std::uint64_t mul_div(std::uint64_t a, std::uint64_t b, std::uint64_t divisor) noexcept {
    if (divisor == 0) {
        return 0;
    }
#if defined(_MSC_VER) && defined(_M_X64)
    std::uint64_t high = 0;
    const std::uint64_t low = _umul128(a, b, &high);
    if (high >= divisor) {
        return UINT64_MAX;
    }
    std::uint64_t remainder = 0;
    return _udiv128(high, low, divisor, &remainder);
#elif defined(__SIZEOF_INT128__)
    // __extension__ is not cosmetic: without it GCC and Clang reject __int128
    // under -Wpedantic, and this build treats that warning as an error.
    __extension__ typedef unsigned __int128 u128;
    const u128 quotient = (static_cast<u128>(a) * static_cast<u128>(b)) / static_cast<u128>(divisor);
    if (quotient > static_cast<u128>(UINT64_MAX)) {
        return UINT64_MAX;
    }
    return static_cast<std::uint64_t>(quotient);
#else
#  error "patick needs a 128-bit multiply-divide"
#endif
}

struct nominal_tsc {
    std::uint64_t hz = 0;
    calibration_source source = calibration_source::none;
};

// CPUID.15H: TSC = ECX (crystal Hz) * EBX / EAX. Failing that, CPUID.16H:EAX is
// the base frequency in MHz. Both are the *nominal* rate; zero means the CPU
// does not enumerate it and the rate has to be measured.
//
// A leaf is only read when it exists (see detail::cpuid_has_basic in tsc.hpp)
// and its answer is only believed inside the band a real TSC lives in: 16H
// counts whole MHz, so a misread leaf is plausible and has to be rejected here.
inline bool plausible_tsc_hz(std::uint64_t hz) noexcept {
    return hz >= 100'000'000ull && hz <= 10'000'000'000ull;
}

// Pure: the leaves are handed in, already read or not. A leaf above the maximum
// basic leaf is ignored whatever it contains, which is the case a synthetic
// Sandy Bridge test pins down (its 0x0D XSAVE data decodes to ~1.2 kHz).
inline nominal_tsc decode_tsc_nominal(std::uint32_t max_basic, const cpuid_result& leaf15,
                                      const cpuid_result& leaf16) noexcept {
    if (max_basic >= 0x15u && leaf15.eax != 0 && leaf15.ebx != 0 && leaf15.ecx != 0) {
        // 64-bit first: a 24 MHz crystal times a ratio of 200 already overflows
        // a 32-bit product.
        const std::uint64_t hz = static_cast<std::uint64_t>(leaf15.ecx) *
                                 static_cast<std::uint64_t>(leaf15.ebx) / leaf15.eax;
        if (plausible_tsc_hz(hz)) {
            return {hz, calibration_source::cpuid_15h};
        }
    }
    if (max_basic >= 0x16u && leaf16.eax != 0) {
        const std::uint64_t hz = static_cast<std::uint64_t>(leaf16.eax) * 1'000'000ull;
        if (plausible_tsc_hz(hz)) {
            return {hz, calibration_source::cpuid_16h};
        }
    }
    return {};
}

inline nominal_tsc nominal_tsc_from_cpuid() noexcept {
    const std::uint32_t max_basic = max_basic_leaf();
    // Read only what exists: the request itself is the bug this avoids.
    const cpuid_result leaf15 = cpuid_has_basic(0x15u) ? cpuid(0x15u, 0) : cpuid_result{};
    const cpuid_result leaf16 = cpuid_has_basic(0x16u) ? cpuid(0x16u, 0) : cpuid_result{};
    return decode_tsc_nominal(max_basic, leaf15, leaf16);
}

inline clock_source source_from_reference_name(const char* name) noexcept {
    if (name == nullptr) {
        return clock_source::none;
    }
    if (std::strcmp(name, "qpc") == 0) {
        return clock_source::qpc;
    }
    if (std::strcmp(name, "cntvct") == 0) {
        return clock_source::cntvct;
    }
    if (std::strcmp(name, "monotonic") == 0) {
        return clock_source::monotonic;
    }
    return clock_source::none;
}

// A reference is only usable if it actually moves. QueryPerformanceCounter can
// report a frequency and then fail the read (qpc_now returns 0), and a failing
// clock_gettime returns 0 too; accepting either without watching it advance
// makes every measurement 0 ns while the record still claims a clock. Bounded,
// so a broken reference costs milliseconds instead of the process.
constexpr int kReferenceProbeAttempts = 1'000'000;

inline bool reference_advances(const reference_clock& ref) noexcept {
    if (ref.hz == 0 || ref.now == nullptr) {
        return false;
    }
    std::uint64_t previous = ref.now();
    for (int attempt = 0; attempt < kReferenceProbeAttempts; ++attempt) {
        const std::uint64_t current = ref.now();
        if (current < previous) {
            return false;  // a reference that runs backwards is not a reference
        }
        if (current > previous) {
            return true;  // strictly forward: "changes" would accept an oscillating clock
        }
        previous = current;
    }
    return false;
}

}  // namespace detail

// ticks * 1e9 / hz. hz == 0 returns 0 instead of dividing by zero: an
// uncalibrated clock produces no nanoseconds, and the caller must check hz
// before trusting any conversion it makes.
inline std::uint64_t ticks_to_ns(std::uint64_t ticks, std::uint64_t hz) noexcept {
    return detail::mul_div(ticks, 1'000'000'000ull, hz);
}

struct hz_estimate {
    std::uint64_t hz = 0;
    double ppm = 0.0;
    bool ppm_known = false;
};

inline hz_estimate estimate_hz(std::uint64_t clock_delta, std::uint64_t ref_ns_delta,
                               std::uint64_t nominal_hz) noexcept {
    hz_estimate estimate;
    estimate.hz = detail::mul_div(clock_delta, 1'000'000'000ull, ref_ns_delta);
    if (estimate.hz != 0 && nominal_hz != 0) {
        const double measured = static_cast<double>(estimate.hz);
        const double nominal = static_cast<double>(nominal_hz);
        estimate.ppm = std::fabs(measured - nominal) / nominal * 1e6;
        estimate.ppm_known = true;
    }
    return estimate;
}

inline std::uint64_t nominal_tsc_hz() noexcept { return detail::nominal_tsc_from_cpuid().hz; }

struct clock_info {
    clock_source source = clock_source::none;
    const char* name = "none";
    // Ticks per second of `source`. **0 means there is no usable clock**: the
    // record is still filled in so the caller can say why, and every
    // conversion yields 0 rather than a number that looks measured.
    std::uint64_t hz = 0;
    calibration_source calibrated_by = calibration_source::none;
    // Estimated error of `hz` in parts per million: against the CPUID nominal
    // when the CPU enumerates one, otherwise the resolution of the measuring
    // window. `ppm_known` false means the error was not estimated at all.
    double calibration_ppm = 0.0;
    bool ppm_known = false;
    bool invariant_tsc = false;
    bool rdtscp = false;

    std::uint64_t to_ns(std::uint64_t ticks) const noexcept { return ticks_to_ns(ticks, hz); }
};

#if PATICK_ARCH_X86_64
namespace detail {

// One 100 ms window, bracketed: the reference is read before the first TSC read
// and after the last, so the reference interval contains the TSC one. 100 ms is
// long enough to average the reference's granularity and short enough that
// init() is not a stall.
//
// The bound is not paranoia: a reference that stops advancing (QPC failing, a
// clock_gettime that returns 0) would otherwise spin forever inside a magic
// static, and every other thread would wait on the same guard. 100 ms of QPC is
// about four million reads, so twenty million is five times the window and
// still under a second of spinning before a broken reference is declared broken.
constexpr int kMaxCalibrationAttempts = 20'000'000;
constexpr int kStalledAttempts = 1'000'000;

inline hz_estimate measure_tsc_hz(const reference_clock& ref, std::uint64_t nominal_hz) noexcept {
    const std::uint64_t window = ref.hz / 10;
    if (window == 0 || ref.now == nullptr) {
        return {};
    }
    const std::uint64_t ref_start = ref.now();
    const std::uint64_t tsc_start = tsc_begin();
    // Tracked against the previous sample, not against ref_start: a reference
    // that advances once and then freezes keeps `ref_end > ref_start` true
    // forever, and the stall counter would never fire.
    std::uint64_t previous = ref_start;
    std::uint64_t ref_end = ref_start;
    int stalled = 0;
    for (int attempt = 0; attempt < kMaxCalibrationAttempts; ++attempt) {
        ref_end = ref.now();
        if (ref_end > previous) {
            stalled = 0;
            previous = ref_end;
            if (ref_end - ref_start >= window) {
                break;
            }
        } else if (++stalled >= kStalledAttempts) {
            break;  // a reference that does not move is not a reference
        }
    }
    const std::uint64_t tsc_stop = tsc_end();
    const std::uint64_t ref_stop = ref.now();
    const std::uint64_t ref_ns = ref_stop > ref_start ? ticks_to_ns(ref_stop - ref_start, ref.hz) : 0;
    if (ref_ns == 0) {
        return {};
    }
    hz_estimate estimate = estimate_hz(tsc_stop - tsc_start, ref_ns, nominal_hz);
    // The band applies to the measured rate too, not only to the CPUID decode.
    // A short or stalling window divides by a ref_ns of a few nanoseconds and
    // yields 1e17; nothing downstream would question a number that came from a
    // measurement, so the refusal has to happen here.
    if (!plausible_tsc_hz(estimate.hz)) {
        return {};
    }
    if (!estimate.ppm_known) {
        // No nominal to compare against: what is left is the reference's own
        // granularity over the window (one tick of a 10 MHz QPC in 100 ms is
        // 1 ppm) plus about a ppm of bracketing bias, which is the variation
        // the same process shows between runs.
        const double tick_ns = 1e9 / static_cast<double>(ref.hz);
        estimate.ppm = 1e6 * tick_ns / static_cast<double>(ref_ns) + 1.0;
        estimate.ppm_known = true;
    }
    return estimate;
}

}  // namespace detail
#endif  // PATICK_ARCH_X86_64

namespace clock {

// The selection happens once per process, is recorded, and never changes. TSC
// only when it is invariant and RDTSCP is readable; otherwise the reference
// clock. There is no silent fallback: the chosen source travels in the
// fingerprint and in the report, and `hz == 0` means the platform has no clock
// worth measuring with.
inline const clock_info& init() noexcept {
    static const clock_info info = []() noexcept {
        clock_info chosen;
        chosen.rdtscp = has_rdtscp();
        chosen.invariant_tsc = has_invariant_tsc();

        const reference_clock ref = reference();
        // Not just "a frequency and a function pointer": the reference has to be
        // seen advancing. A QPC that reports 10 MHz and then returns 0 on every
        // read would otherwise be recorded as a working clock whose every
        // sample converts to 0 ns.
        const bool have_reference = detail::reference_advances(ref);

        if (chosen.rdtscp && chosen.invariant_tsc) {
            chosen.source = clock_source::tsc;
            chosen.name = "tsc";

#if PATICK_ARCH_X86_64
            const detail::nominal_tsc nominal = detail::nominal_tsc_from_cpuid();

            // Measure first when there is something to measure against: a
            // measurement is what `hz` is, and the CPUID value is only the
            // nominal the error is quoted against. §5.3 prefers CPUID; §5.5
            // gives `tsc_hz` a 100 ppm tolerance, and 16H counts whole MHz
            // (±135 ppm at 3.7 GHz), so a nominal alone cannot hold it.
            if (have_reference) {
                const hz_estimate estimate = detail::measure_tsc_hz(ref, nominal.hz);
                if (estimate.hz != 0) {
                    chosen.hz = estimate.hz;
                    chosen.calibrated_by = calibration_source::reference;
                    chosen.calibration_ppm = estimate.ppm;
                    chosen.ppm_known = estimate.ppm_known;
                    return chosen;
                }
            }

            // No reference, or one that could not hold the window: the nominal
            // is the only number left. It is worse than a measurement and the
            // record says exactly which one it is.
            if (nominal.hz != 0) {
                chosen.hz = nominal.hz;
                chosen.calibrated_by = nominal.source;
                return chosen;
            }
#endif
            // A usable TSC with nothing to calibrate it against is not a clock:
            // fall through to the reference, or to none.
        }

        if (have_reference) {
            chosen.source = detail::source_from_reference_name(ref.name);
            chosen.name = ref.name;
            chosen.hz = ref.hz;
            chosen.calibrated_by = calibration_source::none;
            return chosen;
        }

        // No TSC and no reference. hz stays 0 and the caller must refuse:
        // inventing 1 GHz here converts every tick at the wrong rate and calls
        // it a measurement, which is the silent fallback §3.6 forbids.
        chosen.source = clock_source::none;
        chosen.name = "none";
        chosen.hz = 0;
        return chosen;
    }();
    return info;
}

}  // namespace clock

}  // namespace patick
