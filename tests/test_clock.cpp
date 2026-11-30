// Clock layer: arithmetic, ordering, schema. No test here asserts a duration.

#include <gtest/gtest.h>

#include <patick/clock.hpp>

namespace patick_test {
extern bool hardware_skip;
}

namespace {

constexpr std::uint64_t kMeasuredTscHz = 3'695'994'810ull;  // arithmetic fixture, not a measurement

}  // namespace

TEST(TicksToNs, IdentityWhenHzIsOneBillion) {
    EXPECT_EQ(patick::ticks_to_ns(0, 1'000'000'000ull), 0ull);
    EXPECT_EQ(patick::ticks_to_ns(123'456'789ull, 1'000'000'000ull), 123'456'789ull);
}

TEST(TicksToNs, OneSecondOfMeasuredTscIsOneBillionNs) {
    EXPECT_EQ(patick::ticks_to_ns(kMeasuredTscHz, kMeasuredTscHz), 1'000'000'000ull);
}

TEST(TicksToNs, OneHourStaysExact) {
    EXPECT_EQ(patick::ticks_to_ns(kMeasuredTscHz * 3600ull, kMeasuredTscHz),
              3'600'000'000'000ull);
}

TEST(TicksToNs, HandlesTheOverflowEdge) {
    // Product is 1.1e21, past 2^64.
    EXPECT_EQ(patick::ticks_to_ns(1ull << 40, 1ull << 30), 1'024'000'000'000ull);
}

TEST(TicksToNs, SaturatesWhenTheQuotientDoesNotFit) {
    EXPECT_EQ(patick::ticks_to_ns(UINT64_MAX, 1'000'000'000ull - 1), UINT64_MAX);
}

TEST(TicksToNs, IsNonDecreasingInTicks) {
    std::uint64_t previous = 0;
    for (std::uint64_t ticks = 0; ticks < 1'000'000ull; ticks += 977ull) {
        const std::uint64_t ns = patick::ticks_to_ns(ticks, kMeasuredTscHz);
        ASSERT_GE(ns, previous);
        previous = ns;
    }
}

TEST(TicksToNs, ZeroHzProducesZero) {
    EXPECT_EQ(patick::ticks_to_ns(1'000'000'000ull, 0), 0ull);
}

TEST(EstimateHz, RecoversAnExactFrequency) {
    const patick::hz_estimate exact =
        patick::estimate_hz(kMeasuredTscHz, 1'000'000'000ull, kMeasuredTscHz);
    EXPECT_EQ(exact.hz, kMeasuredTscHz);
    EXPECT_TRUE(exact.ppm_known);
    EXPECT_DOUBLE_EQ(exact.ppm, 0.0);
}

TEST(EstimateHz, ReportsTheGapAgainstANominalRate) {
    // 3.696 GHz measured against a 3.66 GHz nameplate.
    const patick::hz_estimate off =
        patick::estimate_hz(kMeasuredTscHz, 1'000'000'000ull, 3'660'000'000ull);
    EXPECT_EQ(off.hz, kMeasuredTscHz);
    EXPECT_TRUE(off.ppm_known);
    EXPECT_NEAR(off.ppm, 9'834.6, 1.0);
}

TEST(EstimateHz, HasNoPpmWithoutANominal) {
    const patick::hz_estimate estimate =
        patick::estimate_hz(kMeasuredTscHz, 1'000'000'000ull, 0);
    EXPECT_EQ(estimate.hz, kMeasuredTscHz);
    EXPECT_FALSE(estimate.ppm_known);
    EXPECT_DOUBLE_EQ(estimate.ppm, 0.0);
}

TEST(Clock, CpuidNominalIsEitherZeroOrAPlausibleRate) {
    const std::uint64_t hz = patick::nominal_tsc_hz();
    if (hz == 0) {
        SUCCEED();
        return;
    }
    EXPECT_GE(hz, 100'000'000ull);
    EXPECT_LE(hz, 10'000'000'000ull);
}

TEST(Clock, CpuidDecodeIgnoresALeafBeyondTheMaximum) {
    // Sandy Bridge max basic leaf 0x0D: 832 * 832 / 576 = 1202 looks like a rate.
    const patick::cpuid_result xsave_data{576, 832, 832, 0};
    const patick::detail::nominal_tsc decoded =
        patick::detail::decode_tsc_nominal(0x0Du, xsave_data, {});
    EXPECT_EQ(decoded.hz, 0ull);
    EXPECT_TRUE(decoded.source == patick::calibration_source::none);
}

TEST(Clock, CpuidDecodeAcceptsARealLeaf15) {
    const patick::cpuid_result leaf15{1, 154, 24'000'000, 0};
    const patick::detail::nominal_tsc decoded =
        patick::detail::decode_tsc_nominal(0x16u, leaf15, {});
    EXPECT_EQ(decoded.hz, 3'696'000'000ull);
    EXPECT_TRUE(decoded.source == patick::calibration_source::cpuid_15h);
}

TEST(Clock, CpuidDecodeRejectsAnImplausibleRate) {
    const patick::cpuid_result leaf16{20, 0, 0, 0};
    EXPECT_EQ(patick::detail::decode_tsc_nominal(0x16u, {}, leaf16).hz, 0ull);
}

TEST(Clock, InitSelectsAndRecordsOneClock) {
    const patick::clock_info& ci = patick::clock::init();
    const patick::reference_clock ref = patick::reference();
    EXPECT_NE(ci.name, nullptr);

    if (ci.hz == 0) {
        EXPECT_TRUE(ci.source == patick::clock_source::none);
    } else {
        EXPECT_TRUE(ci.source != patick::clock_source::none);
        EXPECT_EQ(ci.to_ns(ci.hz), 1'000'000'000ull);
    }

    if (ci.source == patick::clock_source::tsc) {
        EXPECT_TRUE(ci.invariant_tsc);
        EXPECT_TRUE(ci.rdtscp);
        EXPECT_GE(ci.hz, 100'000'000ull);
        EXPECT_LE(ci.hz, 10'000'000'000ull);
    }

    if (ci.source == patick::clock_source::qpc || ci.source == patick::clock_source::monotonic ||
        ci.source == patick::clock_source::cntvct) {
        EXPECT_EQ(ci.hz, ref.hz);
    }

    EXPECT_EQ(&patick::clock::init(), &patick::clock::init());
}

#if PATICK_ARCH_X86_64
TEST(Tsc, OneMillionReadsAreMonotonic) {
    if (!patick::has_rdtscp() || !patick::has_invariant_tsc()) {
        patick_test::hardware_skip = true;
        GTEST_SKIP() << "no invariant TSC or no RDTSCP: the TSC clock is not usable here";
    }
    std::uint64_t previous = 0;
    for (int i = 0; i < 1'000'000; ++i) {
        // Both halves of the pair, alternating.
        const std::uint64_t begin = patick::tsc_begin();
        std::uint32_t aux = 0;
        const std::uint64_t end = patick::tsc_end(&aux);
        ASSERT_GE(end, begin);
        ASSERT_GE(begin, previous);
        previous = end;
    }
}

TEST(Clock, ConversionMatchesTheReferenceOverFiftyMilliseconds) {
    const patick::clock_info& ci = patick::clock::init();
    const patick::reference_clock ref = patick::reference();
    if (ci.source != patick::clock_source::tsc || ci.hz == 0 || ref.hz == 0 || ref.now == nullptr) {
        patick_test::hardware_skip = true;
        GTEST_SKIP() << "needs a calibrated TSC and a reference clock";
    }

    const std::uint64_t ref_start = ref.now();
    const std::uint64_t tsc_start = patick::tsc_begin();
    // Bounded, so a frozen reference fails instead of hanging until the ctest timeout.
    constexpr int kMaxWindowAttempts = 20'000'000;
    std::uint64_t ref_end = ref_start;
    for (int attempt = 0; attempt < kMaxWindowAttempts; ++attempt) {
        ref_end = ref.now();
        if (ref_end - ref_start >= ref.hz / 20) {
            break;
        }
    }
    const std::uint64_t tsc_stop = patick::tsc_end();
    const std::uint64_t ref_stop = ref.now();
    ASSERT_GE(ref_stop - ref_start, ref.hz / 20) << "the reference clock stopped advancing";

    const std::uint64_t tsc_ns = ci.to_ns(tsc_stop - tsc_start);
    const std::uint64_t ref_ns = patick::ticks_to_ns(ref_stop - ref_start, ref.hz);
    ASSERT_GT(ref_ns, 0ull);

    const double ratio = static_cast<double>(tsc_ns) / static_cast<double>(ref_ns);
    EXPECT_NEAR(ratio, 1.0, 0.005);
}
#endif  // PATICK_ARCH_X86_64

namespace {

// Synthetic references: a frozen clock, a free-running one, a backwards one.
std::uint64_t g_synthetic_calls = 0;

std::uint64_t synthetic_never_moves() noexcept { return 42ull; }

std::uint64_t synthetic_free_running() noexcept { return ++g_synthetic_calls; }

std::uint64_t synthetic_backwards() noexcept { return 1'000ull - (++g_synthetic_calls); }

#if PATICK_ARCH_X86_64
std::uint64_t synthetic_one_then_stall() noexcept {
    const std::uint64_t tick = g_synthetic_calls == 0 ? 0ull : 1ull;
    ++g_synthetic_calls;
    return tick;
}
#endif

}  // namespace

TEST(ReferenceClock, AReferenceMustBeSeenAdvancingToCount) {
    g_synthetic_calls = 0;
    const patick::reference_clock stalled{"synthetic", 1'000'000'000ull, &synthetic_never_moves};
    EXPECT_FALSE(patick::detail::reference_advances(stalled));

    g_synthetic_calls = 0;
    const patick::reference_clock moving{"synthetic", 1'000'000'000ull, &synthetic_free_running};
    EXPECT_TRUE(patick::detail::reference_advances(moving));

    // Changing is not advancing: counting down passes a `!=` check.
    g_synthetic_calls = 0;
    const patick::reference_clock backwards{"synthetic", 1'000'000'000ull, &synthetic_backwards};
    EXPECT_FALSE(patick::detail::reference_advances(backwards));

    const patick::reference_clock absent{"none", 0, nullptr};
    EXPECT_FALSE(patick::detail::reference_advances(absent));
}

#if PATICK_ARCH_X86_64
TEST(Clock, AReferenceThatNeverMovesYieldsNoRate) {
    const patick::reference_clock stalled{"synthetic", 1'000'000'000ull, &synthetic_never_moves};
    EXPECT_EQ(patick::detail::measure_tsc_hz(stalled, 0).hz, 0ull);
}

TEST(Clock, AStallingReferenceYieldsNoRateInsteadOfAnAbsurdOne) {
    // Moves once then freezes, so the loop burns its budget and the rate comes
    // out around 1e17 Hz unless the band rejects it.
    g_synthetic_calls = 0;
    const patick::reference_clock stalling{"synthetic", 1'000'000'000ull,
                                           &synthetic_one_then_stall};
    EXPECT_EQ(patick::detail::measure_tsc_hz(stalling, 0).hz, 0ull);
}
#endif  // PATICK_ARCH_X86_64

TEST(ReferenceClock, OneHundredThousandReadsAreMonotonic) {
    const patick::reference_clock ref = patick::reference();
    if (ref.hz == 0 || ref.now == nullptr) {
        patick_test::hardware_skip = true;
        GTEST_SKIP() << "no reference clock on this platform";
    }
    std::uint64_t previous = ref.now();
    for (int i = 0; i < 100'000; ++i) {
        const std::uint64_t current = ref.now();
        ASSERT_GE(current, previous);
        previous = current;
    }
}
