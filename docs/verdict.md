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
| `NOISY_NEIGHBOR` | process CPU time below 95% of its own measured window, or involuntary context switches in the doctor's own window | stop the process holding the CPU; isolated core (`isolcpus`/`nohz_full`) or a dedicated runner | `fix-environment` |

`next_action` is derived, and the writer refuses a document where it is not: `report-pass` for a pass
or a baseline, `report-regression` for a regression, and `next_action_for(reason)` for a suspect. The
`stop` action exists for the doctor's document, which is a `kind: "doctor"` schema of its own: a
verdict is a measurement, and a measurement has an action.

## `error_code`, exit 3 only

| `error_code` | when |
|---|---|
| `PROTOCOL_MISMATCH` | the record was measured under a protocol that is not the contract |
| `PROTOCOL_VIOLATION` | a run broke the protocol while it was being taken |
| `BENCHMARK_OUTPUT_INVALID` | the benchmark wrote something that is not a `patick/1` document |
| `BASELINE_UNREADABLE` | the baseline file is missing, unreadable or from another schema |
| `USAGE` | the command line is wrong |

## The document

`run` and `compare` write one `patick/1` document with `kind: "verdict"` on stdout when `--json` is
given, and the human lines on stderr always. The measurement travels inside it:

```json
{"schema":"patick/1","kind":"verdict","date":"...","verdict":"pass","error_code":null,
 "reason_code":null,"fix":null,"next_action":"report-pass","baseline":{"label":"parse",...},
 "measurement":{"schema":"patick/1","kind":"measurement",...},"delta_ns":10.0,"delta_ratio":0.01}
```

`verdict` is `baseline`, `pass`, `regression` or `suspect`. A baseline file may be either a
measurement document or a verdict document: both readers open the nested measurement, so the file
`patick run --json -- bench > baseline.json` writes is the file `--baseline` accepts. `--label` is
optional: without it the benchmark's own file name becomes the label, which is why the recovery
command a refusal prints needs nothing else.

An error document carries `verdict: null`, `measurement: null` and an `error_code`, and no
`next_action`: there is nothing to do to the machine about a misspelt command, and an agent that
read an action next to `USAGE` would go and change the governor.

`run` never writes a file. The artifact is stdout, and the shell redirects it.

## What exists today

All four exit codes. `doctor` answers 0, 2 and 3 about the machine. `run` supervises three warmup
and seven measured invocations of the benchmark, owns the fingerprint and the verdict: 0 for a
baseline capture or a pass, 1 for a regression, 2 when the machine cannot be trusted, 3 when the
command, the baseline or the benchmark's own output is wrong. `compare` decides from two documents
and never touches the machine: no clock, no process, no fingerprint of its own.

The supervisor reads the numbers, not the claims. A child that prints `protocol_ok: true` over one
sample is refused with `PROTOCOL_VIOLATION` and the field that broke — `min_samples`, `min_run_ns`,
`max_run_ns` — because the protocol bounds the run, and a run of one sample is not a run. `compare`
applies the same re-derivation to both documents and refuses one whose `clock_readable` is false:
a number taken without a clock cannot be certified by whoever reads it later.

The noise gate of `run` is the CPU share of the children over the seven run windows, and the
children's own `elapsed_ns` is the window: `fork`/`exec` is the supervisor's method and not the
child's time, so it stays out of the ratio. The involuntary switch count of the seven children is
recorded in the fingerprint and does not gate, because the execs are in that count too — on a quiet
Linux VM the seven children collect a few switches between them. `doctor` keeps both gates: its
window is its own process and the count there says what it claims.

One limit, on Windows. The CPU time of a child comes in 15.625 ms ticks, so the ratio is carried to
its upper limit over the seven windows: a clean machine reads 1.0, and on a 100 ms benchmark the
gate can only see a neighbour that takes a third of the wall. The sharp instrument on Windows is the
spread of the run medians, not the CPU share. On Linux `wait4` reports the exact CPU time and the
exact switches. The document says which values it could read: `cpu_time_ratio` and
`involuntary_context_switches` are `null` where the platform cannot report them, and a null is not a
zero.

That split is deliberate: a tool that decides before it can refuse is a timer with opinions.
