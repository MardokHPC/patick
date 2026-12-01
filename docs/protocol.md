# The measurement protocol

Every number `patick run` prints will be taken under the protocol in this file, or it will not be
printed at all. The protocol is a **constant, not a flag**: `patick::protocol` is a struct with
defaults, and `protocol::validate()` compares a record against it field by field; the library
answers `report_error::protocol_not_contract` and `run` turns that into exit code 3 with
`PROTOCOL_MISMATCH`, naming the field that differs.

`run` is the only command that produces these numbers. It refuses a benchmark record that does not
match these constants field by field — and a run under the sample or duration floor is the same
refusal, because the record's own `protocol_ok` is a claim and the numbers under it are the fact.
Its own copy of the constants is not a flag: `--runs`, `--threshold` and `--warmup` do not exist. `doctor` reads the machine and does not follow these constants; the
report writer refuses a document whose protocol is not this one.

The reason is not ceremony. A benchmark that can lengthen its own run until it is green has bought
the verdict instead of earning it, and an agent that can raise `runs` to 50 will do exactly that the
first time a change looks like a regression.

## The constants

| field | value | why |
|---|---|---|
| `warmup` | 3 runs | the first runs pay for cold caches, lazy binding and page faults |
| `runs` | 7 | enough for a median of medians, short enough to finish in seconds |
| `min_samples` | 100 | a median over fewer samples is a guess |
| `min_run_ns` | 100 ms | below this, the clock overhead is a visible share of each sample |
| `max_run_ns` | 2 s | above this, the machine's thermal and frequency state has moved |
| `max_total_ns` | 60 s | one measurement is not a soak test |
| `max_spread` | 2% | if the seven run medians do not agree this closely, the machine is unstable |
| `threshold` | 5% | the smallest change the verdict will call real |

## How a run is read

Each run produces at least 100 samples and lasts at least 100 ms. The run's number is the **median**
of its samples, not the mean: one spike moves a mean and does not move a median.

The measurement's number is the **median of the seven run medians**. The same rule, applied one
level up, for the same reason.

Two quantities decide whether a difference is real:

```text
noise_ns  = max(p90 - p10 inside a run, max(run medians) - min(run medians))
effective = max(0.05, 3 * noise_ns / baseline_median)
spread    = max(run medians) / min(run medians) - 1
```

`effective` is the threshold that measurement actually supports, and it is never below the
protocol's 5%. If it rises above 20%, the machine cannot resolve better than the noise and the
verdict is `SPREAD_TOO_WIDE` with exit code 2 — a refusal, not a pass. If `spread` is above 2%, the
same thing: the seven runs disagree with each other.

The comparison itself, once a baseline exists:

- regression when `current_median - baseline_median > effective * baseline_median`, exit code 1;
- improvement when the same difference is negative and past the same threshold;
- pass otherwise, exit code 0.

No p-value, no standard deviation as a threshold, no confidence interval: the rule is the one above,
and it is the same rule on every machine.

## What it does not do

- **It does not measure what the compiler removed.** The callable must keep its result alive
  (`DoNotOptimize` or `asm volatile("" ::: "memory")`); a `parse()` optimised away is a 0 ns sample,
  which is a fact about the benchmark and not about the function.
- **It does not subtract the clock overhead.** Subtracting hides the variance in the correction.
  The floor is measured once and published in `docs/bench/` instead.
- **It does not compare across machines.** The fingerprint decides that, and a hard field that
  differs makes the comparison invalid, not slow.
- **It does not bend.** There is no flag to raise `runs`, shorten `min_run_ns`, or accept a wider
  spread. The answer to "the measurement is unstable" is to fix the machine, not the protocol.

## Where it lives

- `include/patick/protocol.hpp` — the constants and the refusal;
- `include/patick/stats.hpp` — the median, the percentiles, the spread;
- `include/patick/scope.hpp` — the recorder and `bench()`, which enforces the minimums and stops at
  the caps;
- `tests/test_protocol.cpp` — every refusal, one test per field.

A test never asserts a duration. Tests assert arithmetic, ordering, schema and exit codes; a test
that times something can only be flaky on a shared runner, and the floor is an artifact.
