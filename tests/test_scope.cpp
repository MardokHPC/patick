// Recorder, scope and bench() against a fake clock. This TU replaces operator
// new so "zero allocations per scope" is counted; no test measures a real time.

#include <gtest/gtest.h>

#include <patick/scope.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

// Counts every new/new[] this file defines; aligned new and CRT-internal malloc are not seen.
std::size_t g_allocations = 0;

namespace {
void* counted_alloc(std::size_t size) {
    ++g_allocations;
    return std::malloc(size == 0 ? 1 : size);
}
}  // namespace

void* operator new(std::size_t size) {
    if (void* p = counted_alloc(size)) return p;
    throw std::bad_alloc();
}

// Every form allocates through malloc so the matching delete is a plain free.
void* operator new[](std::size_t size) { return counted_alloc(size); }

void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return counted_alloc(size); }

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return counted_alloc(size); }

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

// One tick is one nanosecond.
std::uint64_t g_now = 0;
std::uint64_t g_step = 1;
std::uint64_t g_table[16]{};
std::size_t g_table_index = 0;

std::uint64_t fake_begin() noexcept { return g_now; }

std::uint64_t fake_end() noexcept {
    g_now += g_step;
    return g_now;
}

std::uint64_t fake_end_from_table() noexcept {
    g_now += g_table[g_table_index % 16];
    ++g_table_index;
    return g_now;
}

patick::clock_pair fake_clock() { return {"fake", 1'000'000'000ull, &fake_begin, &fake_end}; }

patick::clock_pair fake_table_clock() {
    return {"fake", 1'000'000'000ull, &fake_begin, &fake_end_from_table};
}

std::uint64_t ahead_clock() noexcept { return 100; }
std::uint64_t behind_clock() noexcept { return 50; }

void reset_fake(std::uint64_t step = 1) {
    g_now = 0;
    g_step = step;
    g_table_index = 0;
    for (std::uint64_t& value : g_table) value = 0;
}

struct counting_callable {
    int* calls;
    void operator()() const noexcept { ++*calls; }
};

}  // namespace

TEST(Recorder, AllocatesOnceAndTheScopeNeverDoes) {
    reset_fake(7);
    const std::size_t before_construction = g_allocations;
    patick::Recorder recorder("alloc", fake_clock(), patick::protocol::defaults(), 128);
    EXPECT_EQ(g_allocations, before_construction + 1) << "the buffer is the one allocation";

    const std::size_t before_loop = g_allocations;
    for (int i = 0; i < 100; ++i) {
        patick::scope sample(recorder);
    }
    EXPECT_EQ(g_allocations, before_loop) << "a scope must not allocate";

    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(g_allocations, before_loop) << "measurement() sorts in place";
    EXPECT_EQ(m.samples, 100ull);
    EXPECT_EQ(recorder.samples(), 100ull);
}

TEST(Scope, WritesOneSamplePerScope) {
    reset_fake(250);
    patick::Recorder recorder("one", fake_clock(), patick::protocol::defaults(), 8);
    {
        patick::scope sample(recorder);
    }
    ASSERT_EQ(recorder.samples(), 1ull);
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 1ull);
    EXPECT_DOUBLE_EQ(m.min_ns, 250.0);
    EXPECT_DOUBLE_EQ(m.median_ns, 250.0);
    EXPECT_DOUBLE_EQ(m.max_ns, 250.0);
    EXPECT_EQ(m.zeros, 0ull);
    EXPECT_STREQ(m.label, "one");
}

TEST(Scope, ABackwardsClockRecordsZeroInsteadOfAWrappedSample) {
    patick::Recorder recorder("backwards",
                              patick::clock_pair{"broken", 1'000'000'000ull, &ahead_clock, &behind_clock},
                              patick::protocol::defaults(), 4);
    { patick::scope sample(recorder); }
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 1ull);
    EXPECT_DOUBLE_EQ(m.max_ns, 0.0);
    EXPECT_EQ(m.zeros, 1ull);
}

TEST(Scope, AClockWithNoReadRecordsNothingInsteadOfZeroNanoseconds) {
    patick::Recorder recorder("none", patick::clock_pair{"none", 0, nullptr, nullptr},
                              patick::protocol::defaults(), 4);
    { patick::scope sample(recorder); }
    EXPECT_EQ(recorder.samples(), 0ull);
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 0ull);
    EXPECT_DOUBLE_EQ(m.median_ns, 0.0);
}

TEST(Recorder, DropsAndCountsWhenTheCapacityIsExhausted) {
    reset_fake(1);
    patick::Recorder recorder("small", fake_clock(), patick::protocol::defaults(), 4);
    for (int i = 0; i < 10; ++i) {
        patick::scope sample(recorder);
    }
    EXPECT_EQ(recorder.samples(), 4ull);
    EXPECT_EQ(recorder.dropped(), 6ull);
    EXPECT_EQ(recorder.capacity(), 4ull);
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 4ull);
    EXPECT_EQ(m.dropped, 6ull);
}

TEST(Recorder, ResetKeepsTheBuffer) {
    reset_fake(3);
    patick::Recorder recorder("reset", fake_clock(), patick::protocol::defaults(), 4);
    {
        patick::scope a(recorder);
        patick::scope b(recorder);
    }
    ASSERT_EQ(recorder.samples(), 2ull);
    const std::size_t before = g_allocations;
    recorder.reset();
    EXPECT_EQ(recorder.samples(), 0ull);
    EXPECT_EQ(recorder.dropped(), 0ull);
    { patick::scope c(recorder); }
    EXPECT_EQ(recorder.samples(), 1ull);
    EXPECT_EQ(g_allocations, before);
    EXPECT_EQ(recorder.measurement().samples, 1ull);
}

TEST(Recorder, MeasurementSortsAndSummarisesTheSamples) {
    reset_fake();
    // 100, 90, ... 10 ns: the reversed table proves the in-place sort runs.
    for (int i = 0; i < 10; ++i) g_table[i] = static_cast<std::uint64_t>(100 - i * 10);
    patick::Recorder recorder("ramp", fake_table_clock(), patick::protocol::defaults(), 10);
    for (int i = 0; i < 10; ++i) {
        patick::scope sample(recorder);
    }
    const patick::Measurement m = recorder.measurement();
    ASSERT_EQ(m.samples, 10ull);
    EXPECT_DOUBLE_EQ(m.min_ns, 10.0);
    EXPECT_DOUBLE_EQ(m.p10_ns, 19.0);
    EXPECT_DOUBLE_EQ(m.median_ns, 55.0);
    EXPECT_DOUBLE_EQ(m.p90_ns, 91.0);
    EXPECT_DOUBLE_EQ(m.max_ns, 100.0);
    EXPECT_DOUBLE_EQ(m.mean_ns, 55.0);
    // 2 * (45^2 + 35^2 + 25^2 + 15^2 + 5^2) / 9
    EXPECT_NEAR(m.variance_ns, 916.6666666666666, 1e-9);
    EXPECT_EQ(m.zeros, 0ull);
}

TEST(Recorder, CountsZeroNanosecondSamples) {
    reset_fake(0);
    patick::Recorder recorder("zeros", fake_clock(), patick::protocol::defaults(), 8);
    for (int i = 0; i < 5; ++i) {
        patick::scope sample(recorder);
    }
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 5ull);
    EXPECT_EQ(m.zeros, 5ull);
    EXPECT_DOUBLE_EQ(m.median_ns, 0.0);
}

// The histogram is the report's, so it has to agree with the samples it counts.
TEST(Recorder, HistogramSumsToTheSampleCount) {
    reset_fake();
    for (int i = 0; i < 10; ++i) g_table[i] = static_cast<std::uint64_t>(100 - i * 10);
    patick::Recorder recorder("hist", fake_table_clock(), patick::protocol::defaults(), 10);
    for (int i = 0; i < 10; ++i) {
        patick::scope sample(recorder);
    }
    const patick::Measurement m = recorder.measurement();
    ASSERT_EQ(m.samples, 10ull);

    std::uint64_t total = 0;
    int occupied = 0;
    for (const std::uint64_t count : m.buckets) {
        total += count;
        if (count != 0) ++occupied;
    }
    EXPECT_EQ(total, m.samples);
    EXPECT_EQ(occupied, 10) << "ten distinct values land in ten buckets";
}

TEST(Recorder, AKnownSampleLandsInItsBucket) {
    reset_fake(250);
    patick::Recorder recorder("bucket", fake_clock(), patick::protocol::defaults(), 4);
    {
        patick::scope sample(recorder);
    }
    const patick::Measurement m = recorder.measurement();
    const int index = patick::stats::bucket_index(250);
    EXPECT_EQ(m.buckets[static_cast<std::size_t>(index)], 1ull);
    EXPECT_LE(patick::stats::bucket_edge(index), 250.0);
    EXPECT_GT(patick::stats::bucket_edge(index + 1), 250.0);

    std::uint64_t total = 0;
    for (const std::uint64_t count : m.buckets) total += count;
    EXPECT_EQ(total, 1ull);
}

// reset() leaves no samples, so the next measurement starts with an empty histogram.
TEST(Recorder, ResetLeavesAnEmptyHistogram) {
    reset_fake(250);
    patick::Recorder recorder("reset-hist", fake_clock(), patick::protocol::defaults(), 4);
    {
        patick::scope sample(recorder);
    }
    const std::size_t expected = static_cast<std::size_t>(patick::stats::bucket_index(250));
    EXPECT_EQ(recorder.measurement().buckets[expected], 1ull);

    recorder.reset();
    const patick::Measurement m = recorder.measurement();
    EXPECT_EQ(m.samples, 0ull);
    std::uint64_t total = 0;
    for (const std::uint64_t count : m.buckets) total += count;
    EXPECT_EQ(total, 0ull);
}

// The verdict table, independent of any clock.
TEST(RunVerdict, NamesTheFieldTheRunViolates) {
    const patick::protocol p = patick::protocol::defaults();
    EXPECT_TRUE(patick::run_verdict(p, 100, 100'000'000).ok());
    EXPECT_TRUE(patick::run_verdict(p, 100, 1'000'000'000).ok());

    const patick::protocol_check few = patick::run_verdict(p, 99, 1'000'000'000);
    EXPECT_TRUE(few.error == patick::protocol_error::min_samples);

    const patick::protocol_check short_run = patick::run_verdict(p, 100, 99'999'999);
    EXPECT_TRUE(short_run.error == patick::protocol_error::min_run_ns);
    EXPECT_STREQ(short_run.field(), "min_run_ns");

    const patick::protocol_check capped = patick::run_verdict(p, 1, 2'000'000'000);
    EXPECT_TRUE(capped.error == patick::protocol_error::max_run_ns);
}

TEST(Bench, StopsWhenBothProtocolMinimumsAreMet) {
    reset_fake(1'000'000);  // 1 ms per sample
    int calls = 0;
    const patick::Measurement m =
        patick::bench("bench-min", counting_callable{&calls}, fake_clock());
    // The span is read with one extra end() per iteration, hence 200 ms.
    EXPECT_EQ(m.samples, 100ull);
    EXPECT_EQ(calls, 100);
    EXPECT_EQ(m.dropped, 0ull);
    EXPECT_EQ(m.elapsed_ns, 200'000'000ull);
    EXPECT_DOUBLE_EQ(m.median_ns, 1'000'000.0);
    EXPECT_STREQ(m.label, "bench-min");
    EXPECT_TRUE(m.protocol.ok());
    EXPECT_TRUE(m.clock_readable);
}

TEST(Bench, StopsAtTheTwoSecondCapAndSaysSo) {
    reset_fake(1'000'000'000);  // a 1 s callable: the cap is checked between calls
    int calls = 0;
    const patick::Measurement m =
        patick::bench("bench-cap", counting_callable{&calls}, fake_clock());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(m.samples, 1ull);
    EXPECT_GE(m.elapsed_ns, patick::protocol::defaults().max_run_ns);
    EXPECT_TRUE(m.protocol.error == patick::protocol_error::max_run_ns);
    EXPECT_STREQ(m.protocol.field(), "max_run_ns");
    EXPECT_STREQ(m.label, "bench-cap");
}

TEST(Bench, AOneNanosecondCallableIsNotAValidRun) {
    // 1 ns per sample: the buffer fills in microseconds and min_run_ns is unmet.
    reset_fake(1);
    int calls = 0;
    const patick::Measurement m =
        patick::bench("bench-full", counting_callable{&calls}, fake_clock(),
                      patick::protocol::defaults(), 8);
    EXPECT_EQ(m.samples, 8ull);
    EXPECT_EQ(m.dropped, 1ull);
    EXPECT_EQ(calls, 9);
    EXPECT_EQ(m.elapsed_ns, 18ull);  // the span is read on the dropping iteration too
    EXPECT_FALSE(m.protocol.ok());
    EXPECT_TRUE(m.protocol.error == patick::protocol_error::min_run_ns);
    EXPECT_STREQ(m.label, "bench-full");
}

TEST(Bench, AFrozenClockTerminatesWithMinRunNs) {
    reset_fake(0);  // elapsed never moves, the buffer is the only way out
    int calls = 0;
    const patick::Measurement m =
        patick::bench("bench-frozen", counting_callable{&calls}, fake_clock(),
                      patick::protocol::defaults(), 8);
    EXPECT_EQ(m.samples, 8ull);
    EXPECT_EQ(m.dropped, 1ull);
    EXPECT_EQ(m.elapsed_ns, 0ull);
    EXPECT_TRUE(m.protocol.error == patick::protocol_error::min_run_ns);
    EXPECT_STREQ(m.label, "bench-frozen");
}

TEST(Bench, AnInvalidProtocolIsNamedAndKeepsTheLabel) {
    reset_fake(1'000'000);
    patick::protocol p = patick::protocol::defaults();
    p.runs = 5;
    int calls = 0;
    const patick::Measurement m =
        patick::bench("bench-invalid", counting_callable{&calls}, fake_clock(), p);
    EXPECT_EQ(m.samples, 0ull);
    EXPECT_EQ(calls, 0);
    EXPECT_TRUE(m.protocol.error == patick::protocol_error::runs);
    EXPECT_STREQ(m.protocol.field(), "runs");
    EXPECT_STREQ(m.label, "bench-invalid");
}

TEST(Bench, APlatformWithoutAClockRefusesWithItsOwnCause) {
    int calls = 0;
    const patick::Measurement m = patick::bench(
        "bench-none", counting_callable{&calls}, patick::clock_pair{"none", 0, nullptr, nullptr});
    EXPECT_EQ(m.samples, 0ull);
    EXPECT_EQ(calls, 0);
    EXPECT_FALSE(m.clock_readable);
    EXPECT_TRUE(m.protocol.ok()) << "no clock is not a protocol violation";
    EXPECT_STREQ(m.label, "bench-none");
}
