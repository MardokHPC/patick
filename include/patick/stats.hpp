#pragma once
// Statistics of one run: Welford, percentiles, spread, shape buckets. Pure.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>

namespace patick::stats {

/// One-pass mean and variance.
struct welford {
    void add(double x) noexcept {
        ++n_;
        const double delta = x - mean_;
        mean_ += delta / static_cast<double>(n_);
        m2_ += delta * (x - mean_);
    }

    std::uint64_t count() const noexcept { return n_; }
    double mean() const noexcept { return n_ == 0 ? 0.0 : mean_; }
    double m2() const noexcept { return m2_; }
    /// Sample variance (n - 1); zero with fewer than two samples.
    double variance() const noexcept { return n_ < 2 ? 0.0 : m2_ / static_cast<double>(n_ - 1); }
    double population_variance() const noexcept {
        return n_ == 0 ? 0.0 : m2_ / static_cast<double>(n_);
    }

private:
    std::uint64_t n_ = 0;
    double mean_ = 0.0;
    double m2_ = 0.0;
};

/// Linear interpolation between closest ranks (R-7): rank = p * (n - 1).
template <class T>
    requires std::is_arithmetic_v<T>
inline double percentile_sorted(std::span<const T> sorted, double p) noexcept {
    const std::size_t n = sorted.size();
    if (n == 0) return 0.0;
    // Negated comparisons send a NaN p to the minimum instead of a wild index.
    if (!(p > 0.0)) return static_cast<double>(sorted.front());
    if (!(p < 1.0)) return static_cast<double>(sorted.back());
    const double rank = p * static_cast<double>(n - 1);
    const std::size_t lower = static_cast<std::size_t>(rank);
    const double frac = rank - static_cast<double>(lower);
    const double a = static_cast<double>(sorted[lower]);
    if (frac == 0.0 || lower + 1 >= n) return a;
    const double b = static_cast<double>(sorted[lower + 1]);
    return a + frac * (b - a);
}

template <class T>
    requires std::is_arithmetic_v<T>
inline double median_sorted(std::span<const T> sorted) noexcept {
    return percentile_sorted(sorted, 0.5);
}

template <class T>
    requires std::is_arithmetic_v<T>
inline double p10_sorted(std::span<const T> sorted) noexcept {
    return percentile_sorted(sorted, 0.10);
}

template <class T>
    requires std::is_arithmetic_v<T>
inline double p90_sorted(std::span<const T> sorted) noexcept {
    return percentile_sorted(sorted, 0.90);
}

/// max / min - 1 across runs; infinity when a positive maximum sits over a zero minimum.
/// A zero median is a measurement that did not happen and must be refused before this call.
inline double spread(std::span<const double> medians) noexcept {
    if (medians.size() < 2) return 0.0;
    double lo = medians.front();
    double hi = medians.front();
    for (const double value : medians) {
        if (value < lo) lo = value;
        if (value > hi) hi = value;
    }
    if (lo == 0.0) return hi == 0.0 ? 0.0 : std::numeric_limits<double>::infinity();
    return hi / lo - 1.0;
}

// Log2 octaves with three mantissa bits; bucket 0 is [0, 1) ns.
inline constexpr int kShapeSubBuckets = 8;
inline constexpr int kShapeOctaves = 32;
inline constexpr int kShapeBuckets = kShapeOctaves * kShapeSubBuckets + 1;
inline constexpr int kShapeEdgeCount = kShapeBuckets + 1;

/// Lower edge of `index`, exactly; clamped to [0, 2^32].
constexpr double bucket_edge(int index) noexcept {
    if (index <= 0) return 0.0;
    const int capped = index < kShapeEdgeCount ? index : kShapeEdgeCount - 1;
    const int exponent = (capped - 1) / kShapeSubBuckets;
    const int sub = (capped - 1) % kShapeSubBuckets;
    double value = static_cast<double>(kShapeSubBuckets + sub) /
                   static_cast<double>(kShapeSubBuckets);
    // std::ldexp is not constexpr in C++20; the factor is a power of two anyway.
    for (int i = 0; i < exponent; ++i) value *= 2.0;
    return value;
}

inline int bucket_index(std::uint64_t ns) noexcept {
    if (ns == 0) return 0;
    const int exponent = std::bit_width(ns) - 1;
    if (exponent >= kShapeOctaves) return kShapeBuckets - 1;
    const std::uint64_t base = std::uint64_t{1} << exponent;
    const int sub = static_cast<int>(((ns - base) << 3) >> exponent);
    return 1 + exponent * kShapeSubBuckets + sub;
}

}  // namespace patick::stats
