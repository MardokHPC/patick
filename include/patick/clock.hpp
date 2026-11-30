#pragma once
// Clock selection, calibration, conversion to nanoseconds, and its record.

#include <cmath>
#include <cstdint>
#include <cstring>

#include <patick/tsc.hpp>

namespace patick {

enum class clock_source { tsc, qpc, monotonic, cntvct, none };
enum class calibration_source { cpuid_15h, cpuid_16h, reference, none };

namespace detail {

// a * b / divisor through 128 bits: exact until the nanosecond result passes
// 2^64. A quotient that does not fit saturates, so both platforms agree.
inline std::uint64_t mul_div(std::uint64_t a, std::uint64_t b, std::uint64_t divisor) noexcept {
    if (divisor == 0) {
        return 0;
    }
#if defined(_MSC_VER) && defined(_M_X64)
    std::uint64_t high = 0;
    const std::uint64_t low = _umul128(a, b, &high);
    if (high >= divisor) {
        return UINT64_MAX;  // _udiv128 is undefined here, and traps under noexcept
    }
    std::uint64_t remainder = 0;
    return _udiv128(high, low, divisor, &remainder);
#elif defined(__SIZEOF_INT128__)
    // __extension__: without it GCC and Clang reject __int128 under -Wpedantic.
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

inline bool plausible_tsc_hz(std::uint64_t hz) noexcept {
    return hz >= 100'000'000ull && hz <= 10'000'000'000ull;
}

// CPUID.15H: ECX * EBX / EAX; CPUID.16H:EAX in MHz. Zero when not enumerated.
inline nominal_tsc decode_tsc_nominal(std::uint32_t max_basic, const cpuid_result& leaf15,
                                      const cpuid_result& leaf16) noexcept {
    if (max_basic >= 0x15u && leaf15.eax != 0 && leaf15.ebx != 0 && leaf15.ecx != 0) {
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

// Bounded: QPC can report a frequency and then fail the read, and a failing
// clock_gettime returns 0 too, so the reference has to be seen advancing.
constexpr int kReferenceProbeAttempts = 1'000'000;

inline bool reference_advances(const reference_clock& ref) noexcept {
    if (ref.hz == 0 || ref.now == nullptr) {
        return false;
    }
    std::uint64_t previous = ref.now();
    for (int attempt = 0; attempt < kReferenceProbeAttempts; ++attempt) {
        const std::uint64_t current = ref.now();
        if (current < previous) {
            return false;
        }
        if (current > previous) {
            return true;
        }
        previous = current;
    }
    return false;
}

}  // namespace detail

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
    std::uint64_t hz = 0;                        // 0: no usable clock, every conversion yields 0
    calibration_source calibrated_by = calibration_source::none;
    double calibration_ppm = 0.0;                // error of hz; ppm_known says if it was estimated
    bool ppm_known = false;
    bool invariant_tsc = false;
    bool rdtscp = false;

    std::uint64_t to_ns(std::uint64_t ticks) const noexcept { return ticks_to_ns(ticks, hz); }
};

#if PATICK_ARCH_X86_64
namespace detail {

// One bracketed 100 ms window: the reference is read before the first TSC read
// and after the last, so its interval contains the TSC one.
constexpr int kMaxCalibrationAttempts = 20'000'000;
constexpr int kStalledAttempts = 1'000'000;

inline hz_estimate measure_tsc_hz(const reference_clock& ref, std::uint64_t nominal_hz) noexcept {
    const std::uint64_t window = ref.hz / 10;
    if (window == 0 || ref.now == nullptr) {
        return {};
    }
    const std::uint64_t ref_start = ref.now();
    const std::uint64_t tsc_start = tsc_begin();
    // Against the previous sample, not ref_start: a reference that advances once
    // and freezes keeps ref_end > ref_start true forever and never stalls.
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
            break;
        }
    }
    const std::uint64_t tsc_stop = tsc_end();
    const std::uint64_t ref_stop = ref.now();
    const std::uint64_t ref_ns = ref_stop > ref_start ? ticks_to_ns(ref_stop - ref_start, ref.hz) : 0;
    if (ref_ns == 0) {
        return {};
    }
    hz_estimate estimate = estimate_hz(tsc_stop - tsc_start, ref_ns, nominal_hz);
    if (!plausible_tsc_hz(estimate.hz)) {
        return {};
    }
    if (!estimate.ppm_known) {
        // No nominal: what is left is the reference's granularity over the window.
        const double tick_ns = 1e9 / static_cast<double>(ref.hz);
        estimate.ppm = 1e6 * tick_ns / static_cast<double>(ref_ns) + 1.0;
        estimate.ppm_known = true;
    }
    return estimate;
}

}  // namespace detail
#endif  // PATICK_ARCH_X86_64

namespace clock {

// Chosen once per process and never changed: TSC when invariant and RDTSCP is
// readable, otherwise the reference clock. No silent fallback.
inline const clock_info& init() noexcept {
    static const clock_info info = []() noexcept {
        clock_info chosen;
        chosen.rdtscp = has_rdtscp();
        chosen.invariant_tsc = has_invariant_tsc();

        const reference_clock ref = reference();
        const bool have_reference = detail::reference_advances(ref);

        if (chosen.rdtscp && chosen.invariant_tsc) {
            chosen.source = clock_source::tsc;
            chosen.name = "tsc";

#if PATICK_ARCH_X86_64
            const detail::nominal_tsc nominal = detail::nominal_tsc_from_cpuid();

            // Measured first when there is a reference: CPUID.16H counts whole
            // MHz, coarser than the 100 ppm the rate is held to.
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

            if (nominal.hz != 0) {
                chosen.hz = nominal.hz;
                chosen.calibrated_by = nominal.source;
                return chosen;
            }
#endif
        }

        if (have_reference) {
            chosen.source = detail::source_from_reference_name(ref.name);
            chosen.name = ref.name;
            chosen.hz = ref.hz;
            chosen.calibrated_by = calibration_source::none;
            return chosen;
        }

        // hz stays 0: inventing a rate here would call a wrong number a measurement.
        chosen.source = clock_source::none;
        chosen.name = "none";
        chosen.hz = 0;
        return chosen;
    }();
    return info;
}

}  // namespace clock

}  // namespace patick
