# Verdict artifacts

| file | command | date | machine |
|---|---|---|---|
| `1-sum-refused.json` | `patick run --json --label sum -- build-host\examples\patick_bench_sum.exe` | 2026-12-01 | Intel i7-8700K, Windows 10 19045, MSVC 19.51, TSC 3.696 GHz, plan `Ultimate Performance` |
| `2-wsl-baseline.json` | `patick run --json -- ./patick_bench_fixture ok` | 2026-12-01 | WSL2 on the same i7-8700K, Linux 6.18.58.1-microsoft-standard-WSL2, GCC 15.2 build, clock `monotonic` |
| `3-wsl-pass.json` | `patick run --json --baseline /tmp/wsl-a.json -- ./patick_bench_fixture ok` | 2026-12-01 | same WSL2 machine |

Each file is the exact stdout of the command, never edited. `patick_bench_sum` sums 4096 `uint64`
values behind a volatile sink, so the loop cannot be folded away. `patick_bench_fixture` hashes a
4 KiB block; it is the benchmark the tests and the WSL capture use.

`1-sum-refused.json` is a **refusal**: seven runs whose medians are 476, 476, 487, 487, 487, 476 and
487 ns, a spread of 2.31% against the protocol's 2%, `SPREAD_TOO_WIDE`, exit code 2. The machine
sits on one of two clock states and stays there for a whole run, which is exactly what a spread
between run medians is there to catch. It is kept as an artifact because it is the product: the
number was refused, not published.

The fingerprint of that document records what the run could observe on Windows: `cpu_time_ratio`
1.0 (the child kept the CPU), `involuntary_context_switches` null (not readable), `drift_check`
`unknown_or_same_source` (QPC may be the TSC), `virtualization` `host_hypervisor` (Hyper-V present),
and `power_plan_guid` of the active plan.

`2-wsl-baseline.json` and `3-wsl-pass.json` are the Linux loop closing: a baseline capture, exit 0,
then a `pass` against it with `delta_ratio` 0.0% and an effective threshold of 7.9% widened by the
run noise. The same minute, the same benchmark, seven runs at 3800 ns with a spread of 0.0%. The
fingerprint says `virtualization: guest`, `clock_source: monotonic` and `tsc_hz: 0` — this is a VM,
and the capture is evidence that the path works, not a performance number about the code. It is also
the case that proves the noise gate: the seven children summed six involuntary switches between them
and the run was still trusted, because the supervisor's gate is the CPU share over the children's
own windows (1.0 here), not the switch count that the execs pollute.

A passing verdict needs seven run medians that agree within 2%, on a machine the fingerprint can
certify. The bare-metal desktop does not give that for this workload; the WSL2 guest does.
