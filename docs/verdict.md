# The verdict

A verdict is one of three answers, and the exit code is the answer:

| exit | meaning |
|---|---|
| 0 | pass, or a baseline was captured |
| 1 | regression against the baseline |
| 2 | the machine cannot produce a credible number: **suspect**, do not act on it |
| 3 | the command, the arguments or the protocol are wrong: fix the command, not the machine |

Exit code 2 is the point of the project. A timer that cannot refuse will always return a number, and
a number from a machine that was drifting, throttling or descheduled is worse than no number: it
gets committed, compared and trusted.

## `reason_code`, a closed set of five

`reason_code` accompanies exit 2 only. It is never written with 0, 1 or 3, and a sixth code is a
schema change, not a patch. `fix` is the sentence a person can act on; `next_action` is the same
thing for an agent that reads the JSON.

| `reason_code` | when | `fix` | `next_action` |
|---|---|---|---|
| `TSC_DRIFT` | the TSC does not advance like the independent reference beyond 100 ppm | the clock is already the reference if the TSC is not invariant; if it is invariant and drifts, the machine is a VM or has a broken TSC: check with `patick doctor --json` and use bare metal (on Linux try clock source `hpet` to confirm) | `fix-environment` |
| `GOVERNOR_NOT_PERFORMANCE` | a generic driver (`acpi-cpufreq`, `intel_cpufreq`) with a governor other than `performance` | `sudo cpupower frequency-set -g performance` | `fix-environment` |
| `SPREAD_TOO_WIDE` | spread between runs above 2%, or an effective threshold above 20% | close the processes, pin the run (`taskset -c <cpu>` on Linux, `start /affinity` on Windows), use an exclusive runner | `fix-environment` |
| `BASELINE_FINGERPRINT_MISMATCH` | a hard field of the baseline differs from this machine | recapture the baseline here: `patick run --json -- <bench> > baseline.json` | `recapture-baseline` |
| `NOISY_NEIGHBOR` | involuntary context switches, or process CPU time below 95% of the wall | stop the process holding the CPU; isolated core (`isolcpus`/`nohz_full`) or a dedicated runner | `fix-environment` |

`next_action` is `stop` only when there is nothing to fix: no clock source advances at all, so
`reason_code` is `null` and the document explains the refusal in the `clock` check.

## `error_code`, exit 3 only

| `error_code` | when |
|---|---|
| `PROTOCOL_MISMATCH` | the record was measured under a protocol that is not the contract |
| `PROTOCOL_VIOLATION` | a run broke the protocol while it was being taken |
| `BENCHMARK_OUTPUT_INVALID` | the benchmark wrote something that is not a `patick/1` document |
| `BASELINE_UNREADABLE` | the baseline file is missing, unreadable or from another schema |
| `USAGE` | the command line is wrong |

## What exists today

`doctor` implements 0, 2 and 3: it answers whether this machine can produce a credible number, and
it writes the five checks in the `checks` array with the fingerprint next to them. The five reason
codes and the two fingerprint comparisons are in the library and covered by tests. `run` and
`compare`, which produce exit 1 and the baseline reason codes, are M4.

That split is deliberate: a tool that decides before it can refuse is a timer with opinions.
