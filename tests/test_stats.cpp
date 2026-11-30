// Statistics: Welford against a naive mean and variance, median, percentiles,
// spread, bucket edges. No clock and no duration.

#include <gtest/gtest.h>

#include <patick/stats.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace {

// Offset by 1e9 so a naive one-pass sum of squares would lose the variance.
std::vector<std::uint64_t> offset_samples() {
    std::vector<std::uint64_t> values;
    values.reserve(10'000);
    std::uint32_t state = 0x9e3779b9u;
    for (int i = 0; i < 10'000; ++i) {
        state = state * 1664525u + 1013904223u;
        values.push_back(1'000'000'000ull + (state >> 20));
    }
    return values;
}

}  // namespace

TEST(Welford, MatchesTheNaiveMeanAndVarianceOnTenThousandValues) {
    const std::vector<std::uint64_t> values = offset_samples();

    patick::stats::welford accumulator;
    for (const std::uint64_t value : values) accumulator.add(static_cast<double>(value));
    ASSERT_EQ(accumulator.count(), 10'000ull);

    // Two-pass in long double is the definition, with no cancellation.
    long double sum = 0.0L;
    for (const std::uint64_t value : values) sum += static_cast<long double>(value);
    const long double mean = sum / static_cast<long double>(values.size());
    long double squares = 0.0L;
    for (const std::uint64_t value : values) {
        const long double delta = static_cast<long double>(value) - mean;
        squares += delta * delta;
    }
    const long double variance = squares / static_cast<long double>(values.size() - 1);

    EXPECT_NEAR(accumulator.mean(), static_cast<double>(mean),
                std::fabs(static_cast<double>(mean)) * 1e-12);
    EXPECT_NEAR(accumulator.variance(), static_cast<double>(variance),
                static_cast<double>(variance) * 1e-9);
    EXPECT_NEAR(accumulator.population_variance(), static_cast<double>(variance) * 9'999.0 / 10'000.0,
                static_cast<double>(variance) * 1e-9);
}

TEST(Welford, HasNoSpreadWithFewerThanTwoSamples) {
    patick::stats::welford empty;
    EXPECT_EQ(empty.count(), 0ull);
    EXPECT_DOUBLE_EQ(empty.mean(), 0.0);
    EXPECT_DOUBLE_EQ(empty.variance(), 0.0);
    EXPECT_DOUBLE_EQ(empty.population_variance(), 0.0);

    patick::stats::welford one;
    one.add(42.0);
    EXPECT_DOUBLE_EQ(one.mean(), 42.0);
    EXPECT_DOUBLE_EQ(one.variance(), 0.0);
}

TEST(Welford, AConstantHasNoVariance) {
    patick::stats::welford constant;
    for (int i = 0; i < 100; ++i) constant.add(7.0);
    EXPECT_DOUBLE_EQ(constant.mean(), 7.0);
    EXPECT_DOUBLE_EQ(constant.variance(), 0.0);
}

TEST(Median, OddCountIsTheMiddleSample) {
    const std::array<std::uint64_t, 3> values{1, 2, 3};
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(std::span<const std::uint64_t>(values)), 2.0);

    const std::array<std::uint64_t, 5> wide{10, 20, 30, 40, 50};
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(std::span<const std::uint64_t>(wide)), 30.0);
}

TEST(Median, EvenCountAveragesTheTwoMiddleSamples) {
    const std::array<std::uint64_t, 4> values{1, 2, 3, 4};
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(std::span<const std::uint64_t>(values)), 2.5);

    const std::array<std::uint64_t, 2> pair{10, 20};
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(std::span<const std::uint64_t>(pair)), 15.0);
}

TEST(Median, DegenerateSpans) {
    const std::span<const std::uint64_t> empty;
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(empty), 0.0);
    const std::array<std::uint64_t, 1> single{7};
    EXPECT_DOUBLE_EQ(patick::stats::median_sorted(std::span<const std::uint64_t>(single)), 7.0);
}

TEST(Percentile, UsesR7LinearInterpolation) {
    // rank = p * (n - 1): p10 of 1..10 is 1 + 0.9 * (2 - 1) = 1.9.
    std::array<std::uint64_t, 10> values{};
    for (std::uint64_t i = 0; i < values.size(); ++i) values[i] = i + 1;
    const std::span<const std::uint64_t> sorted(values);

    EXPECT_DOUBLE_EQ(patick::stats::p10_sorted(sorted), 1.9);
    EXPECT_DOUBLE_EQ(patick::stats::p90_sorted(sorted), 9.1);

    std::array<std::uint64_t, 100> hundred{};
    for (std::uint64_t i = 0; i < hundred.size(); ++i) hundred[i] = i + 1;
    const std::span<const std::uint64_t> wide(hundred);
    EXPECT_DOUBLE_EQ(patick::stats::p10_sorted(wide), 10.9);
    EXPECT_DOUBLE_EQ(patick::stats::p90_sorted(wide), 90.1);
}

TEST(Percentile, ClampsAndHandlesAnEmptySpan) {
    const std::array<std::uint64_t, 4> values{5, 6, 7, 8};
    const std::span<const std::uint64_t> sorted(values);
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(sorted, 0.0), 5.0);
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(sorted, 1.0), 8.0);
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(sorted, -1.0), 5.0);
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(sorted, 2.0), 8.0);
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(sorted, std::nan("")), 5.0);

    const std::span<const std::uint64_t> empty;
    EXPECT_DOUBLE_EQ(patick::stats::percentile_sorted(empty, 0.5), 0.0);
}

TEST(Spread, IsMaxOverMinMinusOne) {
    const std::array<double, 3> equal{10.0, 10.0, 10.0};
    EXPECT_DOUBLE_EQ(patick::stats::spread(equal), 0.0);

    const std::array<double, 2> ten_percent{10.0, 11.0};
    EXPECT_NEAR(patick::stats::spread(ten_percent), 0.1, 1e-15);

    const std::array<double, 3> unordered{12.0, 10.0, 15.0};
    EXPECT_DOUBLE_EQ(patick::stats::spread(unordered), 0.5);

    const std::array<double, 1> single{10.0};
    EXPECT_DOUBLE_EQ(patick::stats::spread(single), 0.0);
    const std::span<const double> empty;
    EXPECT_DOUBLE_EQ(patick::stats::spread(empty), 0.0);
}

TEST(Spread, AZeroMedianMustBeRefusedBeforeTheSpread) {
    // 0 here means "the run measured nothing", not "the run was perfectly stable".
    const std::array<double, 2> all_zero{0.0, 0.0};
    EXPECT_DOUBLE_EQ(patick::stats::spread(all_zero), 0.0);
    const std::array<double, 2> with_zero{0.0, 5.0};
    EXPECT_TRUE(std::isinf(patick::stats::spread(with_zero)));
}

TEST(Buckets, EdgesAreExact) {
    using patick::stats::kShapeBuckets;
    using patick::stats::kShapeEdgeCount;

    EXPECT_EQ(kShapeBuckets, 257);
    EXPECT_EQ(kShapeEdgeCount, 258);

    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(0), 0.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(1), 1.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(2), 1.125);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(8), 1.875);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(9), 2.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(10), 2.25);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(17), 4.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(255), 3758096384.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(256), 4026531840.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(257), 4294967296.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(999), 4294967296.0);
    EXPECT_DOUBLE_EQ(patick::stats::bucket_edge(-3), 0.0);
}

TEST(Buckets, IndexFollowsTheEdges) {
    EXPECT_EQ(patick::stats::bucket_index(0), 0);
    EXPECT_EQ(patick::stats::bucket_index(1), 1);
    EXPECT_EQ(patick::stats::bucket_index(2), 9);
    EXPECT_EQ(patick::stats::bucket_index(3), 13);
    EXPECT_EQ(patick::stats::bucket_index(4), 17);
    // 1e9 is in [2^29 * 1.75, 2^29 * 1.875).
    EXPECT_EQ(patick::stats::bucket_index(1'000'000'000ull), 239);
    EXPECT_EQ(patick::stats::bucket_index(4'294'967'295ull), 256);
    EXPECT_EQ(patick::stats::bucket_index(4'294'967'296ull), 256);
    EXPECT_EQ(patick::stats::bucket_index(UINT64_MAX), 256);
}

TEST(Buckets, EveryEdgeStartsItsOwnBucket) {
    using patick::stats::bucket_edge;
    using patick::stats::bucket_index;
    using patick::stats::kShapeBuckets;

    EXPECT_EQ(bucket_index(0), 0);
    for (int b = 1; b < kShapeBuckets; ++b) {
        // Sub-buckets narrower than one nanosecond hold no integer sample.
        const auto low = static_cast<std::uint64_t>(std::ceil(bucket_edge(b)));
        const auto next = static_cast<std::uint64_t>(std::ceil(bucket_edge(b + 1)));
        if (low >= next) continue;
        EXPECT_EQ(bucket_index(low), b) << "bucket " << b << " low edge " << bucket_edge(b);
        EXPECT_EQ(bucket_index(next - 1), b) << "bucket " << b << " high " << next - 1;
    }
}
