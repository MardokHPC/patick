// The protocol constants and their refusal.

#include <gtest/gtest.h>

#include <patick/protocol.hpp>

TEST(Protocol, DefaultsAreTheContract) {
    const patick::protocol p = patick::protocol::defaults();
    EXPECT_EQ(p.warmup, 3);
    EXPECT_EQ(p.runs, 7);
    EXPECT_EQ(p.min_samples, 100u);
    EXPECT_EQ(p.min_run_ns, 100'000'000ull);
    EXPECT_EQ(p.max_run_ns, 2'000'000'000ull);
    EXPECT_EQ(p.max_total_ns, 60'000'000'000ull);
    EXPECT_DOUBLE_EQ(p.max_spread, 0.02);
    EXPECT_DOUBLE_EQ(p.threshold, 0.05);

    EXPECT_EQ(p, patick::protocol{});
    EXPECT_TRUE(p.validate().ok());
    EXPECT_TRUE(static_cast<bool>(p.validate()));
    EXPECT_STREQ(p.validate().field(), "");
}

TEST(Protocol, FiveRunsIsRefused) {
    patick::protocol p = patick::protocol::defaults();
    p.runs = 5;
    const patick::protocol_check check = p.validate();
    EXPECT_FALSE(check.ok());
    EXPECT_TRUE(check.error == patick::protocol_error::runs);
    EXPECT_STREQ(check.field(), "runs");
    EXPECT_STREQ(check.reason(), "the protocol runs 7 times");
}

TEST(Protocol, FiftySamplesIsRefused) {
    patick::protocol p = patick::protocol::defaults();
    p.min_samples = 50;
    const patick::protocol_check check = p.validate();
    EXPECT_FALSE(check.ok());
    EXPECT_TRUE(check.error == patick::protocol_error::min_samples);
    EXPECT_STREQ(check.field(), "min_samples");
}

TEST(Protocol, ATwoAndAHalfSecondCapIsRefused) {
    patick::protocol p = patick::protocol::defaults();
    p.max_run_ns = 2'500'000'000ull;
    const patick::protocol_check check = p.validate();
    EXPECT_FALSE(check.ok());
    EXPECT_TRUE(check.error == patick::protocol_error::max_run_ns);
    EXPECT_STREQ(check.field(), "max_run_ns");
    EXPECT_STREQ(check.reason(), "a run stops after 2 s");
}

TEST(Protocol, EveryFieldIsGuarded) {
    struct case_ {
        patick::protocol_error expected;
        const char* field;
        void (*mutate)(patick::protocol&);
    };
    const case_ cases[] = {
        {patick::protocol_error::warmup, "warmup",
         [](patick::protocol& p) { p.warmup = 2; }},
        {patick::protocol_error::runs, "runs", [](patick::protocol& p) { p.runs = 3; }},
        {patick::protocol_error::min_samples, "min_samples",
         [](patick::protocol& p) { p.min_samples = 1'000; }},
        {patick::protocol_error::min_run_ns, "min_run_ns",
         [](patick::protocol& p) { p.min_run_ns = 50'000'000ull; }},
        {patick::protocol_error::max_run_ns, "max_run_ns",
         [](patick::protocol& p) { p.max_run_ns = 1'000'000'000ull; }},
        {patick::protocol_error::max_total_ns, "max_total_ns",
         [](patick::protocol& p) { p.max_total_ns = 120'000'000'000ull; }},
        {patick::protocol_error::max_spread, "max_spread",
         [](patick::protocol& p) { p.max_spread = 0.05; }},
        {patick::protocol_error::threshold, "threshold",
         [](patick::protocol& p) { p.threshold = 0.10; }},
    };

    for (const case_& c : cases) {
        patick::protocol p = patick::protocol::defaults();
        c.mutate(p);
        const patick::protocol_check check = p.validate();
        EXPECT_FALSE(check.ok()) << c.field;
        EXPECT_TRUE(check.error == c.expected) << c.field;
        EXPECT_STREQ(check.field(), c.field);
        EXPECT_STRNE(check.reason(), "");
        EXPECT_NE(p, patick::protocol::defaults()) << c.field;
    }
}
