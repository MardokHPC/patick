# The environment

A number is a claim about one machine in one state: `run` builds the fingerprint from its own reading
of the platform, never from what the benchmark declared, and it decides whether two numbers may be
compared at all. `compare` reads it back from the two documents and never touches a machine.

## Hard and soft

A **hard** field changes what the number means: the number is made of the cache, the instruction set,
the clock and the TSC rate it ran on, so a baseline from another core, OS or clock does not transfer.
A hard mismatch is exit 2 with `BASELINE_FINGERPRINT_MISMATCH`.

| hard field | x86-64, both OSes | ARM64 Linux |
|---|---|---|
| `cpu_vendor` | CPUID leaf 0, the 12-byte vendor string | `CPU implementer`, mapped to a name |
| `cpu_family` | CPUID.1:EAX, base plus extended family | the raw implementer number |
| `cpu_model` | CPUID.1:EAX, base plus extended model | `CPU part` |
| `cpu_stepping` | CPUID.1:EAX, bits 3:0 | `CPU revision` |
| `arch` | `x86_64` | `aarch64` |
| `os` | `Windows` or `Linux` | `Linux` |
| `clock_source` | the chosen clock, by name | `cntvct`, or `monotonic` without `cntfrq_el0` |
| `tsc_hz` | the TSC rate, 0 when the clock is not the TSC; compared within 100 ppm | 0: there is no TSC |
| `virtualization` | firmware marker, else CPUID.1:ECX[31] | firmware marker only |

aarch64 has no CPUID: its identity comes from `/proc/cpuinfo`. On `tsc_hz`, `0` matches only `0`.

A **soft** field describes the state, and the protocol already bounds most of what it can spoil: seven
run medians must agree within 2% whatever the governor was doing. It never invalidates a comparison.
Six reach `evaluate` and can refuse the current run — `drift_check`, `tsc_drift_ppm`, `scaling_driver`,
`governor`, `cpu_time_ratio`, `involuntary_context_switches`; the rest explain a number afterwards.

| soft field | recorded from |
|---|---|
| `logical_cpus` | Windows `GetActiveProcessorCount`, Linux `sysconf(_SC_NPROCESSORS_ONLN)` |
| `physical_cores` | Windows `RelationProcessorCore` entries, Linux distinct `physical id`/`core id` |
| `os_version` | Windows `RtlGetVersion`, Linux `uname -r` |
| `scaling_driver` | Linux `cpufreq/scaling_driver`, from the first CPU that answers |
| `governor` | Linux `cpufreq/scaling_governor`, same CPU |
| `reference_source` | the reference clock's name: `qpc`, `monotonic`, `cntvct`, `none` |
| `hypervisor` | CPUID.1:ECX[31]; always false off x86-64, which has no such bit |
| `hypervisor_vendor` | CPUID.0x40000000, 12 bytes |
| `affinity` | Windows the process mask, Linux `Cpus_allowed_list`; empty when unknown |
| `priority` | Windows the priority class, Linux the nice value; empty when unknown |
| `power_plan_guid` | Windows `ActivePowerScheme`; empty elsewhere |
| `reference_hz` | the reference clock's tick rate |
| `drift_check` | `not_applicable`, `same_source`, `unknown_or_same_source` or `independent` |
| `tsc_drift_ppm` | the TSC against an independent reference, ten windows of 20 ms; -1 if unmeasured |
| `involuntary_context_switches` | Linux `nonvoluntary_ctxt_switches` over the window; unknown on Windows |
| `cpu_time_ratio` | process CPU time over its own window, corrected for the counter's resolution |

## The clock

| `name` | where | what it is |
|---|---|---|
| `tsc` | x86-64, both OSes | the time-stamp counter, `lfence; rdtsc` or `rdtscp; lfence` |
| `qpc` | Windows | `QueryPerformanceCounter`, at its own frequency |
| `monotonic` | Linux | `clock_gettime(CLOCK_MONOTONIC)`, in nanoseconds |
| `cntvct` | ARM64 Linux | `cntvct_el0`, an `isb` before the read; rate from `cntfrq_el0` |

The clock is chosen once per process and recorded, never assumed: a report that names one clock while
the numbers came from another is a lie nothing downstream can catch. The TSC is used only when CPUID
says it is invariant and `RDTSCP` is readable; its rate is measured against the reference, falling back
to the CPUID.15H or 16H nominal.

The record decides whether a drift check proves anything. `drift_check` is `not_applicable` off the
TSC, `same_source` when the Linux clocksource name contains `tsc`, `unknown_or_same_source` on Windows
(QPC may be the TSC) or with no clocksource name, and `independent` otherwise — the only value that
reaches `TSC_DRIFT`, and only past 100 ppm.

## The governor

Linux only; on Windows the equivalent is the power plan, recorded as `power_plan_guid` and not checked.
Both values come from the first CPU under `/sys/devices/system/cpu/cpu*/cpufreq` that answers.

Two drivers are generic: `acpi-cpufreq` and `intel_cpufreq`. For those, a governor other than
`performance` refuses with `GOVERNOR_NOT_PERFORMANCE`, and an unreadable one is not evidence of anything.
Under `intel_pstate` and `amd-pstate` the string in `scaling_governor` is a driver policy, not the
governor that turns a core down between scheduler ticks: a `pass` read from it would certify a check
that never ran. So the check is `not_applicable`, and a `powersave` under pstate is no refusal.

## Virtualization

`virt` is `guest` when a firmware string names one — `vmware`, `virtualbox`, `qemu`, `kvm`, `xen`,
`amazon ec2`, `google compute`, `openstack`, `cloud`, `wsl` and a few more — and a marker is proof even
without the CPUID bit, because ARM64 has no bit to ask. Linux reads the strings from
`/sys/class/dmi/id/`; WSL has no DMI, so an empty pair plus `microsoft` in `/proc/version` names it.

It is `host_hypervisor` when CPUID.1:ECX[31] is set and no string names a guest: the bit says a
hypervisor exists, not that this machine is inside one. `none` is neither. ARM64 has no CPUID, so the
soft `hypervisor` there is `false` on a guest that `/sys/class/dmi/id/` names: read `virtualization`,
which is the hard field and the one a comparison uses.

A baseline taken in a guest does not compare with bare metal — `virt` is hard, so exit 2 with
`BASELINE_FINGERPRINT_MISMATCH`. The clock is the hypervisor's and the vCPU is scheduled by someone
else: the median describes a vCPU, not a core.

## The noise gate

How coarsely a platform counts process CPU time decides how sharp the noise check can be.

| platform | `cpu_time_resolution_ns` | the child's CPU time |
|---|---|---|
| Windows | the scheduler tick from `GetSystemTimeAdjustment`; 15 625 000 when the API will not say | `GetProcessTimes` |
| Linux | 0, full resolution | `wait4` |

The counter truncates both ends of a window, so `cpu_time_ratio` adds twice the resolution per window
to the numerator: a coarse counter carries the ratio to its upper limit, which reads 1.0 on any machine
that kept most of the CPU, and only a neighbour taking a large share of the wall moves it under the 95%
floor — hence a 2 s doctor window on Windows against 50 ms on Linux, and the spread as the sharp gate.

In `run` the switch count is recorded and does not gate, because the seven children's count includes
their `exec`s; the CPU share over their seven windows is the gate. The doctor keeps both.

## What makes a machine unsuitable

The fingerprint records; `evaluate` decides. Five refusals carry a reason code, and the sixth carries
none because there is nothing to fix.

| the machine | `reason_code` |
|---|---|
| no clock source advanced | null, `next_action: stop`, exit 2 |
| the TSC drifts past 100 ppm against an independent reference | `TSC_DRIFT` |
| a generic cpufreq driver running a governor other than `performance` | `GOVERNOR_NOT_PERFORMANCE` |
| the seven run medians disagree past 2%, or the effective threshold past 20% | `SPREAD_TOO_WIDE` |
| below 95% CPU share of its own window, or one involuntary switch in the doctor's | `NOISY_NEIGHBOR` |
| a hard field differs from the baseline's | `BASELINE_FINGERPRINT_MISMATCH` |

`evaluate` tests them in that order, drift first and noisy last, and the first one that fires is the
code you get. The fingerprint comparison comes after, and only on a run that was trusted on its own.

## Where it lives

- `include/patick/fingerprint.hpp` — the hard and soft fields, `classify_virtualization`;
- `include/patick/clock.hpp` — the selection, the calibration and the record;
- `include/patick/verdict.hpp` — the five codes, their fix and their action;
- `tools/env.hpp`, `tools/env_win.cpp`, `tools/env_linux.cpp` — what each platform reports, and
  `tools/environment.cpp` — one platform reading turned into a fingerprint;
- `tools/cpuinfo.hpp` — the CPU identity, CPUID on x86-64 and `/proc/cpuinfo` on aarch64;
- `tools/evaluate.hpp` — the five rules, `compare_fingerprints`, the 100 ppm tolerance.
