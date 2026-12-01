# Doctor artifacts

| file | command | date | machine |
|---|---|---|---|
| `1.json` | `patick doctor --json` | 2026-12-01 | Intel i7-8700K, Windows 10 19045, MSVC 19.51, TSC 3.696 GHz |
| `2-github-arm64.json` | `patick doctor --json` in CI | 2026-12-01 | GitHub `ubuntu-24.04-arm` runner, Linux 7.0.0-1020-azure, 4 vCPUs, `cntvct` 1.000 GHz |

The document carries `"date":null` on purpose: the doctor has no portable calendar, and the date
belongs to whoever captures the file, which is here. The JSON is the exact stdout of the command,
never edited.

`1.json` is a machine that is trusted, with `drift` `not_evaluated` because QPC may be the TSC on
Windows 10+, and `governor` `not_applicable` because Windows reports a power plan and not a
governor.

`2-github-arm64.json` is the `arm64` job of CI run 46692911562, taken from the step log and not
edited: `trusted`, `clock` `pass` on `cntvct`, `drift` `not_applicable` because the selected clock is
not the TSC, `governor` `not_evaluated` because the runner exposes no cpufreq driver, and `noisy`
`pass` with zero involuntary switches over its 50 ms window. `physical_cores` is `null`: aarch64 has
no CPUID to ask, and the runner's `/proc/cpuinfo` does not carry the topology the field needs. It is
a soft field and no gate reads it.

An earlier capture on the same runner was refused with `NOISY_NEIGHBOR`: one involuntary switch inside
the 50 ms window was enough. That document was not kept, so it is not an artifact and no number from
it is quoted. Both readings are honest about the moment they describe: a shared runner is not a
measurement host, and the check reports the moment it saw.

Captured with the machine otherwise idle. The same command run immediately after a full build
answered `NOISY_NEIGHBOR` with exit code 2 (`noisy` `fail`, the compiler and the antivirus scan still
holding the CPU) and a second run on the idle machine was trusted again: the check fires on a busy
machine, which is why the capture is taken alone. That refused document was not kept, so it is not
an artifact and no number from it is quoted.
