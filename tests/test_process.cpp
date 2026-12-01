// The process layer against a child that misbehaves on purpose: no shell, no machine assumption.
// Nothing here asserts a duration: the kill and the bytes are the subject, not the clock.

#include <gtest/gtest.h>

#include "process.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

#ifndef PATICK_BENCH_FIXTURE
#  define PATICK_BENCH_FIXTURE "patick_bench_fixture"
#endif

namespace {

patick::tools::process_result run(const std::string& mode) {
    patick::tools::process_request request;
    request.argv = {PATICK_BENCH_FIXTURE, mode};
    return patick::tools::run_process(request);
}

}  // namespace

TEST(Process, AFixedLineAndAZeroExit) {
    const patick::tools::process_result result = run("line");
    EXPECT_TRUE(result.spawned) << result.spawn_error;
    EXPECT_TRUE(result.spawn_error.empty());
    EXPECT_FALSE(result.timed_out);
    EXPECT_TRUE(result.exited);
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_FALSE(result.stdout_truncated);
#if defined(_WIN32)
    // The child writes through a text-mode CRT, so a newline leaves the pipe as CRLF.
    EXPECT_EQ(result.stdout_text, "patick bench fixture\r\n");
    EXPECT_EQ(result.cpu_time_resolution_ns, 15'625'000u) << "the scheduler tick";
    EXPECT_FALSE(result.switches_readable) << "windows keeps switches in the scheduler";
#else
    EXPECT_EQ(result.stdout_text, "patick bench fixture\n");
    EXPECT_EQ(result.cpu_time_resolution_ns, 0u) << "wait4 counts nanoseconds";
    EXPECT_TRUE(result.switches_readable);
#endif
    EXPECT_TRUE(result.cpu_time_readable);
}

TEST(Process, TheExitStatusIsTheChilds) {
    const patick::tools::process_result result = run("exit7");
    EXPECT_TRUE(result.spawned) << result.spawn_error;
    EXPECT_FALSE(result.timed_out);
    EXPECT_TRUE(result.exited);
    EXPECT_EQ(result.exit_code, 7);
}

TEST(Process, AChildPastTheTimeoutIsKilled) {
    patick::tools::process_request request;
    request.argv = {PATICK_BENCH_FIXTURE, "sleep"};
    request.timeout_ns = 100'000'000;  // 100 ms against a child that sleeps 2 s
    const patick::tools::process_result result = patick::tools::run_process(request);
    EXPECT_TRUE(result.spawned) << result.spawn_error;
    EXPECT_TRUE(result.timed_out);
    EXPECT_FALSE(result.exited);
}

TEST(Process, ALineLongerThanThePipeBufferArrivesWhole) {
    const patick::tools::process_result result = run("long");
    EXPECT_TRUE(result.spawned) << result.spawn_error;
    EXPECT_TRUE(result.exited);
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_FALSE(result.stdout_truncated);
#if defined(_WIN32)
    EXPECT_EQ(result.stdout_text.size(), 200u * 1024u + 2u) << "the crt ends the line with CRLF";
#else
    EXPECT_EQ(result.stdout_text.size(), 200u * 1024u + 1u);
#endif
    EXPECT_EQ(result.stdout_text.back(), '\n');
}

TEST(Process, PastTheCapTheBytesAreDroppedAndTheChildStillExits) {
    patick::tools::process_request request;
    request.argv = {PATICK_BENCH_FIXTURE, "long"};
    request.stdout_cap = 4096;
    const patick::tools::process_result result = patick::tools::run_process(request);
    EXPECT_TRUE(result.spawned) << result.spawn_error;
    EXPECT_TRUE(result.stdout_truncated);
    EXPECT_EQ(result.stdout_text.size(), 4096u) << "the cap is a cap on what is kept";
    EXPECT_TRUE(result.exited) << "a full pipe must not wedge the child";
    EXPECT_EQ(result.exit_code, 0);
}

TEST(Process, ACommandThatDoesNotExistIsAResult) {
    patick::tools::process_request request;
    request.argv = {"patick_no_such_command_here"};
    const patick::tools::process_result result = patick::tools::run_process(request);
    EXPECT_FALSE(result.spawned);
    EXPECT_FALSE(result.spawn_error.empty());
    EXPECT_EQ(result.exit_code, -1);
    EXPECT_FALSE(result.exited);
}

TEST(Process, AnEmptyArgvIsNotASpawn) {
    const patick::tools::process_request request;
    const patick::tools::process_result result = patick::tools::run_process(request);
    EXPECT_FALSE(result.spawned);
    EXPECT_FALSE(result.spawn_error.empty());
}
