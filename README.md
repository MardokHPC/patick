# patick

[![CI](https://github.com/MardokHPC/patick/actions/workflows/ci.yml/badge.svg)](https://github.com/MardokHPC/patick/actions/workflows/ci.yml)
![License](https://img.shields.io/badge/license-MIT-blue)
![C++](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Status](https://img.shields.io/badge/status-v0.1.0-orange)

**Measure a C++20 function on the CPU and get a verdict — pass, regression, suspect — or a refusal
when the machine cannot produce a credible number.** Header-only, zero dependencies, one JSON object
on stdout, exit codes 0/1/2/3. The product is the verdict and the refusal, not the timer.

> **Status: v0.1.0 — it measures, decides and refuses, and it ships the skill that tells an agent
> what to do with the answer.**
>
> **In this tree:** the clock layer (`tsc.hpp`, `clock.hpp`: CPUID, `lfence; rdtsc` …
> `rdtscp; lfence`, QPC / `CLOCK_MONOTONIC` / `cntvct_el0`, ticks→ns at 128 bits, a clock that is
> chosen and recorded), the measurement layer (`protocol.hpp`, `stats.hpp`, `scope.hpp`), the report
> layer (`json.hpp`, `fingerprint.hpp`, `verdict.hpp`, `report.hpp`, `verdict_report.hpp`: `patick/1`
> documents, a writer that refuses what it cannot reread, a strict reader, the hard/soft machine
> fields, the five reason codes), the CLI: `patick doctor`, `patick run` and `patick compare`, and
> the skill in [`skills/patick/SKILL.md`](skills/patick/SKILL.md).
>
> **Not in this tree:** the v0.2 ring buffer, timeline and trace export.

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

Then measure a benchmark and decide:

```console
$ patick run --json --label sum -- examples\patick_bench_sum > baseline.json   # exit 0: a baseline
$ patick run --label sum --baseline baseline.json -- examples\patick_bench_sum
                                                                               # 0 pass, 1 regression, 2 suspect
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

The arm64 runner is where that check earns its keep. It has answered `trusted` — zero switches over
its 50 ms window, [`docs/bench/doctor/2-github-arm64.json`](docs/bench/doctor/2-github-arm64.json) —
and it has answered `NOISY_NEIGHBOR` on a window where one involuntary switch was enough to refuse.
That document was not kept, so its numbers are not quoted: what is recorded here is the refusal, not
a measurement. Both readings are honest about the moment they describe — a shared runner is not a
measurement host, and the doctor reports what it saw, not what the host is.

## The verdict

`run` supervises the benchmark: three warm-up invocations, then seven measured ones, one process
each. It owns the fingerprint it measured itself, never the one the benchmark declared, and it
decides:

```console
$ patick run --label sum -- examples\patick_bench_sum
487.0 ns median, spread 2.3%
suspect: SPREAD_TOO_WIDE - close the processes, pin the run (`taskset -c <cpu>` on Linux, `start /affinity` on Windows), use an exclusive runner
$ echo %ERRORLEVEL%
2
```

That is the artifact in [`docs/bench/verdict/1-sum-refused.json`](docs/bench/verdict/1-sum-refused.json)
on this desktop: the seven run medians sit on two clock states, 476 ns and 487 ns, and 2.31% is
past the protocol's 2%. The tool says no instead of publishing a number that moves with the
processor. A pass prints the same two lines with `pass:` and the delta against the baseline, and on
Linux it is reachable: [`docs/bench/verdict/3-wsl-pass.json`](docs/bench/verdict/3-wsl-pass.json) is a
`baseline` capture and a `pass` against it on WSL2, seven runs at 3800 ns, delta 0.0%, the effective
threshold widened to 7.9% by the run noise.

```text
patick doctor [--json]                       # 0 trusted, 2 not trusted, 3 error
patick run [--label NAME] [--baseline B.json] [--json] -- CMD [ARGS...]
                                             # 0 pass or baseline, 1 regression, 2 suspect, 3 error
patick compare --baseline B.json --current C.json [--json]
                                             # 0 pass, 1 regression, 2 suspect, 3 error
```

The label is optional: without it the benchmark's own file name is used, which is why the recovery
command a refusal prints (`patick run --json -- <bench> > baseline.json`) works as written.

`--json` writes one `patick/1` document with `kind: "verdict"` on stdout and the human lines on
stderr, so `patick run --json -- bench > baseline.json` produces a file `--baseline` accepts: a
baseline may be a measurement document or a verdict document, and both readers open the nested
measurement. `run` never writes a file itself.

`compare` decides from two documents and never touches the machine: no clock, no process, no
fingerprint of its own. The five reason codes of the doctor are the same five here, and a
regression is one of them not firing while the median grows past the effective threshold:

```json
{"schema":"patick/1","kind":"verdict","verdict":"regression","error_code":null,
 "reason_code":null,"fix":null,"next_action":"report-regression",
 "baseline":{"label":"parse","date":"...","median_ns":485.0},
 "measurement":{...},"delta_ns":27.0,"delta_ratio":0.0557}
```

## When to use it

Today: to call a change in a C++ function either a regression or noise, on a machine that has
passed `patick doctor`. The function is measured in-process, the benchmark prints one `patick/1`
measurement per invocation, and `run` does the rest — warm-up, seven runs, the environment
fingerprint, the verdict. On a machine that cannot produce a credible number the command refuses
with exit 2 and the reason, before you commit anything.

The use case is narrow on purpose: a bare-metal machine with a performance gate, a function measured
in-process that costs 50–500 ns, and a change you have to call either a regression or noise. If your
measurement takes seconds, `hyperfine` is the right tool. If you need to know *where* the time
went, you need a profiler.

For an agent, the answer is the exit code plus one JSON object: `next_action` says `report-pass`,
`report-regression`, `fix-environment` or `recapture-baseline`, and `fix` says it in a sentence a
person can act on. The skill that teaches an agent to read it ships in
[`skills/patick/SKILL.md`](skills/patick/SKILL.md): doctor, baseline, verdict, and each refusal with
the thing it asks you to change.

The three documents are [`docs/protocol.md`](docs/protocol.md) (the constants and the statistics),
[`docs/verdict.md`](docs/verdict.md) (the exit codes, the five reason codes, the document) and
[`docs/environment.md`](docs/environment.md) (the fingerprint, hard against soft, what makes a
machine unfit).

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

### The verdict on this machine

[`docs/bench/verdict/1-sum-refused.json`](docs/bench/verdict/1-sum-refused.json) (2026-12-01, Intel
i7-8700K, Windows 10 19045, plan `Ultimate Performance`):

| what | value |
|---|---|
| run medians (7) | 476, 476, 487, 487, 487, 476, 487 ns |
| median of the medians | 487.0 ns |
| spread of the run medians | 2.31%, past the protocol's 2% |
| verdict | `suspect`, `SPREAD_TOO_WIDE`, exit 2 |
| `cpu_time_ratio` | 1.0 (the child kept the CPU) |
| `involuntary_context_switches` | null (not readable on Windows) |

The machine sits on one of two clock states and stays there for a whole run, so the medians are
bimodal and 2.31% apart. That is the case the spread check exists for: the number would move with
the processor, and `patick` refuses to publish it. The artifact is kept because the refusal is the
product.

On WSL2, where the run windows do agree, the whole loop closes:
[`2-wsl-baseline.json`](docs/bench/verdict/2-wsl-baseline.json) captures a baseline (3800 ns, spread
0.0%, `cpu_time_ratio` 1.0, six involuntary switches recorded and not gating) and
[`3-wsl-pass.json`](docs/bench/verdict/3-wsl-pass.json) is the `pass` against it with
`delta_ratio` 0.0% and the effective threshold at 7.9%. It is a VM: the fingerprint says
`virtualization: guest` and the clock is `monotonic`, so it is evidence that the Linux path works,
not a number to quote about the code.

## Quality

| what | value |
|---|---|
| tests | 31 ctest entries, 175 GoogleTest cases |
| warnings | `-Wall -Wextra -Wpedantic -Werror` on GCC and Clang, `/W4 /WX` on MSVC |
| CI | six jobs — `ubuntu-22.04` g++, `ubuntu-24.04` g++, `ubuntu-24.04` clang++, `windows-2022` MSVC, ASan+UBSan, `ubuntu-24.04-arm` — all of them run the same 31 entries |
| what the tests assert | arithmetic, ordering, schema and exit codes; never a duration |
| what no test covers | the real gate. It needs an exclusive bare-metal runner, so the job in the workflow is a commented template |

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
├── report.hpp       patick/1 measurement and doctor documents, the strict reader
├── verdict_report.hpp  the kind=verdict document, its writer and strict reader
└── patick.hpp       umbrella header
tools/
├── main.cpp         the CLI: doctor, run, compare
├── doctor.hpp/.cpp  the five checks and two output shapes
├── run.hpp/.cpp     the supervisor: warm-up, seven runs, fingerprint, verdict
├── compare.hpp/.cpp two documents, one verdict, no machine
├── verdict_rules.hpp  judge(): the five rules and the medians, pure and tested
├── evaluate.hpp     the environment rules: pure, no OS call, so a test drives every branch
├── environment.hpp/.cpp  fingerprint, drift probe and date, shared by doctor and run
├── process.hpp      spawn without a shell, capture stdout, timeout, the child's CPU time
├── process_win.cpp / process_linux.cpp
├── command.hpp      one document on stdout, the human lines on stderr
├── document.hpp     reading a baseline: measurement or verdict, one nested measurement
├── human.hpp        the two human lines both commands write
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
├── test_verdict_report.cpp  the verdict document, every invariant, both directions
├── test_evaluate.cpp    the five rules, the precedence, the fingerprint comparison
├── test_verdict_rules.cpp   judge() on synthetic measurements: every branch, no clock
├── test_process.cpp     a child's exit, its timeout, its long line, a command that is not there
├── test_cpuinfo.cpp     aarch64 /proc/cpuinfo parsing
├── bench_fixture.cpp    a real benchmark and the misbehaving children the process tests need
├── fixtures/            eleven synthetic documents: one exit code each, no machine
└── run_expect.cmake     the CLI cases: exit code and needle, both
examples/
├── bench_clock.cpp      chrono vs patick clock-pair floor -> docs/bench/clock-floor.json
└── bench_sum.cpp        the benchmark `patick run` supervises -> docs/bench/verdict/
docs/
├── protocol.md          the constants, the statistics, what the protocol does not do
├── verdict.md           exit codes, reason codes, error codes, the document
├── environment.md       the fingerprint, hard against soft, what makes a machine unfit
└── bench/               the artifacts, one file per captured run
skills/
└── patick/SKILL.md      the decision tree an agent follows: doctor, baseline, verdict, what to report
cmake/patick-config.cmake.in
CMakeLists.txt     INTERFACE target, fatal warnings, install + export
build-host.bat     Windows host build (VS18 + Ninja) with tests on
CHANGELOG.md       what each release contains, and what it does not
```

## License

MIT — see [LICENSE](LICENSE).
