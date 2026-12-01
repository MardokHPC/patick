# Fixtures

These files are **synthetic**: nobody measured them. Every number was written by hand to drive one
exit code of `patick compare`, and the fingerprint is a made-up x86-64 Linux machine with a 3 GHz
TSC. They are not artifacts: a real capture lives in `docs/bench/`, never here.

Every file is a `patick/1` `kind=measurement` document with seven runs whose medians agree with the
summary, except the two that exist to be refused (`broken.json`, `schema2.json`).

| file | `compare --baseline baseline.json --current …` | exit |
|---|---|---|
| `baseline.json` | the reference: seven runs at 1000 ns, clean fingerprint | — |
| `current_pass.json` | identical medians, clean fingerprint | 0 |
| `current_regression.json` | +10% median | 1 |
| `current_fingerprint.json` | `cpu_model` differs from the baseline | 2 `BASELINE_FINGERPRINT_MISMATCH` |
| `current_spread.json` | run medians spread 5% | 2 `SPREAD_TOO_WIDE` |
| `current_drift.json` | `tsc_drift_ppm` 1000 with an `independent` check | 2 `TSC_DRIFT` |
| `current_governor.json` | `acpi-cpufreq` running `powersave` | 2 `GOVERNOR_NOT_PERFORMANCE` |
| `current_noisy.json` | `cpu_time_ratio` 0.80 (and 3 switches) | 2 `NOISY_NEIGHBOR` |
| `improvement_drifting.json` | −10% median, but the TSC drifts 1000 ppm | 2, **not** 0 |
| `current_no_clock.json` | `summary.clock_readable` false | 3 `PROTOCOL_VIOLATION` |
| `current_short.json` | every run has 10 samples in 1 ms | 3 `PROTOCOL_VIOLATION` |
| `broken.json` | truncated JSON | 3 `BENCHMARK_OUTPUT_INVALID` |
| `schema2.json` | `"schema":"patick/2"` | 3 `BENCHMARK_OUTPUT_INVALID` |
| a path that does not exist | pointed at by `--baseline` | 3 `BASELINE_UNREADABLE` |

`improvement_drifting.json` is the product test: a faster number from a machine that cannot certify
it is a refusal, not an improvement.
