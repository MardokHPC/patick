#pragma once
// The recorder that owns the samples, the RAII scope, and bench().

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

#include <patick/clock.hpp>
#include <patick/protocol.hpp>
#include <patick/stats.hpp>
#include <patick/tsc.hpp>

namespace patick {

struct clock_pair {
    const char* name = "none";
    std::uint64_t hz = 0;
    std::uint64_t (*begin)() noexcept = nullptr;
    std::uint64_t (*end)() noexcept = nullptr;
};

#if PATICK_ARCH_X86_64
// tsc_end takes an optional aux pointer; the pair needs a nullary function.
inline std::uint64_t tsc_pair_end() noexcept { return tsc_end(); }
#endif

/// The pair clock::init() selected, as the two reads a scope needs.
inline clock_pair selected_clock() noexcept {
    [[maybe_unused]] const clock_info& info = clock::init();
#if PATICK_ARCH_X86_64
    if (info.source == clock_source::tsc && info.hz != 0) {
        return {"tsc", info.hz, &tsc_begin, &tsc_pair_end};
    }
#endif
    const reference_clock ref = reference();
    if (ref.hz != 0 && ref.now != nullptr) {
        return {ref.name, ref.hz, ref.now, ref.now};
    }
    return {"none", 0, nullptr, nullptr};
}

/// One run's statistics. `elapsed_ns` is set by bench(); `dropped` counts refused samples.
struct Measurement {
    /// The caller's label; it must outlive the measurement.
    const char* label = "";
    /// The protocol field the run violated; ok() when it met both minimums.
    protocol_check protocol;
    /// False when there was no clock to read: the run measured nothing.
    bool clock_readable = true;
    std::uint64_t samples = 0;
    std::uint64_t dropped = 0;
    std::uint64_t zeros = 0;
    std::uint64_t elapsed_ns = 0;
    double min_ns = 0.0;
    double p10_ns = 0.0;
    double median_ns = 0.0;
    double p90_ns = 0.0;
    double max_ns = 0.0;
    double mean_ns = 0.0;
    double variance_ns = 0.0;
    /// Log2 shape histogram of the samples, indexable with stats::bucket_index.
    std::array<std::uint64_t, stats::kShapeBuckets> buckets{};
};

/// The protocol field a run violates; the cap is checked first because it cuts the run.
inline protocol_check run_verdict(const protocol& p, std::uint64_t samples,
                                  std::uint64_t elapsed_ns) noexcept {
    if (elapsed_ns >= p.max_run_ns) return {protocol_error::max_run_ns};
    if (elapsed_ns < p.min_run_ns) return {protocol_error::min_run_ns};
    if (samples < p.min_samples) return {protocol_error::min_samples};
    return {};
}

inline constexpr std::size_t kDefaultRecorderSamples = 1024;
inline constexpr std::size_t kBenchSamples = 4'194'304;

class Recorder {
public:
    explicit Recorder(const char* label, const protocol& p = protocol::defaults(),
                      std::size_t capacity = kDefaultRecorderSamples)
        : Recorder(label, selected_clock(), p, capacity) {}

    /// Allocates the buffer here, once; a scope never allocates.
    Recorder(const char* label, const clock_pair& clock,
             const protocol& p = protocol::defaults(),
             std::size_t capacity = kDefaultRecorderSamples)
        : label_(label == nullptr ? "" : label),
          clock_(clock),
          protocol_(p),
          capacity_(capacity == 0 ? 1 : capacity),
          samples_(new std::uint64_t[capacity == 0 ? 1 : capacity]) {}

    // scope holds a reference to clock(): a move would leave it on the source.
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    Recorder(Recorder&&) = delete;
    Recorder& operator=(Recorder&&) = delete;

    /// One write between two clock reads; called by scope.
    void record(std::uint64_t ticks) noexcept {
        if (count_ == capacity_) {
            ++dropped_;
            return;
        }
        const std::uint64_t ns = clock_.hz == 0 ? 0 : ticks_to_ns(ticks, clock_.hz);
        samples_[count_++] = ns;
        if (ns == 0) ++zeros_;
    }

    /// Sorts the buffer in place and summarises it.
    Measurement measurement() noexcept {
        Measurement m;
        m.label = label_;
        m.samples = count_;
        m.dropped = dropped_;
        m.zeros = zeros_;
        if (count_ == 0) return m;
        std::sort(samples_.get(), samples_.get() + count_);
        const std::span<const std::uint64_t> sorted(samples_.get(),
                                                    static_cast<std::size_t>(count_));
        m.min_ns = static_cast<double>(sorted.front());
        m.max_ns = static_cast<double>(sorted.back());
        m.p10_ns = stats::p10_sorted(sorted);
        m.median_ns = stats::median_sorted(sorted);
        m.p90_ns = stats::p90_sorted(sorted);
        stats::welford accumulator;
        for (const std::uint64_t ns : sorted) {
            accumulator.add(static_cast<double>(ns));
            ++m.buckets[static_cast<std::size_t>(stats::bucket_index(ns))];
        }
        m.mean_ns = accumulator.mean();
        m.variance_ns = accumulator.variance();
        return m;
    }

    void reset() noexcept {
        count_ = 0;
        dropped_ = 0;
        zeros_ = 0;
    }

    const char* label() const noexcept { return label_; }
    const clock_pair& clock() const noexcept { return clock_; }
    const protocol& config() const noexcept { return protocol_; }
    std::uint64_t samples() const noexcept { return count_; }
    std::uint64_t dropped() const noexcept { return dropped_; }
    std::uint64_t capacity() const noexcept { return capacity_; }

private:
    const char* label_;
    clock_pair clock_;
    protocol protocol_;
    std::uint64_t capacity_;
    std::unique_ptr<std::uint64_t[]> samples_;
    std::uint64_t count_ = 0;
    std::uint64_t dropped_ = 0;
    std::uint64_t zeros_ = 0;
};

class scope {
public:
    explicit scope(Recorder& recorder) noexcept : recorder_(recorder), clock_(recorder.clock()) {
        armed_ = clock_.begin != nullptr && clock_.end != nullptr && clock_.hz != 0;
        if (armed_) start_ = clock_.begin();
    }

    ~scope() noexcept {
        if (!armed_) return;
        const std::uint64_t stop = clock_.end();
        // A backwards read must not wrap into a 584-year sample.
        recorder_.record(stop >= start_ ? stop - start_ : 0);
    }

    scope(const scope&) = delete;
    scope& operator=(const scope&) = delete;
    scope(scope&&) = delete;
    scope& operator=(scope&&) = delete;

private:
    Recorder& recorder_;
    const clock_pair& clock_;
    std::uint64_t start_ = 0;
    bool armed_ = false;
};

/// Fills one run to the protocol minimums or the 2 s cap; the cap is checked between calls.
template <class Callable>
Measurement bench(const char* label, Callable&& callable, const clock_pair& clock,
                  const protocol& p = protocol::defaults(),
                  std::size_t capacity = kBenchSamples) {
    Measurement refused;
    refused.label = label == nullptr ? "" : label;
    const protocol_check valid = p.validate();
    if (!valid.ok()) {
        refused.protocol = valid;
        return refused;
    }
    if (clock.begin == nullptr || clock.end == nullptr || clock.hz == 0) {
        refused.clock_readable = false;
        return refused;
    }

    Recorder recorder(refused.label, clock, p, capacity);
    const std::uint64_t start = clock.begin();
    std::uint64_t elapsed_ns = 0;
    for (;;) {
        {
            scope sample(recorder);
            callable();
        }
        // Read the span before the full-buffer exit, or it is one iteration stale.
        const std::uint64_t now = clock.end();
        elapsed_ns = now >= start ? ticks_to_ns(now - start, clock.hz) : 0;
        if (recorder.dropped() != 0) break;
        if (recorder.samples() >= p.min_samples && elapsed_ns >= p.min_run_ns) break;
        if (elapsed_ns >= p.max_run_ns) break;
    }
    Measurement m = recorder.measurement();
    m.elapsed_ns = elapsed_ns;
    m.protocol = run_verdict(p, m.samples, elapsed_ns);
    return m;
}

template <class Callable>
Measurement bench(const char* label, Callable&& callable) {
    return bench(label, std::forward<Callable>(callable), selected_clock());
}

}  // namespace patick
