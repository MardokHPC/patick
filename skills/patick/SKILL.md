---
name: patick
description: Decide whether a change to a C++ function is a real performance regression or noise. Use when asked "did this get slower", "is this a regression", "benchmark this function", or before committing a change that claims to be faster. Runs patick doctor and patick run, and turns the exit code plus one JSON document into the action to take.
---

# patick

One function, one machine, one answer: `pass`, `regression`, `suspect`, or a refusal to answer at all.
The timer is not the product. The decision is, and so is the refusal.

Run the steps in order. Do not skip step 1.

## Step 1 — can this machine answer at all

```bash
patick doctor --json > doctor.json
echo $?          # 0 trusted, 2 refused, 3 wrong command
```

| exit | meaning | what you do |
|---|---|---|
| 0 | `trusted: true` | go to step 2 |
| 2 | this machine cannot produce a credible number | **stop.** Report `reason_code` and `fix` from the document. Do not measure. |
| 3 | the command line is wrong | fix it; nothing was measured |

A refusal is a result. A two-state frequency, a `powersave` governor or a neighbour on the core all
produce exit 2, and that answer is final until the machine changes — not until the next attempt.

The one refusal without a fix is a machine where no clock advances: there `reason_code` and `fix` are
`null`, `next_action` is `stop`, and the `clock` check's `detail` says what was tried. Report that as
it is; there is nothing to change and no number to take.

`patick` must be on `PATH`. If it is not, build it from this repository:
`build-host.bat` on Windows, `cmake -S . -B build -DPATICK_BUILD_TOOLS=ON && cmake --build build`
elsewhere.

## Step 2 — the benchmark

The benchmark measures in process and prints **exactly one `patick/1` measurement on stdout per
invocation**. Everything else you print goes to stderr, or the supervisor refuses the child with
`BENCHMARK_OUTPUT_INVALID`.

```cpp
#include <patick/patick.hpp>
#include <cstdint>
#include <iostream>

int main() {
    volatile std::uint64_t sink = 0;   // the optimizer must not delete the call
    const patick::Measurement m = patick::bench("parse", [&] { sink = parse(input); });
    const patick::measurement_report report = patick::from_measurement(m);
    return patick::write_measurement(std::cout, report) == patick::report_error::none ? 0 : 3;
}
```

Link `patick::patick`, C++20. Nothing else is configurable: no warm-up count, no run count, no
threshold. If you find yourself wanting one, the machine is the problem.

This is for one call that costs 50–500 ns. If your measurement takes seconds, use `hyperfine`. If you
need to know *where* the time went, use a profiler: `patick` answers *whether*, not *where*.

## Step 3 — the baseline

```bash
patick run --json --label parse -- ./bench > baseline.json     # exit 0
```

Capture it on the machine that will run the gate, with nothing else running, **before** the change.
Keep it next to the code: a verdict without a baseline is only a number.

## Step 4 — the verdict

```bash
patick run --json --baseline baseline.json -- ./bench
```

`run` spawns the benchmark ten times — three warm-up, seven measured — owns the fingerprint, and
decides. Read the exit code first, then the document.

| exit | `verdict` | means |
|---|---|---|
| 0 | `baseline` or `pass` | captured, or no change past the effective threshold |
| 1 | `regression` | slower than the baseline past the effective threshold |
| 2 | `suspect` | **the machine failed, not the code** — do not act on the number |
| 3 | `null` | the command, the baseline or the benchmark's output is wrong: `error_code` says which |

## Step 5 — act

**Exit 1, a regression.** Report it with the median, the delta and the threshold. The change is real
on this machine, and the threshold is what makes it real. Do not downgrade it because the code looks
faster to you.

**Exit 2, a suspect.** Read `reason_code`; there are five and each names its own fix:

| `reason_code` | what happened | `next_action` | what you do |
|---|---|---|---|
| `SPREAD_TOO_WIDE` | the seven run medians disagree past 2%, or the threshold the run supports is past 20% | `fix-environment` | close the processes, pin the run, use a machine nobody else shares |
| `NOISY_NEIGHBOR` | the process lost the CPU during the window | `fix-environment` | find what took the CPU; an isolated core or a dedicated runner |
| `GOVERNOR_NOT_PERFORMANCE` | a generic cpufreq driver is running a governor other than `performance` | `fix-environment` | `sudo cpupower frequency-set -g performance` |
| `TSC_DRIFT` | the TSC does not advance like the independent reference within 100 ppm | `fix-environment` | the machine is a VM or the TSC is broken; measure on bare metal |
| `BASELINE_FINGERPRINT_MISMATCH` | a hard field of the baseline differs from this machine | `recapture-baseline` | recapture here; a comparison across machines is invalid, not approximate |

**Exit 3, a wrong command.** `error_code` says which: `USAGE`, `BASELINE_UNREADABLE`,
`BENCHMARK_OUTPUT_INVALID`, `PROTOCOL_MISMATCH`, `PROTOCOL_VIOLATION`. There is no `next_action` and
there is nothing to fix on the machine — the command or the benchmark is wrong.

## What to report

Two numbers and the threshold, never a bare duration. The human lines `run` writes to stderr are the
sentence to quote:

```text
parse: 487.0 ns median, spread 0.6%
regression: 487.0 ns vs 462.0 ns (+5.4%), threshold 7.9%
```

A refusal looks like this, and the number does not appear in it:

```text
suspect: SPREAD_TOO_WIDE - close the processes, pin the run (`taskset -c <cpu>` on Linux,
`start /affinity` on Windows), use an exclusive runner
```

A change of +3% under a threshold of 7.9% is **not** a regression. Say "no change past the threshold",
and say the threshold: on a noisy machine it widens, and a widened threshold is a weaker claim.

## Rules

1. **Never re-run a `suspect` until it passes.** That is the one thing that turns this tool into a
   slot machine: a second run that differs from the first tells you the machine is the variable.
   Report the refusal and fix the machine.
2. **Never touch the protocol.** `--runs`, `--threshold` and `--warmup` do not exist, by design. A
   wrapper that relaxes one has bought the verdict instead of earning it.
3. **Never compare across machines.** A hard fingerprint field that differs makes the comparison
   invalid. `BASELINE_FINGERPRINT_MISMATCH` means recapture, not retry.
4. **Never report a number from exit 2.** Not as "about 480 ns", not with a warning attached. The
   refusal is the whole answer.
5. **A pass means "no change past the threshold"**, not "identical". Report the delta you got,
   including a negative one.
6. **An improvement is a `pass` with a negative `delta_ratio` past the threshold.** The document has
   no `improvement` verdict; do not invent one.
7. **On Windows the CPU-share gate is coarse.** `cpu_time_ratio: 1.0` is carried to its upper limit
   over 15.625 ms scheduler ticks, so a neighbour that takes less than a third of the wall is
   invisible there. The sharp instrument on Windows is `spread` and the seven run medians.
8. **Do not measure what the compiler deleted.** Unused result, inlined constant, dead branch: a 0 ns
   sample is a fact about the benchmark, not about the function.

## Fields you will read

| field | in | what |
|---|---|---|
| `verdict` | verdict document | `baseline`, `pass`, `regression`, `suspect`, or null on exit 3 |
| `reason_code`, `fix` | verdict document | set with exit 2 only, and a closed set of five |
| `error_code` | verdict document | set with exit 3 only |
| `next_action` | verdict document | `report-pass`, `report-regression`, `fix-environment`, `recapture-baseline`; absent on exit 3 |
| `baseline.median_ns` | verdict document | the number the change is compared against |
| `measurement.summary.median_ns` | verdict document | median of the seven run medians: the number to quote |
| `measurement.summary.spread` | verdict document | disagreement between the seven runs |
| `measurement.summary.effective_threshold` | verdict document | the threshold this run supports, never below 5%, null when the machine failed first |
| `delta_ns`, `delta_ratio` | verdict document | signed; null when there was nothing to compare |
| `measurement.fingerprint.hard` | verdict document | the fields that decide whether a baseline may be reused here |

`patick compare --baseline old.json --current new.json` decides the same question from two documents,
without touching the machine. Use it when the capture already exists.
