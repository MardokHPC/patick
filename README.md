# patick

[![CI](https://github.com/MardokHPC/patick/actions/workflows/ci.yml/badge.svg)](https://github.com/MardokHPC/patick/actions/workflows/ci.yml)
![License](https://img.shields.io/badge/license-MIT-blue)
![C++](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Status](https://img.shields.io/badge/status-M3%20of%206-orange)

**Measure a C++20 function on the CPU and get a verdict — pass, regression, suspect — or a refusal
when the machine cannot produce a credible number.** Header-only, zero dependencies, one JSON object
on stdout, exit codes 0/1/2/3. The product is the verdict and the refusal, not the timer.

> **Status: M3 of M6 — it certifies the machine and writes the report; it does not decide yet.**
>
> **In this tree:** the clock layer (`tsc.hpp`, `clock.hpp`: CPUID, `lfence; rdtsc` …
> `rdtscp; lfence`, QPC / `CLOCK_MONOTONIC` / `cntvct_el0`, ticks→ns at 128 bits, a clock that is
> chosen and recorded), the measurement layer (`protocol.hpp`, `stats.hpp`, `scope.hpp`), the report
> layer (`json.hpp`, `fingerprint.hpp`, `verdict.hpp`, `report.hpp`: `patick/1` documents, a writer
> that refuses what it cannot reread, a strict reader, the hard/soft machine fields, the five reason
> codes), and the `patick doctor` CLI with its platform environment on Windows and Linux.
>
> **Not in this tree:** `run`, `compare`, the verdict (M4) and the agent skill (M5). M3 *certifies*
> the machine and *describes* the measurement; it does not yet call a change a regression.

## What it is

Three layers with a contract around them. The clock answers "how long did this take, and can the
machine's answer be trusted?"; the protocol and the recorder answer "was it measured the way the
contract says, with a median a single spike cannot move?"; the report answers "what exactly was this
machine and what did it observe?" — and the doctor answers the question that has to come first,
"can this machine produce a credible number at all?".

The design decision that shapes everything: the clock is **chosen and recorded**, never assumed.
`clock::init()` picks the TSC only when CPUID says it is invariant and `RDTSCP` is readable;
otherwise it falls back to `QueryPerformanceCounter` (Windows), `clock_gettime(CLOCK_MONOTONIC)`
(Linux) or `cntvct_el0` (ARM64 Linux), and the chosen source travels in `clock_info` so a report can
never claim a TSC number that was really QPC.

The second one: the protocol is a **constant, not a flag**. Warm-up 3, runs 7, at least 100 samples
and 100 ms per run, a 2 s cap per run, 60 s in total, spread below 2%, threshold 5%.
`protocol::validate()` refuses anything else with the field that differs, because an agent that can
lengthen the run until it is green has bought the verdict.

The third one: **the refusal is a first-class result.** Exit code 2 means "this machine cannot
produce a credible number", and it comes with one of five reason codes, a sentence a person can act
on, and an action an agent can take — except when there is no clock at all, where there is nothing
to fix and the reason is null. A timer that cannot refuse will always return a number, and a
number from a drifting, throttling or descheduled machine is worse than no number: it gets
committed, compared and trusted.

## Quickstart

```bash
git clone https://github.com/MardokHPC/patick.git
cd patick
build-host.bat                                   # Windows: VS18 x64 + Ninja, tests ON, ctest last
```

Or with CMake directly, any platform:

```bash
cmake -S . -B build -G Ninja -DPATICK_BUILD_TESTS=ON -DPATICK_BUILD_TOOLS=ON
cmake --build build
ctest --test-dir build --output-on-failure --timeout 600
```

Ask the machine if it can be trusted (exit 0 trusted, 2 refused, 3 usage):

```console
$ patick doctor
clock       pass           tsc 3.696 GHz
drift       not_evaluated  qpc may be the tsc, so a drift against it proves nothing
governor    not_applicable Windows reports a power plan, not a governor
spread      not_evaluated  a run of seven produces the spread, and the doctor has no run
noisy       pass           cpu 100.0% of wall over 2000 ms (15.6 ms resolution)
trusted     yes
next        report-pass
```

`patick doctor --json` writes the same answer as a `patick/1` document on stdout.

As a dependency:

```cmake
find_package(patick CONFIG REQUIRED)
target_link_libraries(my_bench PRIVATE patick::patick)   # C++20
```

```cpp
#include <patick/patick.hpp>

const patick::clock_info& ci = patick::clock::init();   // chosen once, recorded

patick::Recorder rec("parse", patick::protocol::defaults(), 10'000);
for (int i = 0; i < 10'000; ++i) {
    patick::scope s(rec);        // two clock reads, one write, no allocation
    parse(input);
}
patick::Measurement m = rec.measurement();
std::printf("%s: %.2f ns on %s\n", m.label, m.median_ns, ci.name);

// or the calibrated loop: at least 100 samples and 100 ms, 2 s cap
patick::Measurement m2 = patick::bench("parse", [&] { parse(input); });
```

`tsc_begin` / `tsc_end` do not exist off x86-64: code that reads the TSC on ARM64 fails to compile
instead of returning zero. `scope` is RAII and never allocates; the recorder allocates its buffer
once, in its constructor, so size it for the samples you intend to take.

## The doctor

Five checks, in a fixed order, each `pass`, `fail`, `not_evaluated` or `not_applicable`:

| check | question | refuses with |
|---|---|---|
| `clock` | does a clock advance, and which one | exit 2, no reason code: nothing to fix |
| `drift` | does the TSC advance like an independent reference, within 100 ppm | `TSC_DRIFT` |
| `governor` | is a generic cpufreq driver running `performance` | `GOVERNOR_NOT_PERFORMANCE` |
| `spread` | do seven runs agree within 2% | `SPREAD_TOO_WIDE` |
| `noisy` | did the process keep the CPU, or share it | `NOISY_NEIGHBOR` |

The checks are only evaluated where they mean something. On Windows there is no cpufreq governor,
so `governor` is `not_applicable`; a cpufreq driver that never decides the verdict (`intel_pstate`,
`amd-pstate`) is `not_applicable` too; QPC may be the TSC, so a drift against it proves nothing and
`drift` is `not_evaluated`; the doctor takes no run, so `spread` is `not_evaluated`. The document
says so in each `detail` instead of pretending.

`patick doctor` is honest about its own resolution. On Windows the process CPU time advances once
per scheduler tick (15.6 ms), so the `noisy` window is 2 s, the counter is carried to its upper bound
and the CPU share is not a measurement — the `detail` names the resolution. On Linux the CPU time is
read from `CLOCK_PROCESS_CPUTIME_ID`, which ticks in nanoseconds, so the window is 50 ms and the
`detail` says so.

The first arm64 capture (a GitHub runner, Ubuntu 24.04 on an Azure VM) is refused for exactly that
reason: one involuntary context switch in 50 ms, `NOISY_NEIGHBOR`, exit 2, on a machine whose CPU
share was 99.7% of the wall. A shared runner is not a measurement host, and the doctor says so
before a baseline is taken.

## When to use it

Today: to find out whether a machine can be a measurement host at all. `patick doctor` is the piece
that already does its job, and it refuses a throttled governor, a drifting TSC or a neighbour
stealing the CPU with the reason and the fix; a VM it records in the fingerprint, and refusing a
baseline taken on another machine is `compare`, in M4. The library gives you a clock that reports
which source it chose, a recorder whose scope does not allocate inside the measured region, exact
median / p10 / p90 with a documented interpolation rule, and a loop that fills the protocol's
minimums and stops at its cap.

For the verdict, M4. Use `std::chrono` until then.

When it is done, the use case is narrow on purpose: a bare-metal machine with a performance gate,
a function measured in-process that costs 50–500 ns, and a change you have to call either a
regression or noise. If your measurement takes seconds, `hyperfine` is the right tool. If you need
to know *where* the time went, you need a profiler.

## Limits

- **Not a profiler.** No timelines, no slices, no counters, no Chrome or Perfetto export. That is
  Tracy, Perfetto, Nsight.
- **v0.1 has no timeline, ring buffer, HDR histogram, multi-thread measurement, macOS or Windows
  ARM64.** The matrix is x86-64 Linux, x86-64 Windows and ARM64 Linux. Apple Silicon does not expose
  `cntvct_el0` to user space, and Windows ARM64 is out of scope.
- **A hosted CI runner cannot produce a trusted baseline**: it is a shared VM. CI proves the build,
  the tests and the refusal; the gate is a commented template that needs an exclusive bare-metal
  runner.
- **No test asserts a duration.** Tests assert arithmetic, ordering, schema and exit codes. A test
  that times something can only be flaky; the timer floor is an artifact, not an assertion.
- **Samples are whole nanoseconds.** The ticks→ns conversion is a 128-bit integer divide, so every
  sample is truncated, not rounded: the quantisation is 1 ns and each number here carries it.
- **The report is a document, not a log.** The writer refuses what it cannot write honestly: a
  non-finite number is not written as `null` behind the caller's back, because a reader would take
  `null` for "not measured".

## Measured

Everything below comes from committed artifacts in `docs/bench/`. A number that is not there does
not exist.

### The clock floor

[`docs/bench/clock-floor.json`](docs/bench/clock-floor.json) (2026-11-30, Intel i7-8700K, Windows 10
19045, TSC 3.696 GHz, 10 000 pairs × 3 runs after 1 000 warm-up pairs):

| what | value |
|---|---|
| clock pair through `patick::scope`, median of the run medians | 8.00 ns |
| run medians | 8.00 / 8.00 / 8.00 ns |
| p10 / p90 inside a run | 8 ns / 8 ns |
| spread of the run medians | 0.00% (floored by the 1 ns quantisation) |
| one TSC tick | 0.271 ns |
| `steady_clock` (`QueryPerformanceCounter`) resolution | 100 ns |
| `steady_clock` consecutive-pair floor | not measurable: 86% of pairs read 0 ns |

This is **not** "faster than `chrono`". The honest comparison on this machine is resolution,
0.271 ns against 100 ns; a speed ratio computed on a floor that reads 0 would be a fabricated number,
and the artifact records `ratio: null` for exactly that reason. Samples are whole nanoseconds — the
128-bit conversion truncates — so the 8.00 ns is about 30 ticks rounded down, not a claim of
8.00 ± 0.005.

### The doctor on this machine

[`docs/bench/doctor/1.json`](docs/bench/doctor/1.json) (2026-12-01, Intel i7-8700K, Windows 10
19045): `trusted: true`, clock `tsc 3.696 GHz`, `drift` `not_evaluated` (QPC may be the TSC),
`governor` `not_applicable` (Windows has a power plan, not a governor), `spread` `not_evaluated`
(the doctor takes no run), `noisy` `pass` at 100.0% of the wall over 2 s. The timestamp is `null` in
the document on purpose: the doctor has no portable calendar, and the date is recorded beside the
file.

The TSC drift in the clock artifact (1.4 ppm against QPC) is **not** evidence of an independent
reference: on Windows 8+ QPC is TSC-based when the TSC is invariant, so the artifact records
`drift_check: unknown_or_same_source` and the verdict-grade check belongs to `doctor`. The clock
artifact is produced by `patick_bench_clock`, built with the examples:
`build-host\examples\patick_bench_clock.exe > docs\bench\clock-floor.json`.

## Layout

```text
include/patick/
├── tsc.hpp          CPUID, lfence; rdtsc / rdtscp; lfence, QPC / CLOCK_MONOTONIC / cntvct_el0
├── clock.hpp        clock selection, calibration, ticks->ns, the recorded clock_info
├── protocol.hpp     the protocol constants and the refusal with the field that differs
├── stats.hpp        Welford, median, p10/p90 (R-7), spread, fixed shape buckets
├── scope.hpp        clock_pair, the recorder, the RAII scope, bench()
├── json.hpp         a JSON value, a parser and a dumper
├── fingerprint.hpp  the hard and soft machine fields, virtualization classification
├── verdict.hpp      the five reason codes, their fix, the next action
├── report.hpp       patick/1 documents, the total writer, the strict reader
└── patick.hpp       umbrella header
tools/
├── main.cpp         the CLI: doctor in this milestone, run and compare refused with 3
├── doctor.hpp/.cpp  the fingerprint, the drift probe, the five checks, two output shapes
├── evaluate.hpp     the verdict rules: pure, no OS call, so a test can drive every branch
├── cpuinfo.hpp      the CPU identity: CPUID on x86-64, /proc/cpuinfo on aarch64
├── env.hpp          what the platform reports about itself, one TU per OS
└── env_win.cpp / env_linux.cpp
tests/
├── test_main.cpp        gtest main, exit 77 when a test skipped itself for missing hardware
├── test_clock.cpp       conversion, overflow edge, monotonicity, selection
├── test_protocol.cpp    the constants and each refusal
├── test_stats.cpp       Welford vs a naive two-pass, percentiles, spread, bucket edges
├── test_scope.cpp       allocation counter, fake clock, bench() stop rules
├── test_json.cpp        parse/dump round-trip, non-finite, UTF-8, duplicates, depth
├── test_fingerprint.cpp hard/soft fields, virtualization classification
├── test_report.cpp      schema, round-trip, what the writer refuses, what the reader rejects
├── test_evaluate.cpp    the five rules, the precedence, the fingerprint comparison
├── test_cpuinfo.cpp     aarch64 /proc/cpuinfo parsing
└── run_expect.cmake     the CLI smoke test: a document on stdout, run refused with 3
examples/
└── bench_clock.cpp      chrono vs patick clock-pair floor -> docs/bench/clock-floor.json
docs/
├── protocol.md          the constants, the statistics, what the protocol does not do
├── verdict.md           exit codes, reason codes, error codes
└── bench/               the artifacts, one file per captured run
cmake/patick-config.cmake.in
CMakeLists.txt     INTERFACE target, fatal warnings, install + export
build-host.bat     Windows host build (VS18 + Ninja) with tests on
```

## License

MIT — see [LICENSE](LICENSE).
