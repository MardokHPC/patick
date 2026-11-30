# patick

[![CI](https://github.com/MardokHPC/patick/actions/workflows/ci.yml/badge.svg)](https://github.com/MardokHPC/patick/actions/workflows/ci.yml)
![License](https://img.shields.io/badge/license-MIT-blue)
![C++](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Status](https://img.shields.io/badge/status-M2%20of%206-orange)

**Measure a C++20 function on the CPU and get a verdict — pass, regression, suspect — or a refusal
when the machine cannot produce a credible number.** Header-only, zero dependencies, one JSON object
on stdout, exit codes 0/1/2/3. The product is the verdict and the refusal, not the timer.

> **Status: M2 of M6 — it measures under a fixed protocol, it does not decide yet.**
>
> **In this tree:** the CMake skeleton with fatal warnings, the installed `patick::patick`
> INTERFACE target, the clock layer (`tsc.hpp`, `clock.hpp`: CPUID, `lfence; rdtsc` …
> `rdtscp; lfence`, QPC / `CLOCK_MONOTONIC` / `cntvct_el0`, ticks→ns at 128 bits, `clock::init()`
> that selects and records the clock), the measurement layer (`protocol.hpp`, `stats.hpp`,
> `scope.hpp`: the fixed protocol and its refusal, Welford / median / p10 / p90 / spread / shape
> buckets, the recorder with a zero-allocation scope, `bench()`), and the unit tests.
>
> **Not in this tree:** the `patick` CLI, `doctor` / `run` / `compare`, the machine fingerprint, the
> report schema, the five reason codes, the verdict, the skill. M2 *measures* under a protocol it
> cannot bend; it does not *decide* yet — and a project that only measures is not what this
> repository promises.

## What it is

A clock layer and a measurement layer with a contract around them. The clock answers "how long did
this take, and can the machine's answer be trusted?"; the protocol and the recorder answer "was it
measured the way the contract says, with a median that a single spike cannot move?"; from M4 the CLI
answers "did it regress, and is the comparison even valid?".

The design decision that shapes everything: the clock is **chosen and recorded**, never assumed.
`clock::init()` picks the TSC only when CPUID says it is invariant and `RDTSCP` is readable;
otherwise it falls back to `QueryPerformanceCounter` (Windows), `clock_gettime(CLOCK_MONOTONIC)`
(Linux) or `cntvct_el0` (ARM64 Linux), and the chosen source travels in `clock_info` so a report can
never claim a TSC number that was really QPC.

The second one: the protocol is a **constant, not a flag**. Warm-up 3, runs 7, at least 100 samples
and 100 ms per run, a 2 s cap per run, 60 s in total, spread below 2%, threshold 5%.
`protocol::validate()` refuses anything else with the field that differs, because an agent that can
lengthen the run until it is green has bought the verdict.

## Quickstart

```bash
git clone https://github.com/MardokHPC/patick.git
cd patick
build-host.bat                                   # Windows: VS18 x64 + Ninja, tests ON, ctest last
```

Or with CMake directly, any platform:

```bash
cmake -S . -B build -G Ninja -DPATICK_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure --timeout 600
```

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

## When to use it

Not yet, for the verdict. Today the library is useful if you want a CPU clock that reports which
source it chose, a recorder whose scope does not allocate inside the measured region, exact
median / p10 / p90 from the samples with a documented interpolation rule, and a loop that fills the
protocol's minimums and stops at its cap. Use `std::chrono` for anything else until M4 ships the
verdict.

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
  the tests and (from M4) the refusal; the gate is a commented template that needs an exclusive
  bare-metal runner.
- **No test asserts a duration.** Tests assert arithmetic, ordering, schema and exit codes. A test
  that times something can only be flaky; the timer floor is an artifact, not an assertion.
- **Samples are whole nanoseconds.** The ticks→ns conversion is a 128-bit integer divide, so every
  sample is truncated, not rounded: the quantisation is 1 ns and each number here carries it.

## Measured

Everything below comes from one committed artifact,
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

The TSC drift in that artifact (1.4 ppm against QPC) is **not** evidence of an independent reference:
on Windows 8+ QPC is TSC-based when the TSC is invariant, so the artifact records
`drift_check: unknown_or_same_source` and the verdict-grade check belongs to `doctor`. The artifact
is produced by `patick_bench_clock`, built with the examples:
`build-host\examples\patick_bench_clock.exe > docs\bench\clock-floor.json`.

## Layout

```text
include/patick/
├── tsc.hpp        CPUID, lfence; rdtsc / rdtscp; lfence, QPC / CLOCK_MONOTONIC / cntvct_el0
├── clock.hpp      clock selection, calibration, ticks->ns, the recorded clock_info
├── protocol.hpp   the protocol constants and the refusal with the field that differs
├── stats.hpp      Welford, median, p10/p90 (R-7), spread, fixed shape buckets
├── scope.hpp      clock_pair, the recorder, the RAII scope, bench()
└── patick.hpp     umbrella header
tests/
├── test_main.cpp      gtest main, exit 77 when a test skipped itself for missing hardware
├── test_clock.cpp     conversion, overflow edge, monotonicity, selection
├── test_protocol.cpp  the constants and each refusal
├── test_stats.cpp     Welford vs a naive two-pass, percentiles, spread, bucket edges
└── test_scope.cpp     allocation counter, fake clock, bench() stop rules
examples/
└── bench_clock.cpp    chrono vs patick clock-pair floor -> docs/bench/clock-floor.json
cmake/patick-config.cmake.in
CMakeLists.txt     INTERFACE target, fatal warnings, install + export
build-host.bat     Windows host build (VS18 + Ninja) with tests on
docs/bench/clock-floor.json
```

## License

MIT — see [LICENSE](LICENSE).
