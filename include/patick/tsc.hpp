#pragma once
// Platform primitives: CPUID, the serialized TSC pair (`lfence; rdtsc` ...
// `rdtscp; lfence`) and the reference clock a TSC can be calibrated against
// (QPC, CLOCK_MONOTONIC, cntvct_el0).

#include <cstdint>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

#if defined(_MSC_VER)
#  include <intrin.h>
#endif

#if defined(__linux__)
#  include <ctime>
#endif

// One bit per architecture: a caller writes `#if PATICK_ARCH_X86_64` and nothing
// has to guess twice.
#if defined(__x86_64__) || defined(_M_X64)
#  define PATICK_ARCH_X86_64 1
#else
#  define PATICK_ARCH_X86_64 0
#endif

#if defined(__aarch64__)
#  define PATICK_ARCH_AARCH64 1
#else
#  define PATICK_ARCH_AARCH64 0
#endif

namespace patick {

// ---------------------------------------------------------------------------
// CPUID
// ---------------------------------------------------------------------------
struct cpuid_result {
    std::uint32_t eax = 0;
    std::uint32_t ebx = 0;
    std::uint32_t ecx = 0;
    std::uint32_t edx = 0;
};

// Off x86-64 every leaf reads as zero, so the feature tests below answer false
// without an #if of their own.
inline cpuid_result cpuid(std::uint32_t leaf, std::uint32_t subleaf = 0) noexcept {
#if PATICK_ARCH_X86_64
#  if defined(_MSC_VER)
    int regs[4] = {0, 0, 0, 0};
    __cpuidex(regs, static_cast<int>(leaf), static_cast<int>(subleaf));
    return {static_cast<std::uint32_t>(regs[0]), static_cast<std::uint32_t>(regs[1]),
            static_cast<std::uint32_t>(regs[2]), static_cast<std::uint32_t>(regs[3])};
#  else
    std::uint32_t eax = 0;
    std::uint32_t ebx = 0;
    std::uint32_t ecx = 0;
    std::uint32_t edx = 0;
    __asm__ __volatile__("cpuid"
                         : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                         : "a"(leaf), "c"(subleaf)
                         : "memory");
    return {eax, ebx, ecx, edx};
#  endif
#else
    (void)leaf;
    (void)subleaf;
    return {};
#endif
}

namespace detail {

// A CPUID request beyond the highest supported leaf does not answer zero: it
// answers the highest basic leaf again. On Sandy Bridge (max 0x0D) a blind
// cpuid(0x15) returns XSAVE data, which reads as a plausible frequency and
// would be believed. Ask only for leaves that exist.
inline std::uint32_t max_basic_leaf() noexcept {
    static const std::uint32_t leaf = cpuid(0, 0).eax;
    return leaf;
}

inline std::uint32_t max_extended_leaf() noexcept {
    static const std::uint32_t leaf = cpuid(0x80000000u, 0).eax;
    return leaf;
}

inline bool cpuid_has_basic(std::uint32_t leaf) noexcept { return leaf <= max_basic_leaf(); }

// Some CPUs report a maximum extended leaf below 0x80000000, which means no
// extended leaves at all rather than a wraparound.
inline bool cpuid_has_extended(std::uint32_t leaf) noexcept {
    return leaf >= 0x80000000u && leaf <= max_extended_leaf();
}

}  // namespace detail

inline bool has_rdtscp() noexcept {
    return detail::cpuid_has_extended(0x80000001u) && (cpuid(0x80000001u, 0).edx & (1u << 27)) != 0;
}

// CPUID.80000007H:EDX[8]: the TSC ticks at a fixed rate regardless of the core
// frequency, which is the only reason it can measure time at all.
inline bool has_invariant_tsc() noexcept {
    return detail::cpuid_has_extended(0x80000007u) && (cpuid(0x80000007u, 0).edx & (1u << 8)) != 0;
}

// ---------------------------------------------------------------------------
// The serialized pair
//
// start: lfence then rdtsc  — later instructions cannot move before the read.
// end:   rdtscp then lfence  — rdtscp waits for the work, the lfence keeps later
//                              work out of the window.
// Off x86-64 the two functions do not exist on purpose: code that reads "0
// ticks" on ARM64 compiles and lies. An omission is a compile error instead.
// ---------------------------------------------------------------------------
#if PATICK_ARCH_X86_64
inline std::uint64_t tsc_begin() noexcept {
#  if defined(_MSC_VER)
    _mm_lfence();
    return static_cast<std::uint64_t>(__rdtsc());
#  else
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    // One asm block: a separate lfence and rdtsc let the compiler put other work
    // between them, which is exactly what serialization is for.
    __asm__ __volatile__("lfence\n\trdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return (static_cast<std::uint64_t>(hi) << 32) | static_cast<std::uint64_t>(lo);
#  endif
}

inline std::uint64_t tsc_end(std::uint32_t* aux = nullptr) noexcept {
#  if defined(_MSC_VER)
    // __rdtscp writes TSC_AUX through its pointer: passing nullptr is an access
    // violation, not "ignore the value".
    unsigned aux_local = 0;
    unsigned* target = &aux_local;
    if (aux != nullptr) {
        target = reinterpret_cast<unsigned*>(aux);
    }
    // rdtscp is itself the fenced read: an lfence before it would put two
    // fences inside the measured window and make MSVC and the asm path measure
    // different pairs. Contract §5.2 asks for `rdtscp; lfence`.
    const auto ticks = __rdtscp(target);
    _mm_lfence();
    return static_cast<std::uint64_t>(ticks);
#  else
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    std::uint32_t cpu = 0;
    __asm__ __volatile__("rdtscp\n\tlfence" : "=a"(lo), "=d"(hi), "=c"(cpu) :: "memory");
    if (aux != nullptr) {
        *aux = cpu;
    }
    return (static_cast<std::uint64_t>(hi) << 32) | static_cast<std::uint64_t>(lo);
#  endif
}
#endif  // PATICK_ARCH_X86_64

// ---------------------------------------------------------------------------
// Reference clock
//
// A TSC is only worth something if something else says what a tick is worth.
// QPC is in ticks of its own frequency and is not the TSC; CLOCK_MONOTONIC is
// nanoseconds; cntvct_el0 ticks at cntfrq_el0.
// ---------------------------------------------------------------------------
struct reference_clock {
    const char* name;                  // "qpc" | "monotonic" | "cntvct" | "none"
    std::uint64_t hz;                  // ticks per second; 0 when unavailable
    std::uint64_t (*now)() noexcept;   // a tick of that clock, monotonic
};

namespace detail {

#if defined(_WIN32)
inline std::uint64_t qpc_now() noexcept {
    LARGE_INTEGER counter{};
    // Documented failure on hardware without a usable counter. Returning the
    // uninitialised value would make a stalled reference look like a slow one;
    // the calibration gives up on a reference that never advances.
    if (QueryPerformanceCounter(&counter) == 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(counter.QuadPart);
}

inline std::uint64_t qpc_hz() noexcept {
    // Asked once: it cannot change during the process. This is QPC's tick rate
    // (usually 10 MHz), never the TSC frequency — on Windows 8+ QPC is often
    // derived *from* the TSC, which is why a calibration against it is recorded
    // as what it is and not sold as an independent check.
    static const std::uint64_t hz = []() noexcept {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return static_cast<std::uint64_t>(frequency.QuadPart);
    }();
    return hz;
}
#endif

#if defined(__linux__)
inline std::uint64_t monotonic_now() noexcept {
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(ts.tv_sec) * 1'000'000'000ull +
           static_cast<std::uint64_t>(ts.tv_nsec);
}
#endif

#if PATICK_ARCH_AARCH64 && defined(__linux__)
// The virtual counter is the architectural time reference on ARM64 Linux;
// PMCCNTR_EL0 is a cycle counter and is not invariant, so it is not used.
//
// isb before the read: cntvct_el0 is not an ordered operation, and without it
// the counter can be sampled before the work it is meant to bracket. Linux does
// the same in its own read_sysreg path. The clobber keeps the compiler from
// moving the read either.
inline std::uint64_t cntvct_now() noexcept {
    std::uint64_t value = 0;
    __asm__ __volatile__("isb\n\tmrs %0, cntvct_el0" : "=r"(value) : : "memory");
    return value;
}

inline std::uint64_t cntfrq_hz() noexcept {
    std::uint64_t value = 0;
    __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
}
#endif

}  // namespace detail

inline reference_clock reference() noexcept {
#if defined(_WIN32)
    const std::uint64_t hz = detail::qpc_hz();
    if (hz != 0) {
        return {"qpc", hz, &detail::qpc_now};
    }
    return {"none", 0, nullptr};
#elif PATICK_ARCH_AARCH64 && defined(__linux__)
    const std::uint64_t hz = detail::cntfrq_hz();
    if (hz != 0) {
        return {"cntvct", hz, &detail::cntvct_now};
    }
    return {"monotonic", 1'000'000'000ull, &detail::monotonic_now};
#elif defined(__linux__)
    // clock_gettime(CLOCK_MONOTONIC) already counts nanoseconds.
    return {"monotonic", 1'000'000'000ull, &detail::monotonic_now};
#else
    return {"none", 0, nullptr};
#endif
}

}  // namespace patick
