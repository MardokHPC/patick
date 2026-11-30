# patick

[![CI](https://github.com/MardokHPC/patick/actions/workflows/ci.yml/badge.svg)](https://github.com/MardokHPC/patick/actions/workflows/ci.yml)
![License](https://img.shields.io/badge/license-MIT-blue)
![C++](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Status](https://img.shields.io/badge/status-M1%20of%206-orange)

**Measure a C++20 function on the CPU and get a verdict — pass, regression, suspect — or a refusal
when the machine cannot produce a credible number.** Header-only, zero dependencies, one JSON object
on stdout, exit codes 0/1/2/3. The product is the verdict and the refusal, not the timer.

> **Status: M1 of M6 — the clock, not the product yet.**
>
> **In this tree:** the CMake skeleton with fatal warnings, the installed `patick::patick`
> INTERFACE target, the clock layer (`include/patick/tsc.hpp`, `include/patick/clock.hpp`: CPUID,
> `lfence; rdtsc` … `rdtscp; lfence`, QPC / `CLOCK_MONOTONIC` / `cntvct_el0`, ticks→ns at 128 bits,
> `clock::init()` that selects and records the clock) and its unit tests.
>
> **Not in this tree:** the `patick` CLI, `doctor` / `run` / `compare`, the machine fingerprint, the
> report schema, the five reason codes, the verdict, the skill. M1 *measures*; it does not *decide*
> yet — and a project that only measures is not what this repository promises.

## What it is

A clock layer with a contract around it. The clock answers "how long did this take, and can the
machine's answer be trusted?"; from M4 the CLI answers "did it regress, and is the comparison even
valid?". The name is Patek + tick: it times things, it is not a watch brand. `patick` is the fifth
library of the Q-CORP suite and the only one that runs on the CPU instead of a GPU.

The design decision that shapes everything: the clock is **chosen and recorded**, never assumed.
`clock::init()` picks the TSC only when CPUID says it is invariant and `RDTSCP` is readable;
otherwise it falls back to `QueryPerformanceCounter` (Windows), `clock_gettime(CLOCK_MONOTONIC)`
(Linux) or `cntvct_el0` (ARM64 Linux), and the chosen source travels in `clock_info` so a report can
never claim a TSC number that was really QPC.

The TSC rate itself is **measured** against that reference over a 100 ms bracket. When the CPU
enumerates a nominal rate in CPUID (`15H`/`16H`), the measured rate is quoted against it in
`calibration_ppm`; the nominal alone is never the reported frequency, because `16H` counts whole MHz
— ±135 ppm at 3.7 GHz, which cannot hold the ±100 ppm tolerance the fingerprint gives `tsc_hz`.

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

const patick::clock_info& ci = patick::clock::init();
const std::uint64_t t0 = patick::tsc_begin();   // x86-64 only, see the note below
work();
const std::uint64_t t1 = patick::tsc_end();
const std::uint64_t ns = ci.to_ns(t1 - t0);
```

`tsc_begin` / `tsc_end` do not exist off x86-64: code that reads the TSC on ARM64 fails to compile
instead of returning zero.

## When to use it

Not yet, for the verdict. Today the library is useful if you want a CPU clock that reports which
source it chose, converts ticks to nanoseconds without a `double` per sample, and refuses to hand
back a number when the platform has no monotonic reference at all. Use `std::chrono` for anything
else until M4 ships the verdict.

When it is done, the use case is narrow on purpose: a bare-metal machine with a performance gate,
a function measured in-process that costs 50–500 ns, and a change you have to call either a
regression or noise. If your measurement takes seconds, `hyperfine` is the right tool. If you need
to know *where* the time went, you need a profiler.

## Limits

- **Not a profiler.** No timelines, no slices, no counters, no Chrome or Perfetto export. That is
  Tracy, Perfetto, Nsight.
- **Not GPU.** The Q-CORP suite is GPU/HPC; this member is CPU-only and does not link or copy
  `cuda-timer`.
- **v0.1 has no timeline, ring buffer, HDR histogram, multi-thread measurement, macOS or Windows
  ARM64.** The matrix is x86-64 Linux, x86-64 Windows and ARM64 Linux. Apple Silicon does not expose
  `cntvct_el0` to user space, and Windows ARM64 is out of scope.
- **A hosted CI runner cannot produce a trusted baseline**: it is a shared VM. CI proves the build,
  the tests and (from M4) the refusal; the gate is a commented template that needs an exclusive
  bare-metal runner.
- **No test asserts a duration.** Tests assert arithmetic, ordering, schema and exit codes. A test
  that times something can only be flaky; the timer floor is an artifact, not an assertion.

## Measured

Everything below comes from one committed artifact,
[`docs/bench/clock-floor.json`](docs/bench/clock-floor.json) (2026-11-30, Intel i7-8700K, Windows 10
19045, TSC 3.696 GHz, 10 000 pairs × 3 runs after 1 000 warm-up pairs):

| what | value |
|---|---|
| serialized TSC pair, median of the run medians | 10.82 ns |
| one TSC tick | 0.271 ns |
| `steady_clock` (`QueryPerformanceCounter`) resolution | 100 ns |
| `steady_clock` consecutive-pair floor | not measurable: 86.5–86.8% of pairs read 0 ns |

This is **not** "faster than `chrono`". The honest comparison on this machine is resolution,
0.271 ns against 100 ns; a speed ratio computed on a floor that reads 0 would be a fabricated number,
and the artifact records `ratio: null` for exactly that reason.

The TSC drift in that artifact (7.9 ppm against QPC) is **not** evidence of an independent
reference: on Windows 8+ QPC is TSC-based when the TSC is invariant, so the check can be
tautological. `clock_info.calibrated_by` says which way the number was obtained; it does not hide it.

## Layout

```text
include/patick/
├── tsc.hpp        CPUID, lfence; rdtsc / rdtscp; lfence, QPC / CLOCK_MONOTONIC / cntvct_el0
├── clock.hpp      clock selection, calibration, ticks->ns, the recorded clock_info
└── patick.hpp     umbrella header
tests/
├── test_main.cpp  gtest main, exit 77 when a test skipped itself for missing hardware
└── test_clock.cpp conversion, overflow edge, monotonicity, selection
cmake/patick-config.cmake.in
CMakeLists.txt     INTERFACE target, fatal warnings, install + export
build-host.bat     Windows host build (VS18 + Ninja) with tests on
docs/bench/clock-floor.json
```

## License

MIT — see [LICENSE](LICENSE).
