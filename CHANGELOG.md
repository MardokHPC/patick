# Changelog

Every entry says what the release does, not how it was built.

## v0.1.0 — 2026-12-01

The MVP: one function, one machine, one verdict — or a refusal.

**The clock.** `clock::init()` picks the TSC when CPUID says it is invariant and `RDTSCP` is
readable, and falls back to QPC, `CLOCK_MONOTONIC` or `cntvct_el0`. The choice is recorded and
travels in every document, so a number can never claim a source it did not read. Ticks to
nanoseconds is a 128-bit divide.

**The measurement.** `patick::scope` is RAII and allocation-free, the `Recorder` owns the samples,
`patick::bench` enforces the floors and stops at the caps.

**The protocol.** Warm-up 3, runs 7, at least 100 samples and 100 ms per run, a 2 s cap per run, 60 s
in total, spread 2%, threshold 5%. A constant, not a flag: `protocol::validate()` refuses anything
else and names the field that differs.

**The document.** `patick/1`, in three kinds: measurement, doctor, verdict. The writer refuses what
it cannot reread — a non-finite number is not written as `null` behind the caller's back — and the
reader is strict in the other direction.

**The verdict.** `patick run` supervises three warm-up and seven measured invocations of the
benchmark, owns the fingerprint it measured itself, and decides: `pass`, `regression`, `suspect` with
one of five reason codes, or exit 3 when the command or the benchmark is wrong. `patick compare`
decides the same question from two documents and never touches the machine.

**The skill.** `skills/patick/SKILL.md`: the decision tree an agent follows — doctor, baseline,
verdict, and each refusal with the thing it asks you to change.

**What it does not do.** No profiler, no timeline, no ring buffer, no HDR histogram, no
multi-threaded measurement, no macOS, no Windows ARM64. A hosted CI runner cannot produce a trusted
baseline, and no test asserts a duration.

**What v0.1.0 does not prove.** The `pass` loop runs on WSL2 and on the CI matrix, and both are
virtual machines. `governor` and `TSC_DRIFT` are exercised by fixtures and tests, never by a
bare-metal Linux host, because no such host has been measured yet. On Windows the CPU-share gate
reads 15.625 ms ticks, so it cannot see a neighbour that takes less than a third of the wall; the
sharp instrument there is the spread of the run medians.

## Not yet

v0.2: a ring buffer and a single-socket timeline with a measured offset, exported as a Chrome trace.
Outside the MVP, not scheduled.
